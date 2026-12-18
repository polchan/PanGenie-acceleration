#ifndef GZSTREAM_HPP
#define GZSTREAM_HPP

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <istream>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <vector>

#include <zlib.h>

/**
 * Error state shared by an input stream and the code consuming it.
 *
 * pangenome read parsing happens in Jellyfish worker threads. Throwing from a
 * worker thread calls std::terminate, so the streaming classes record the
 * error here and finish the stream early. The caller can then check the state
 * and report a normal error after the worker threads have been joined.
 **/
class ReadErrorState {
public:
	ReadErrorState() = default;

	void set(const std::string& message) {
		std::lock_guard<std::mutex> lock(mutex_);
		if (message_.empty()) message_ = message;
	}

	bool failed() const {
		std::lock_guard<std::mutex> lock(mutex_);
		return !message_.empty();
	}

	std::string message() const {
		std::lock_guard<std::mutex> lock(mutex_);
		return message_;
	}

	void throw_if_failed() const {
		std::string error = message();
		if (!error.empty()) throw std::runtime_error(error);
	}

private:
	mutable std::mutex mutex_;
	std::string message_;
};

namespace gzstream_detail {
inline bool has_gzip_suffix(const std::string& filename) {
	size_t dot = filename.find_last_of('.');
	if (dot == std::string::npos) return false;
	std::string extension = filename.substr(dot + 1);
	std::transform(extension.begin(), extension.end(), extension.begin(),
	               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return extension == "gz" || extension == "bgz" || extension == "bgzf";
}
} // namespace gzstream_detail

/**
 * Read-only stream buffer for plain and gzip/bgzip-compressed files.
 *
 * Decompression is done with zlib's low-level inflate API instead of gzread.
 * gzread can report a truncated gzip member as a normal end-of-file. Here a
 * member is only accepted after inflate reports Z_STREAM_END (which includes
 * successful CRC32 and ISIZE checks), and a failure is recorded explicitly.
 *
 * Concatenated gzip members (including BGZF) are processed one after another.
 * Any bytes after the last member must form another valid gzip member; trailing
 * garbage or a truncated member is an error.
 **/
class GzFileBuffer : public std::streambuf {
public:
	explicit GzFileBuffer(const std::string& filename,
	                      std::shared_ptr<ReadErrorState> error_state = nullptr)
		: filename_(filename),
		  error_state_(error_state ? error_state : std::make_shared<ReadErrorState>()),
		  file_(nullptr),
		  is_gzip_(false),
		  input_eof_(false),
		  done_(false),
		  failed_(false),
		  in_member_(false),
		  inflate_initialized_(false),
		  input_(1 << 16),
		  output_(1 << 16) {
		std::memset(&stream_, 0, sizeof(stream_));
		setg(nullptr, nullptr, nullptr);

		file_ = std::fopen(filename.c_str(), "rb");
		if (file_ == nullptr) {
			int error_number = errno;
			fail("cannot open file: " + std::string(std::strerror(error_number)));
			return;
		}

		size_t nread = read_raw_chunk();
		if (failed_) return;
		bool gzip_magic = (nread >= 2) &&
		                  (static_cast<unsigned char>(input_[0]) == 0x1f) &&
		                  (static_cast<unsigned char>(input_[1]) == 0x8b);

		if (!gzip_magic) {
			// A truncated/corrupted gzip file may no longer start with the gzip
			// magic bytes. If the name promises gzip content, refuse to treat it
			// as plain text.
			if (gzstream_detail::has_gzip_suffix(filename_)) {
				fail("file name ends with .gz/.bgz/.bgzf but the content is not gzip/bgzip");
				return;
			}
			is_gzip_ = false;
			setg(reinterpret_cast<char*>(input_.data()),
			     reinterpret_cast<char*>(input_.data()),
			     reinterpret_cast<char*>(input_.data() + nread));
			return;
		}

		is_gzip_ = true;
		if (inflateInit2(&stream_, 16 + MAX_WBITS) != Z_OK) {
			fail("zlib initialization failed");
			return;
		}
		inflate_initialized_ = true;
		track_header();
		in_member_ = true;
		stream_.next_in = reinterpret_cast<Bytef*>(input_.data());
		stream_.avail_in = static_cast<uInt>(nread);
	}

