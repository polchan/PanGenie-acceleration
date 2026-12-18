#include "catch.hpp"
#include "../src/fastareader.hpp"
#include "../src/graphbuilder.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <zlib.h>

using namespace std;

namespace {
string read_text_file(const string& filename) {
	ifstream input(filename, ios::binary);
	return string((istreambuf_iterator<char>(input)), istreambuf_iterator<char>());
}

void write_gzip_file(const string& filename, const string& content) {
	std::remove(filename.c_str());
	gzFile file = gzopen(filename.c_str(), "wb");
	REQUIRE(file != nullptr);
	int written = gzwrite(file, content.data(), static_cast<unsigned int>(content.size()));
	REQUIRE(written == static_cast<int>(content.size()));
	gzclose(file);
}

void remove_last_bytes(const string& filename, size_t nr_bytes) {
	ifstream input(filename, ios::binary | ios::ate);
	REQUIRE(input.good());
	streamsize size = input.tellg();
	REQUIRE(size > static_cast<streamsize>(nr_bytes));
	input.seekg(0);
	vector<char> data(static_cast<size_t>(size));
	input.read(data.data(), size);
	input.close();

	ofstream output(filename, ios::binary | ios::trunc);
	REQUIRE(output.good());
	output.write(data.data(), size - static_cast<streamsize>(nr_bytes));
}
}

TEST_CASE("FastaReader reads gzip-compressed reference", "[FastaReader][gzip]") {
	string compressed = "./pangenie-gzip-reference.fa.gz";
	write_gzip_file(compressed, read_text_file("../tests/data/small1.fa"));

	FastaReader plain("../tests/data/small1.fa");
	FastaReader gzip(compressed);
	REQUIRE(gzip.contains_name("chrA"));
	REQUIRE(gzip.contains_name("chrB"));
	REQUIRE(gzip.contains_name("chrC"));
	REQUIRE(gzip.get_size_of("chrA") == plain.get_size_of("chrA"));
	REQUIRE(gzip.get_size_of("chrB") == plain.get_size_of("chrB"));
	REQUIRE(gzip.get_size_of("chrC") == plain.get_size_of("chrC"));

	std::remove(compressed.c_str());
}

TEST_CASE("GraphBuilder reads gzip-compressed reference and VCF", "[GraphBuilder][gzip]") {
	string compressed_fasta = "./pangenie-gzip-graph.fa.gz";
	string compressed_vcf = "./pangenie-gzip-graph.vcf.gz";
	write_gzip_file(compressed_fasta, read_text_file("../tests/data/small1.fa"));
	write_gzip_file(compressed_vcf, read_text_file("../tests/data/small1.vcf"));

	map<string, shared_ptr<Graph>> plain_graph;
	map<string, shared_ptr<Graph>> gzip_graph;
	GraphBuilder plain_builder("../tests/data/small1.vcf", "../tests/data/small1.fa", plain_graph,
	                           "./pangenie-gzip-plain-segments.fa", 10, false);
	GraphBuilder gzip_builder(compressed_vcf, compressed_fasta, gzip_graph,
	                          "./pangenie-gzip-compressed-segments.fa", 10, false);

	REQUIRE(gzip_graph.size() == plain_graph.size());
	for (const auto& chromosome : plain_graph) {
		REQUIRE(gzip_graph.find(chromosome.first) != gzip_graph.end());
		REQUIRE(gzip_graph.at(chromosome.first)->size() == chromosome.second->size());
	}

	std::remove(compressed_fasta.c_str());
	std::remove(compressed_vcf.c_str());
	std::remove("./pangenie-gzip-plain-segments.fa");
	std::remove("./pangenie-gzip-compressed-segments.fa");
}

TEST_CASE("GraphBuilder rejects truncated gzip VCF", "[GraphBuilder][gzip]") {
	string compressed_vcf = "./pangenie-gzip-broken.vcf.gz";
	write_gzip_file(compressed_vcf, read_text_file("../tests/data/small1.vcf"));
	remove_last_bytes(compressed_vcf, 8);

	map<string, shared_ptr<Graph>> graph;
	REQUIRE_THROWS(GraphBuilder(compressed_vcf, "../tests/data/small1.fa", graph,
	                            "./pangenie-gzip-broken-segments.fa", 10, false));
	std::remove(compressed_vcf.c_str());
	std::remove("./pangenie-gzip-broken-segments.fa");
}
