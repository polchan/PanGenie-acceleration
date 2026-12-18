#pragma once
#include "gzstream.hpp"
#include <array>
extern "C" {
using Pull=std::ptrdiff_t (*)(uintptr_t,unsigned char*,size_t);
void* pg_open(const char*,uintptr_t,Pull,bool);
std::ptrdiff_t pg_read(void*,unsigned char*);
void pg_close(void*);
}
class PrefetchBuf:public std::streambuf {
 std::shared_ptr<ReadErrorState> state;
 std::unique_ptr<GzInputStream> cpp;
 void* handle=nullptr;
 std::array<unsigned char,65536> buf{};
 bool done=false;
 static std::ptrdiff_t pull(uintptr_t ref,unsigned char* dst,size_t n) noexcept {
  try {
   auto& s=*reinterpret_cast<GzInputStream*>(ref);
   s.read(reinterpret_cast<char*>(dst),n);
   if(s.failed()||s.bad())return -1;
   return s.gcount();
  }catch(...){return -1;}
 }
 int_type underflow() override {
  if(done||!handle)return traits_type::eof();
  auto n=pg_read(handle,buf.data());
  if(n<=0){done=true;if(n<0)state->set("compressed input failed");return traits_type::eof();}
  auto p=reinterpret_cast<char*>(buf.data());setg(p,p,p+n);return traits_type::to_int_type(*p);
 }
public:
 PrefetchBuf(const std::string& path,std::shared_ptr<ReadErrorState> st,bool rust,bool queue):state(st){
  if(!rust)cpp.reset(new GzInputStream(path,st));
  handle=pg_open(path.c_str(),reinterpret_cast<uintptr_t>(cpp.get()),pull,queue);
  if(!handle)state->set("input open failed");
 }
 ~PrefetchBuf(){if(handle)pg_close(handle);}
};
class TrialStream:public std::istream{
 PrefetchBuf buf;
public:
 TrialStream(const std::string& path,std::shared_ptr<ReadErrorState> st,bool rust,bool queue):std::istream(nullptr),buf(path,st,rust,queue){init(&buf);}
};
inline std::istream* trial_open(const std::string& path,std::shared_ptr<ReadErrorState> st,int mode){
 if(!(mode&3)||!gzstream_detail::has_gzip_suffix(path))return new GzInputStream(path,st);
 return new TrialStream(path,st,mode&1,mode&2);
}