	~GzFileBuffer() override {
		if (inflate_initialized_) {
			inflateEnd(&stream_);
			inflate_initialized_ = false;
		}
		if (file_ != nullptr) {
			std::fclose(file_);
			file_ = nullptr;
		}
	}

	GzFileBuffer(const GzFileBuffer&) = delete;
	GzFileBuffer& operator=(const GzFileBuffer&) = delete;

	std::shared_ptr<ReadErrorState> error_state() const { return error_state_; }
	bool failed() const { return failed_; }

protected:
	int_type underflow() override {
		if (failed_ || done_) return traits_type::eof();
		if (!is_gzip_) return underflow_plain();
		return underflow_gzip();
	}

private:
	std::string filename_;
	std::shared_ptr<ReadErrorState> error_state_;
	FILE* file_;
	bool is_gzip_;
	bool input_eof_;
	bool done_;
	bool failed_;
	bool in_member_;
	bool inflate_initialized_;
	z_stream stream_;
	gz_header header_{};
	std::vector<Bytef> extra_;
	bool saw_bgzf_ = false;
	bool last_is_bgzf_eof_ = false;
	std::vector<unsigned char> input_;
	std::vector<unsigned char> output_;

	// Let zlib assemble the gzip extra fields even across input buffer boundaries.
	void track_header() {
		if (extra_.empty()) extra_.resize(65535);
		header_ = {};
		header_.extra = extra_.data();
		header_.extra_max = static_cast<uInt>(extra_.size());
		if (inflateGetHeader(&stream_, &header_) != Z_OK) fail("cannot read gzip header");
	}

	void end_member() {
		last_is_bgzf_eof_ = false;
		for (size_t pos = 0; pos + 4 <= header_.extra_len; ) {
			const auto* field = extra_.data() + pos;
			size_t length = field[2] | (field[3] << 8);
			pos += 4 + length;
			if (field[0] != 'B' || field[1] != 'C') continue;
			if (length != 2 || pos > header_.extra_len) {
				fail("invalid BGZF BC subfield");
				return;
			}
			saw_bgzf_ = true;
			const size_t block_size = 1u + (field[4] | (field[5] << 8));
			if (block_size != stream_.total_in || stream_.total_out > 65536) {
				fail("invalid BGZF block size");
				return;
			}
			// Empty blocks inside a concatenation do not mark the physical end.
			last_is_bgzf_eof_ = block_size == 28 && stream_.total_out == 0;
			return;
		}
	}

	void check_bgzf_eof() {
		if (!saw_bgzf_ || last_is_bgzf_eof_ || failed_) return;
		const char* allow = std::getenv("PANGENIE_ALLOW_MISSING_BGZF_EOF");
		if (allow && std::strcmp(allow, "1") == 0) {
			std::fprintf(stderr, "Warning: %s: missing BGZF EOF marker, file may be truncated\n", filename_.c_str());
		} else {
			fail("missing BGZF EOF marker (possible truncation)");
		}
	}

	void fail(const std::string& message) {
		if (failed_) return;
		failed_ = true;
		if (error_state_) error_state_->set(filename_ + ": " + message);
	}

	size_t read_raw_chunk() {
		if (file_ == nullptr || input_eof_ || failed_) return 0;
		size_t nread = std::fread(input_.data(), 1, input_.size(), file_);
		if (nread == 0) {
			if (std::ferror(file_)) {
				int error_number = errno;
				fail("read error: " + std::string(std::strerror(error_number)));
			} else {
				input_eof_ = true;
			}
		}
		return nread;
	}

	/** Make compressed bytes available in stream_.avail_in. **/
	bool ensure_compressed_input() {
		if (stream_.avail_in > 0) return true;
		if (failed_ || input_eof_) return false;
		size_t nread = read_raw_chunk();
		if (nread == 0) return false;
		stream_.next_in = reinterpret_cast<Bytef*>(input_.data());
		stream_.avail_in = static_cast<uInt>(nread);
		return true;
	}

