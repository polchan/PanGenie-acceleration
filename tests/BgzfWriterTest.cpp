#include "catch.hpp"
#include "../src/bgzfwriter.hpp"
#include "../src/gzstream.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

using namespace std;

string read_gzip_text(const string& filename) {
	GzInputStream input(filename);
	string result;
	string line;
	while (getline(input, line)) {
		result += line;
		result += "\n";
	}
	REQUIRE_FALSE(input.error_state()->failed());
	return result;
}

TEST_CASE("BgzfWriter writes BGZF with valid header and payload", "[BgzfWriter]") {
	string filename = "./pangenie-bgzf-test.vcf.gz";
	string header = "##fileformat=VCFv4.2\n";
	string body(200000, 'A');
	body += "\n";

	{
		BgzfOutputStream out(filename);
		out.stream() << header << body;
		out.close();
	}

	ifstream raw(filename, ios::binary);
	REQUIRE(raw.good());
	unsigned char bgzf_header[18];
	raw.read(reinterpret_cast<char*>(bgzf_header), sizeof(bgzf_header));
	REQUIRE(raw.gcount() == static_cast<streamsize>(sizeof(bgzf_header)));
	REQUIRE(bgzf_header[0] == 0x1f);
	REQUIRE(bgzf_header[1] == 0x8b);
	REQUIRE(bgzf_header[3] == 0x04); // FEXTRA flag set
	REQUIRE(bgzf_header[12] == 0x42); // 'B'
	REQUIRE(bgzf_header[13] == 0x43); // 'C'
	REQUIRE(bgzf_header[14] == 0x02);
	REQUIRE(bgzf_header[15] == 0x00);

	// The compressed file must still be readable as a regular gzip stream and
	// reproduce exactly what was written, including across BGZF block borders.
	GzInputStream compressed(filename);
	string result;
	string line;
	while (getline(compressed, line)) {
		result += line;
		result += "\n";
	}
	REQUIRE(result == header + body);

	std::remove(filename.c_str());
}

TEST_CASE("BgzfOutputStream keeps an existing target until a successful close", "[BgzfWriter][atomic]") {
	string filename = "./pangenie-bgzf-atomic.vcf.gz";
	{
		BgzfOutputStream out(filename);
		out.stream() << "old result\n";
		out.close();
	}
	REQUIRE(read_gzip_text(filename) == "old result\n");

	// While a new temporary file is being written, the old target is untouched.
	try {
		BgzfOutputStream out(filename);
		out.stream() << "partial new result";
		REQUIRE(read_gzip_text(filename) == "old result\n");
		throw runtime_error("simulated failure while writing the VCF");
	} catch (const runtime_error&) {
	}
	REQUIRE(read_gzip_text(filename) == "old result\n");

	// Failure to create another output file must not publish the first writer.
	try {
		BgzfOutputStream first(filename);
		first.stream() << "partial first result";
		BgzfOutputStream second("./pangenie-no-such-directory/out.vcf.gz");
	} catch (const runtime_error&) {
	}
	REQUIRE(read_gzip_text(filename) == "old result\n");

	// A successful close atomically replaces the target.
	{
		BgzfOutputStream out(filename);
		out.stream() << "new result\n";
		out.close();
	}
	REQUIRE(read_gzip_text(filename) == "new result\n");

	std::remove(filename.c_str());
}

TEST_CASE("BgzfWriter removes its temporary file on failure", "[BgzfWriter][atomic]") {
	string filename = "./pangenie-bgzf-temp-cleanup.vcf.gz";
	std::remove(filename.c_str());
	string temporary;
	try {
		BgzfWriter writer(filename);
		temporary = writer.temp_filename();
		writer.write("partial", 7);
		throw runtime_error("simulated failure");
	} catch (const runtime_error&) {
	}
	REQUIRE_FALSE(temporary.empty());
	ifstream temp_file(temporary);
	REQUIRE_FALSE(temp_file.good());
	ifstream target(filename);
	REQUIRE_FALSE(target.good());
	std::remove(filename.c_str());
}

TEST_CASE("BGZF requires a final EOF block", "[BgzfWriter][integrity]") {
	const string path = "./pangenie-eof-test.gz";
	const string payload(160000, 'x');
	BgzfOutputStream out(path);
	out.stream() << payload;
	out.close();
	ifstream raw(path, ios::binary);
	string bytes((istreambuf_iterator<char>(raw)), {});
	raw.close();
	REQUIRE(bytes.size() > 28);
	size_t first_block = 1 + static_cast<unsigned char>(bytes[16]) + 256 * static_cast<unsigned char>(bytes[17]);
	REQUIRE(first_block < bytes.size() - 28);
	auto check = [&](const string& data, bool failed, size_t size) {
		ofstream(path, ios::binary) << data;
		GzInputStream input(path);
		string result((istreambuf_iterator<char>(input)), {});
		REQUIRE(input.failed() == failed);
		REQUIRE(result.size() == size);
	};
	check(bytes + bytes, false, 2 * payload.size());
	check(bytes.substr(0, first_block), true, 65280);
	check(bytes.substr(0, bytes.size() - 28), true, payload.size());
	check(bytes + bytes.substr(0, first_block), true, payload.size() + 65280);
	bytes[16] ^= 1;
	check(bytes, true, 0);
	std::remove(path.c_str());
}
