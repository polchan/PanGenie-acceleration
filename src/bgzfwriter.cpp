#include "bgzfwriter.hpp"
#include "atomicfile.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace {
// 65280 is the block size used by htslib/bgzip. It leaves enough room for
// deflate overhead and the BGZF header/trailer within the 64 KiB limit.
const size_t BGZF_BLOCK_SIZE = 65280;
const size_t BGZF_HEADER_SIZE = 18;
const unsigned char BGZF_EOF_MARKER[28] = {
	0x1f, 0x8b, 0x08, 0x04, 0x00, 0x00, 0x00, 0x00,
	0x00, 0xff, 0x06, 0x00, 0x42, 0x43, 0x02, 0x00,
	0x1b, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00
};

void write_checked(FILE* file, const void* data, size_t length, const std::string& filename) {
	if (length == 0) return;
	if (std::fwrite(data, 1, length, file) != length) {
		throw std::runtime_error("BgzfWriter: error while writing " + filename + ".");
	}
}

} // namespace

BgzfWriter::BgzfWriter(std::string filename, int compression_level)
	: filename_(std::move(filename)),
	  temp_filename_(make_atomic_temp_filename(filename_)),
	  file_(std::fopen(temp_filename_.c_str(), "wb")),
	  stream_(),
	  stream_initialized_(false),
	  closed_(false),
	  failed_(false),
	  uncompressed_(BGZF_BLOCK_SIZE),
	  compressed_(65536),
	  uncompressed_size_(0) {
	if (file_ == nullptr) {
		int error_number = errno;
		throw std::runtime_error("BgzfWriter: output file " + filename_ +
		                         " cannot be opened: " + std::strerror(error_number) +
		                         ". Note that the directory must exist.");
	}
	std::memset(&stream_, 0, sizeof(stream_));
	if (deflateInit2(&stream_, compression_level, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
		std::fclose(file_);
		file_ = nullptr;
		std::remove(temp_filename_.c_str());
		throw std::runtime_error("BgzfWriter: zlib initialization failed.");
	}
	stream_initialized_ = true;
}

BgzfWriter::~BgzfWriter() {
	if (!closed_) discard();
}

bool BgzfWriter::is_open() const {
	return file_ != nullptr && !closed_;
}

void BgzfWriter::write(const char* data, size_t length) {
	if (closed_ || failed_) {
		throw std::runtime_error("BgzfWriter: attempt to write to a closed output file.");
	}
	try {
		while (length > 0) {
			size_t available = uncompressed_.size() - uncompressed_size_;
			size_t n = std::min(available, length);
			std::memcpy(uncompressed_.data() + uncompressed_size_, data, n);
			uncompressed_size_ += n;
			data += n;
			length -= n;
			if (uncompressed_size_ == uncompressed_.size()) flush_block();
		}
	} catch (...) {
		failed_ = true;
		throw;
	}
}

void BgzfWriter::flush_block() {
	if (uncompressed_size_ == 0) return;

	// Compress the block into the area after the BGZF fixed header. The last
	// 8 bytes of the 64 KiB block are reserved for CRC32 and ISIZE.
	stream_.next_in = uncompressed_.data();
	stream_.avail_in = static_cast<uInt>(uncompressed_size_);
	stream_.next_out = compressed_.data() + BGZF_HEADER_SIZE;
	stream_.avail_out = static_cast<uInt>(compressed_.size() - BGZF_HEADER_SIZE - 8);
	stream_.total_out = 0;
	int status = deflate(&stream_, Z_FINISH);
	if (status != Z_STREAM_END) {
		throw std::runtime_error("BgzfWriter: error while compressing output.");
	}
	size_t compressed_size = stream_.total_out;
	if (compressed_size > compressed_.size() - BGZF_HEADER_SIZE - 8) {
		throw std::runtime_error("BgzfWriter: compressed block is too large.");
	}

	uint32_t block_size = static_cast<uint32_t>(BGZF_HEADER_SIZE + compressed_size + 8);
	if (block_size > 65536) {
		throw std::runtime_error("BgzfWriter: block exceeds the BGZF 64 KiB limit.");
	}
	uint16_t bsize = static_cast<uint16_t>(block_size - 1);

	unsigned char header[BGZF_HEADER_SIZE] = {
		0x1f, 0x8b, 0x08, 0x04, // ID1, ID2, CM=deflate, FLG=FEXTRA
		0x00, 0x00, 0x00, 0x00, // MTIME
		0x00,                   // XFL
		0xff,                   // OS (unknown)
		0x06, 0x00,             // XLEN
		0x42, 0x43,             // subfield ID "BC"
		0x02, 0x00,             // SLEN
		static_cast<unsigned char>(bsize & 0xff),
		static_cast<unsigned char>((bsize >> 8) & 0xff)
	};
	unsigned char footer[8];
	uint32_t crc = crc32(0L, Z_NULL, 0);
	crc = crc32(crc, uncompressed_.data(), static_cast<uInt>(uncompressed_size_));
	uint32_t isize = static_cast<uint32_t>(uncompressed_size_);
	footer[0] = static_cast<unsigned char>(crc & 0xff);
	footer[1] = static_cast<unsigned char>((crc >> 8) & 0xff);
	footer[2] = static_cast<unsigned char>((crc >> 16) & 0xff);
	footer[3] = static_cast<unsigned char>((crc >> 24) & 0xff);
	footer[4] = static_cast<unsigned char>(isize & 0xff);
	footer[5] = static_cast<unsigned char>((isize >> 8) & 0xff);
	footer[6] = static_cast<unsigned char>((isize >> 16) & 0xff);
	footer[7] = static_cast<unsigned char>((isize >> 24) & 0xff);

	write_checked(file_, header, sizeof(header), "BGZF output");
	write_checked(file_, compressed_.data() + BGZF_HEADER_SIZE, compressed_size, "BGZF output");
	write_checked(file_, footer, sizeof(footer), "BGZF output");

	uncompressed_size_ = 0;
	if (deflateReset(&stream_) != Z_OK) {
		throw std::runtime_error("BgzfWriter: zlib reset failed.");
	}
}

void BgzfWriter::write_eof_marker(FILE* file) {
	write_checked(file, BGZF_EOF_MARKER, sizeof(BGZF_EOF_MARKER), "BGZF output");
}

void BgzfWriter::close() {
	if (closed_) return;
	if (failed_) {
		discard();
		throw std::runtime_error("BgzfWriter: cannot finalize after a previous write error.");
	}
	try {
		flush_block();
		write_eof_marker(file_);
		if (std::fflush(file_) != 0) {
			throw std::runtime_error("BgzfWriter: error while flushing BGZF output.");
		}
		if (std::fclose(file_) != 0) {
			file_ = nullptr;
			throw std::runtime_error("BgzfWriter: error while closing BGZF output.");
		}
		file_ = nullptr;
		if (std::rename(temp_filename_.c_str(), filename_.c_str()) != 0) {
			int error_number = errno;
			throw std::runtime_error("BgzfWriter: cannot replace " + filename_ +
			                         ": " + std::strerror(error_number));
		}
		temp_filename_.clear();
		closed_ = true;
		if (stream_initialized_) {
			deflateEnd(&stream_);
			stream_initialized_ = false;
		}
	} catch (...) {
		failed_ = true;
		discard();
		throw;
	}
}

void BgzfWriter::discard() {
	if (file_ != nullptr) {
		std::fclose(file_);
		file_ = nullptr;
	}
	if (!temp_filename_.empty()) {
		std::remove(temp_filename_.c_str());
		temp_filename_.clear();
	}
	if (stream_initialized_) {
		deflateEnd(&stream_);
		stream_initialized_ = false;
	}
	closed_ = true;
}

void BgzfWriter::abort() {
	discard();
}

BgzfStreamBuf::BgzfStreamBuf(std::string filename, int compression_level)
	: writer_(filename, compression_level),
	  buffer_(BGZF_BLOCK_SIZE),
	  finished_(false) {
	setp(buffer_.data(), buffer_.data() + buffer_.size());
}

BgzfStreamBuf::~BgzfStreamBuf() {
	abort();
}

bool BgzfStreamBuf::flush_buffer() {
	std::ptrdiff_t n = pptr() - pbase();
	if (n > 0) {
		writer_.write(pbase(), static_cast<size_t>(n));
	}
	setp(buffer_.data(), buffer_.data() + buffer_.size());
	return true;
}

void BgzfStreamBuf::finish() {
	if (finished_) return;
	flush_buffer();
	writer_.close();
	finished_ = true;
}

void BgzfStreamBuf::abort() {
	if (finished_) return;
	writer_.abort();
	finished_ = true;
}

BgzfStreamBuf::int_type BgzfStreamBuf::overflow(int_type ch) {
	if (!flush_buffer()) return traits_type::eof();
	if (ch != traits_type::eof()) {
		if (pptr() == epptr()) return traits_type::eof();
		*pptr() = static_cast<char>(ch);
		pbump(1);
	}
	return traits_type::not_eof(ch);
}

std::streamsize BgzfStreamBuf::xsputn(const char* data, std::streamsize length) {
	std::streamsize written = 0;
	while (length > 0) {
		std::ptrdiff_t space = epptr() - pptr();
		if (space == 0) {
			flush_buffer();
			space = epptr() - pptr();
		}
		std::streamsize n = std::min<std::streamsize>(length, space);
		std::memcpy(pptr(), data, static_cast<size_t>(n));
		pbump(static_cast<int>(n));
		data += n;
		length -= n;
		written += n;
	}
	return written;
}

int BgzfStreamBuf::sync() {
	flush_buffer();
	return 0;
}

BgzfOutputStream::BgzfOutputStream(std::string filename, int compression_level)
	: buffer_(filename, compression_level),
	  stream_(&buffer_) {}

BgzfOutputStream::~BgzfOutputStream() {
	abort();
}

std::ostream& BgzfOutputStream::stream() {
	return stream_;
}

void BgzfOutputStream::close() {
	if (buffer_.is_finished()) return;
	try {
		stream_.flush();
		if (stream_.fail()) {
			throw std::runtime_error("BgzfOutputStream: error while writing BGZF output.");
		}
		buffer_.finish();
	} catch (...) {
		buffer_.abort();
		throw;
	}
}

void BgzfOutputStream::abort() {
	if (buffer_.is_finished()) return;
	buffer_.abort();
}
