#ifndef JELLYFISHCOUNTER_HPP
#define JELLYFISHCOUNTER_HPP

#include <map>
#include <vector>
#include <string>
#include <mutex>
#include <jellyfish/mer_dna.hpp>
#include <jellyfish/thread_exec.hpp>
#include <jellyfish/hash_counter.hpp>
#include <jellyfish/mer_overlap_sequence_parser.hpp>
#include <jellyfish/mer_iterator.hpp>
#include "kmercounter.hpp"
#include "sequenceutils.hpp"
#include "gzstream.hpp"
#ifdef PANGENIE_ACCELERATION
#include <cstdlib>
#include "bridge.hpp"
#endif

/**
* Counts Kmers in DNA-sequences (given in FASTQ-format) using jellyfish.
 **/


enum OPERATION { COUNT, PRIME, UPDATE };

/**
 * Replacement for jellyfish::stream_manager<char**> that opens input files
 * through zlib. This enables direct reading of gzip/bgzip-compressed FASTA
 * and FASTQ files without writing a decompressed temporary file to disk.
 **/
class GzipStreamManager {
public:
	explicit GzipStreamManager(const std::vector<std::string>& files)
		: files_(files), next_file_(0), error_state_(std::make_shared<ReadErrorState>()) {}

#ifdef PANGENIE_ACCELERATION
	static int read_mode() {
		const char* mode = std::getenv("TRIAL_IO");
		if (!mode || std::string(mode) == "0") return 0;
		if (std::string(mode) == "7") return 7;
		throw std::runtime_error("TRIAL_IO must be 0 or 7");
	}
	const int mode_ = read_mode();
	int nb_streams() const { return mode_ == 7 && files_.size() > 1 ? 2 : 1; }
#else
	int nb_streams() const { return 1; }
#endif

	jellyfish::stream_type next() {
		std::lock_guard<std::mutex> lock(mutex_);
		jellyfish::stream_type result;
		if (error_state_->failed() || (next_file_ >= files_.size())) return result;
		const std::string& filename = files_[next_file_++];
#ifdef PANGENIE_ACCELERATION
		result.standard.reset(trial_open(filename, error_state_, mode_));
#else
		result.standard.reset(new GzInputStream(filename, error_state_));
#endif
		return result;
	}

	void throw_if_error() const {
		error_state_->throw_if_failed();
	}

private:
	std::vector<std::string> files_;
	size_t next_file_;
	std::shared_ptr<ReadErrorState> error_state_;
	std::mutex mutex_;
};

// using example from: Jellyfish-2/examples/jf_count_dump/jf_count_dump.cc
typedef jellyfish::cooperative::hash_counter<jellyfish::mer_dna>	mer_hash_type;
typedef jellyfish::mer_overlap_sequence_parser<GzipStreamManager>	sequence_parser_type;
typedef jellyfish::mer_iterator<sequence_parser_type, jellyfish::mer_dna>	mer_iterator_type;

class mer_counter : public jellyfish::thread_exec {
	mer_hash_type& mer_hash_;
	GzipStreamManager streams_;
	sequence_parser_type parser_;
  const bool canonical_;
	OPERATION op_;

public:
	mer_counter(int nb_threads, mer_hash_type& mer_hash,
	const std::vector<std::string>& files,
	bool canonical, OPERATION op)
	: mer_hash_(mer_hash)
	, streams_(files)
	, parser_(jellyfish::mer_dna::k(), streams_.nb_streams(), 3 * nb_threads, 4096, streams_)
	, canonical_(canonical)
	, op_(op)
{ }

	void throw_if_error() const {
		streams_.throw_if_error();
	}

	virtual void start(int thid) {
		mer_iterator_type mers(parser_, canonical_);

		switch(op_) {
			case COUNT:
				for( ; mers; ++mers)
					mer_hash_.add(*mers, 1);
				break;

			case PRIME:
				for( ; mers; ++mers)
					mer_hash_.set(*mers);
				break;

			case UPDATE:
				jellyfish::mer_dna tmp;
				for( ; mers; ++mers)
					mer_hash_.update_add(*mers, 1, tmp);
				break;
		}

		mer_hash_.done();
	}
};


class JellyfishCounter : public KmerCounter {
public:
	/** 
	* @param readfile name of the FASTQ-files containing reads
	* @param *params parameters for GATB-Kmercounter
	* @param name of the output file
	**/
	JellyfishCounter(std::string readfile, size_t kmer_size, size_t nr_threads = 1, uint64_t hash = 3000000000);

	/** 
	* @param readfile name of the FASTQ-files containing reads
	* @param kmerfile only count kmers contained in sequences given in these FASTQ-files
	* @param *params parameters for GATB-Kmercounter
	* @param name of the output file
	**/
	JellyfishCounter (std::string readfile, std::vector<std::string> kmerfiles, size_t kmer_size, size_t nr_threads = 1, uint64_t hash = 3000000000);

	~JellyfishCounter();
	
	/** get the abundance of given kmer (string) **/
	size_t getKmerAbundance(std::string kmer);

	/** get the abundance of given kmer (jellyfish kmer) **/
	size_t getKmerAbundance(jellyfish::mer_dna jelly_kmer);

	/** compute the kmer coverage relative to the number of kmers in the genome **/
	size_t computeKmerCoverage(size_t genome_kmers);

	/** computes kmer abundance histogram and returns the three highest peaks **/
	size_t computeHistogram(size_t max_count, bool largest_peak, std::string filename = "");

private:
	mer_hash_type* jellyfish_hash;
};
#endif // JELLYFISHCOUNTER_HPP
