#ifndef BGZFWRITER_HPP
#define BGZFWRITER_HPP

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <ostream>
#include <streambuf>
#include <string>
#include <vector>

#include <zlib.h>

/**
 * Minimal BGZF writer.
 *
 * BGZF is the blocked gzip format used by htslib/bgzip. Unlike plain gzip,
 * BGZF files can be indexed and randomly accessed by bcftools/samtools.
 * Only zlib is required, so no extra runtime dependency is introduced.
 **/
class BgzfWriter {
public:
	explicit BgzfWriter(std::string filename, int compression_level = Z_DEFAULT_COMPRESSION);
	~BgzfWriter();

	BgzfWriter(const BgzfWriter&) = delete;
	BgzfWriter& operator=(const BgzfWriter&) = delete;

	/** append uncompressed bytes; data are split into independent BGZF blocks **/
	void write(const char* data, size_t length);
	/**
	 * Flush remaining data, write the BGZF EOF marker, close the temporary
	 * file and atomically rename it over the target file.
	 **/
	void close();
	/** close and delete the temporary file without touching the target **/
	void abort();
	bool is_open() const;
	const std::string& filename() const { return filename_; }
	const std::string& temp_filename() const { return temp_filename_; }

private:
	std::string filename_;
	std::string temp_filename_;
	FILE* file_;
	z_stream stream_;
	bool stream_initialized_;
	bool closed_;
	bool failed_;
	std::vector<unsigned char> uncompressed_;
	std::vector<unsigned char> compressed_;
	size_t uncompressed_size_;

	void flush_block();
	void discard();
	static void write_eof_marker(FILE* file);
};

/** std::streambuf adapter that turns a BgzfWriter into a normal output stream. **/
class BgzfStreamBuf : public std::streambuf {
public:
	explicit BgzfStreamBuf(std::string filename, int compression_level = Z_DEFAULT_COMPRESSION);
	~BgzfStreamBuf() override;

	/** flush the current buffer and finish the BGZF file **/
	void finish();
	/** discard buffered data and the temporary file **/
	void abort();
	bool is_finished() const { return finished_; }

protected:
	int_type overflow(int_type ch) override;
	std::streamsize xsputn(const char* data, std::streamsize length) override;
	int sync() override;

private:
	BgzfWriter writer_;
	std::vector<char> buffer_;
	bool finished_;

	bool flush_buffer();
};

/** Convenience wrapper providing a std::ostream writing BGZF. **/
class BgzfOutputStream {
public:
	explicit BgzfOutputStream(std::string filename, int compression_level = Z_DEFAULT_COMPRESSION);
	~BgzfOutputStream();

	std::ostream& stream();
	void close();
	void abort();

private:
	BgzfStreamBuf buffer_;
	std::ostream stream_;
};

#endif // BGZFWRITER_HPP
