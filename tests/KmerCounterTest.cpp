#include "catch.hpp"
#include "utils.hpp"
#include "../src/jellyfishcounter.hpp"
#include "../src/jellyfishreader.hpp"
#include "../src/gzstream.hpp"
#include <vector>
#include <string>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <zlib.h>

using namespace std;

namespace {
void write_gzip_text(const string& filename, const string& content) {
	std::remove(filename.c_str());
	gzFile file = gzopen(filename.c_str(), "wb");
	REQUIRE(file != nullptr);
	int written = gzwrite(file, content.data(), static_cast<unsigned int>(content.size()));
	REQUIRE(written == static_cast<int>(content.size()));
	gzclose(file);
}

string make_fastq(size_t nr_reads) {
	string result;
	string sequence = "ACGTACGTACGTACGTACGTACGTACGTACGTACGTACGTACGTACGTAC";
	for (size_t i = 0; i < nr_reads; ++i) {
		result += "@read" + std::to_string(i) + "\n";
		result += sequence + "\n+\n";
		result += string(sequence.size(), 'I') + "\n";
	}
	return result;
}

void rewrite_file_without_last_bytes(const string& filename, size_t nr_bytes_to_remove) {
	ifstream input(filename, ios::binary | ios::ate);
	REQUIRE(input.good());
	streamsize size = input.tellg();
	REQUIRE(size > static_cast<streamsize>(nr_bytes_to_remove));
	input.seekg(0);
	vector<char> data(static_cast<size_t>(size));
	input.read(data.data(), size);
	input.close();

	ofstream output(filename, ios::binary | ios::trunc);
	REQUIRE(output.good());
	output.write(data.data(), size - static_cast<streamsize>(nr_bytes_to_remove));
}

void flip_file_byte(const string& filename, size_t offset) {
	ifstream input(filename, ios::binary);
	REQUIRE(input.good());
	vector<char> data((istreambuf_iterator<char>(input)), istreambuf_iterator<char>());
	input.close();
	REQUIRE(offset < data.size());
	data[offset] = static_cast<char>(data[offset] ^ 0x01);

	ofstream output(filename, ios::binary | ios::trunc);
	REQUIRE(output.good());
	output.write(data.data(), static_cast<streamsize>(data.size()));
}

size_t get_file_size(const string& filename) {
	ifstream input(filename, ios::binary | ios::ate);
	REQUIRE(input.good());
	return static_cast<size_t>(input.tellg());
}
}

TEST_CASE("JellyfishCounter", "[JellyfishCounter]") {
	JellyfishCounter counter("../tests/data/reads.fa", 10);
	string read = "ATGCTGTAAAAAAACGGC";
	for (size_t i = 0; i < read.size()-9; ++i) {
		string kmer = read.substr(i,10);
		REQUIRE(counter.getKmerAbundance(kmer) == 1);
	}
	KmerCounter* t = new JellyfishCounter ("../tests/data/reads.fa", 10);
	delete t;
}

TEST_CASE("JellyfishCounter_if", "[JellyfishCounter_if]") {
	JellyfishCounter counter("../tests/data/reads.fa", {"../tests/data/kmerfile.fa"}, 10);
	// these two kmers are in kmerfile.fa and should have been counted
	REQUIRE(counter.getKmerAbundance("ATGCTGTAAA") == 1);
	REQUIRE(counter.getKmerAbundance("TGCTGTAAAA") == 1);
	// the following kmers are not contained in kmerfile.fa, thus they should have count 0
	string kmers = "GCTGTAAAAAAACGGC";
	for (size_t i = 0; i < kmers.size()-9; ++i) {
		string kmer = kmers.substr(i,10);
		REQUIRE(counter.getKmerAbundance(kmer) == 0);
	}
}

TEST_CASE("JellyfishCounter gzip fastq and multiple input files", "[JellyfishCounter_gzip]") {
	// Two gzip-compressed FASTQ files, passed as a whitespace-separated file
	// list. PanGenie must decompress them while counting, without requiring
	// either file to be decompressed beforehand.
	string file1 = "./pangenie-test-reads-1.fastq.gz";
	string file2 = "./pangenie-test-reads-2.fastq.gz";
	string seq1 = "ATGCTGTAAAAAAACGGC";
	string seq2 = "TTTTCCCCAAAAGGGGTT";
	write_gzip_text(file1, "@read1\n" + seq1 + "\n+\n" + string(seq1.size(), 'I') + "\n");
	write_gzip_text(file2, "@read2\n" + seq2 + "\n+\n" + string(seq2.size(), 'I') + "\n");

	JellyfishCounter counter(file1 + " " + file2, 10);
	REQUIRE(counter.getKmerAbundance(seq1.substr(0,10)) == 1);
	REQUIRE(counter.getKmerAbundance(seq2.substr(0,10)) == 1);

	// The same holds when a single compressed file is supplied.
	JellyfishCounter single_counter(file1, 10);
	REQUIRE(single_counter.getKmerAbundance(seq1.substr(0,10)) == 1);

	std::remove(file1.c_str());
	std::remove(file2.c_str());
}

TEST_CASE("JellyfishCounter rejects truncated gzip input", "[JellyfishCounter_gzip_integrity]") {
	string filename = "./pangenie-test-truncated.fastq.gz";
	write_gzip_text(filename, make_fastq(200));
	rewrite_file_without_last_bytes(filename, 8);

	REQUIRE_THROWS_AS(JellyfishCounter(filename, 10, 1, 100000), runtime_error);
	std::remove(filename.c_str());

	write_gzip_text(filename, make_fastq(500));
	rewrite_file_without_last_bytes(filename, 500);
	REQUIRE_THROWS_AS(JellyfishCounter(filename, 10, 1, 100000), runtime_error);
	std::remove(filename.c_str());
}

TEST_CASE("JellyfishCounter rejects corrupted gzip payload", "[JellyfishCounter_gzip_integrity]") {
	string filename = "./pangenie-test-corrupt.fastq.gz";
	write_gzip_text(filename, make_fastq(500));
	flip_file_byte(filename, 100);

	REQUIRE_THROWS_AS(JellyfishCounter(filename, 10, 1, 100000), runtime_error);
	std::remove(filename.c_str());
}

TEST_CASE("JellyfishCounter rejects corrupted gzip checksum", "[JellyfishCounter_gzip_integrity]") {
	string filename = "./pangenie-test-badcrc.fastq.gz";
	write_gzip_text(filename, make_fastq(200));
	// The last 8 bytes of a gzip member are CRC32 and ISIZE.
	flip_file_byte(filename, get_file_size(filename) - 8);

	REQUIRE_THROWS_AS(JellyfishCounter(filename, 10, 1, 100000), runtime_error);
	std::remove(filename.c_str());
}

TEST_CASE("JellyfishReader", "[JellyfishReader]") {
	JellyfishReader reader ("../tests/data/reads.jf", 10);
	string read = "ATGCTGTAAAAAAACGGC";
	for (size_t i = 0; i < read.size()-9; ++i) {
		string kmer = read.substr(i,10);
		REQUIRE(reader.getKmerAbundance(kmer) == 1);
	}

	// reads where counted without the -C option
	REQUIRE_THROWS(JellyfishReader("../tests/data/reads.no-canonical.jf", 10));

	// wrong kmer size used
	REQUIRE_THROWS(JellyfishReader("../tests/data/reads.jf", 11));

}
