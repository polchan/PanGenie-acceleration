#ifndef VCFOUTPUT_HPP
#define VCFOUTPUT_HPP

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <utility>

#include "atomicfile.hpp"
#include "bgzfwriter.hpp"

/**
 * Atomic plain-text output stream used for the legacy uncompressed VCF mode.
 * The target file is only replaced after a successful flush/close.
 **/
class PlainTextOutputStream {
public:
	explicit PlainTextOutputStream(std::string filename)
		: filename_(std::move(filename)),
		  temp_filename_(make_atomic_temp_filename(filename_)),
		  stream_(temp_filename_, std::ios::binary | std::ios::trunc),
		  finished_(false) {
		if (!stream_.is_open()) {
			throw std::runtime_error("PlainTextOutputStream: output file " + filename_ +
			                         " cannot be opened. Note that the directory must exist.");
		}
	}

	~PlainTextOutputStream() {
		abort();
	}

	std::ostream& stream() { return stream_; }
	const std::string& filename() const { return filename_; }

	void close() {
		if (finished_) return;
		try {
			stream_.flush();
			if (stream_.fail()) {
				throw std::runtime_error("PlainTextOutputStream: error while writing " + filename_ + ".");
			}
			stream_.close();
			if (stream_.fail()) {
				throw std::runtime_error("PlainTextOutputStream: error while closing " + filename_ + ".");
			}
			if (std::rename(temp_filename_.c_str(), filename_.c_str()) != 0) {
				int error_number = errno;
				throw std::runtime_error("PlainTextOutputStream: cannot replace " + filename_ +
				                         ": " + std::strerror(error_number));
			}
			temp_filename_.clear();
			finished_ = true;
		} catch (...) {
			abort();
			throw;
		}
	}

	void abort() {
		if (finished_) return;
		stream_.exceptions(std::ios::goodbit);
		if (stream_.is_open()) stream_.close();
		if (!temp_filename_.empty()) {
			std::remove(temp_filename_.c_str());
			temp_filename_.clear();
		}
		finished_ = true;
	}

private:
	std::string filename_;
	std::string temp_filename_;
	std::ofstream stream_;
	bool finished_;
};

/**
 * VCF output adapter selecting BGZF-compressed .vcf.gz or legacy plain .vcf.
 * Both modes write to a temporary file and atomically replace the target on a
 * successful close.
 **/
class VcfOutput {
public:
	VcfOutput(std::string filename, bool compressed);
	~VcfOutput();

	std::ostream& stream() {
		if (bgzf_) return bgzf_->stream();
		return plain_->stream();
	}

	void close() {
		if (!finished_) publish({this});
	}

	// Null entries stand for optional outputs that were not requested.
	static void publish(std::initializer_list<VcfOutput*> outputs, bool index = false);
	void abort();

	const std::string& filename() const { return filename_; }

private:
	std::string filename_;
	std::string directory_;
	std::filesystem::path previous_, staged_, csi_;
	std::unique_ptr<BgzfOutputStream> bgzf_;
	std::unique_ptr<PlainTextOutputStream> plain_;
	bool finished_ = false;
};

inline std::string vcf_output_filename(const std::string& prefix, bool compressed) {
	return prefix + (compressed ? ".vcf.gz" : ".vcf");
}

#endif // VCFOUTPUT_HPP