	int_type underflow_plain() {
		if (input_eof_) return traits_type::eof();
		size_t nread = read_raw_chunk();
		if ((nread == 0) || failed_) return traits_type::eof();
		setg(reinterpret_cast<char*>(input_.data()),
		     reinterpret_cast<char*>(input_.data()),
		     reinterpret_cast<char*>(input_.data() + nread));
		return traits_type::to_int_type(*gptr());
	}

	int_type underflow_gzip() {
		for (;;) {
			if (!in_member_) {
				// The previous member ended cleanly. If there is more input,
				// it has to be the start of another valid gzip member.
				if (!ensure_compressed_input()) {
					check_bgzf_eof();
					done_ = true;
					return traits_type::eof();
				}
				if (inflateReset(&stream_) != Z_OK) {
					fail("zlib reset failed");
					return traits_type::eof();
				}
				track_header();
				if (failed_) return traits_type::eof();
				in_member_ = true;
			}

			if (stream_.avail_in == 0) {
				if (!ensure_compressed_input()) {
					// Input ended before inflate reported the end of the member.
					fail("unexpected end of compressed input (file truncated or incomplete)");
					return traits_type::eof();
				}
			}

			stream_.next_out = reinterpret_cast<Bytef*>(output_.data());
			stream_.avail_out = static_cast<uInt>(output_.size());
			int status = inflate(&stream_, Z_NO_FLUSH);
			size_t produced = output_.size() - stream_.avail_out;

			if (status == Z_STREAM_END) {
				end_member();
				if (failed_) return traits_type::eof();
				in_member_ = false;
				if (produced > 0) {
					setg(reinterpret_cast<char*>(output_.data()),
					     reinterpret_cast<char*>(output_.data()),
					     reinterpret_cast<char*>(output_.data() + produced));
					return traits_type::to_int_type(*gptr());
				}
				// Empty member (for example the BGZF EOF marker): look for the
				// next member or a clean end of file.
				continue;
			}

			if (status == Z_OK) {
				if (produced > 0) {
					setg(reinterpret_cast<char*>(output_.data()),
					     reinterpret_cast<char*>(output_.data()),
					     reinterpret_cast<char*>(output_.data() + produced));
					return traits_type::to_int_type(*gptr());
				}
				if ((stream_.avail_in == 0) && input_eof_) {
					fail("unexpected end of compressed input (file truncated or incomplete)");
					return traits_type::eof();
				}
				continue;
			}

			if (status == Z_BUF_ERROR) {
				if (produced > 0) {
					setg(reinterpret_cast<char*>(output_.data()),
					     reinterpret_cast<char*>(output_.data()),
					     reinterpret_cast<char*>(output_.data() + produced));
					return traits_type::to_int_type(*gptr());
				}
				if ((stream_.avail_in == 0) && input_eof_) {
					fail("unexpected end of compressed input (file truncated or incomplete)");
					return traits_type::eof();
				}
				if ((stream_.avail_in == 0) && !input_eof_) continue;
				fail("gzip decompression made no progress");
				return traits_type::eof();
			}

			fail("compressed input error: " +
			     std::string(stream_.msg != nullptr ? stream_.msg : zError(status)));
			return traits_type::eof();
		}
	}
};

/** std::istream backed by a GzFileBuffer. **/
class GzInputStream : public std::istream {
public:
	explicit GzInputStream(const std::string& filename,
	                       std::shared_ptr<ReadErrorState> error_state = nullptr)
		: std::istream(nullptr),
		  error_state_(error_state ? error_state : std::make_shared<ReadErrorState>()),
		  buffer_(filename, error_state_) {
		init(&buffer_);
	}

	GzInputStream(const GzInputStream&) = delete;
	GzInputStream& operator=(const GzInputStream&) = delete;

	std::shared_ptr<ReadErrorState> error_state() const { return error_state_; }
	bool failed() const { return buffer_.failed(); }

private:
	std::shared_ptr<ReadErrorState> error_state_;
	GzFileBuffer buffer_;
};

/**
 * Split the whitespace-separated list of input files accepted by -i.
 * This matches the file list handling of the previous Jellyfish integration.
 **/
inline std::vector<std::string> split_file_paths(const std::string& paths) {
	std::vector<std::string> files;
	std::istringstream stream(paths);
	std::string path;
	while (stream >> path) files.push_back(path);
	return files;
}

#endif // GZSTREAM_HPP
