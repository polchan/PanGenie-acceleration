#include "jellyfishcounter.hpp"
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <math.h>
#include <fstream>
#include "histogram.hpp"

using namespace std;

JellyfishCounter::JellyfishCounter (string readfile, size_t kmer_size, size_t nr_threads, uint64_t hash)
{
	jellyfish::mer_dna::k(kmer_size); // Set length of mers
	const uint64_t hash_size    = hash; // Initial size of hash, default = 3000000000.
	const uint32_t num_reprobes = 126;
	const uint32_t num_threads  = nr_threads; // Number of concurrent threads
	const uint32_t counter_len  = 7;  // Minimum length of counting field
	const bool canonical = true; // Use canonical representation

	// create the hash
	this->jellyfish_hash = new mer_hash_type(hash_size, jellyfish::mer_dna::k()*2, counter_len, num_threads, num_reprobes);

	try {
		// Input files may be plain or gzip/bgzip-compressed; the stream manager
		// decompresses them on the fly while Jellyfish consumes the k-mers.
		vector<string> files = split_file_paths(readfile);
		if (files.empty()) {
			throw runtime_error("JellyfishCounter: no read file given.");
		}

		// count kmers
		mer_counter jellyfish_counter(num_threads, (*jellyfish_hash), files, canonical, COUNT);
		jellyfish_counter.exec_join(num_threads);
		jellyfish_counter.throw_if_error();
	} catch (...) {
		delete this->jellyfish_hash;
		this->jellyfish_hash = nullptr;
		throw;
	}
}

JellyfishCounter::JellyfishCounter (string readfile, vector<string> kmerfiles, size_t kmer_size, size_t nr_threads, uint64_t hash)
{
	jellyfish::mer_dna::k(kmer_size); // Set length of mers
	const uint64_t hash_size    = hash; // Initial size of hash.
	const uint32_t num_reprobes = 126;
	const uint32_t num_threads  = nr_threads; // Number of concurrent threads
	const uint32_t counter_len  = 7;  // Minimum length of counting field
	const bool canonical = true; // Use canonical representation

	// create the hash
	this->jellyfish_hash = new mer_hash_type(hash_size, jellyfish::mer_dna::k()*2, counter_len, num_threads, num_reprobes);

	try {
		// convert the filenames to a file list
		vector<string> read_files = split_file_paths(readfile);
		if (read_files.empty()) {
			throw runtime_error("JellyfishCounter: no read file given.");
		}

		// process input kmers contained in the provided FASTQ files
		for (auto kmerfile : kmerfiles) {
			vector<string> kmer_files = split_file_paths(kmerfile);
			if (kmer_files.empty()) {
				throw runtime_error("JellyfishCounter: no kmer file given.");
			}
			mer_counter jellyfish_counter(num_threads, (*jellyfish_hash), kmer_files, canonical, PRIME);
			jellyfish_counter.exec_join(num_threads);
			jellyfish_counter.throw_if_error();
		}

		// process read kmers
		mer_counter jellyfish_counter(num_threads, (*jellyfish_hash), read_files, canonical, UPDATE);
		jellyfish_counter.exec_join(num_threads);
		jellyfish_counter.throw_if_error();
	} catch (...) {
		delete this->jellyfish_hash;
		this->jellyfish_hash = nullptr;
		throw;
	}
}

size_t JellyfishCounter::getKmerAbundance(string kmer){

	jellyfish::mer_dna jelly_kmer(kmer);
	jelly_kmer.canonicalize();
	uint64_t val = 0;
	const auto jf_ary = this->jellyfish_hash->ary();
	jf_ary->get_val_for_key(jelly_kmer, &val);
	return val;
}

size_t JellyfishCounter::getKmerAbundance(jellyfish::mer_dna jelly_kmer){

	jelly_kmer.canonicalize();
	uint64_t val = 0;
	const auto jf_ary = this->jellyfish_hash->ary();
	jf_ary->get_val_for_key(jelly_kmer, &val);
	return val;
}

size_t JellyfishCounter::computeKmerCoverage(size_t genome_kmers) {
	const auto jf_ary = this->jellyfish_hash->ary();
	const auto end = jf_ary->end();
	long double result = 0.0L;
	long double genome = 1.0L * genome_kmers;
	for (auto it = jf_ary->begin(); it != end; ++it) {
		auto& key_val = *it;
		long double count = 1.0L * key_val.second;
		result += (count/genome);
	}
	return (size_t) ceil(result);
}

size_t JellyfishCounter::computeHistogram(size_t max_count, bool largest_peak, string filename) {
	Histogram histogram(max_count);
	const auto jf_ary = this->jellyfish_hash->ary();
	const auto end = jf_ary->end();
	for (auto it = jf_ary->begin(); it != end; ++it) {
		auto& key_val = *it;
		if (key_val.second > 0) histogram.add_value(key_val.second);
	}
	// write histogram values to file
	if (filename != "") {
		histogram.write_to_file(filename);
	}
	// smooth the histogram
	histogram.smooth_histogram();
	// find peaks
	vector<size_t> peak_ids;
	vector<size_t> peak_values;
	histogram.find_peaks(peak_ids, peak_values);

	size_t kmer_coverage_estimate = compute_kmer_coverage(peak_ids, peak_values, largest_peak);

	// add expected abundance counts to end of hist file
	if (filename != "") {
		ofstream histofile;
		histofile.open(filename, ios::app);
		if (!histofile.good()) {
			stringstream ss;
			ss << "JellyfishCounter::computeHistogram: File " << filename << " cannot be created. Note that the filename must not contain non-existing directories." << endl;
			throw runtime_error(ss.str());
		}
		histofile << "parameters\t" << kmer_coverage_estimate/2.0 << '\t' << kmer_coverage_estimate << endl;
		histofile.close();
	}
	return kmer_coverage_estimate;
}

JellyfishCounter::~JellyfishCounter() {
	delete this->jellyfish_hash;
	this->jellyfish_hash = nullptr;
}
