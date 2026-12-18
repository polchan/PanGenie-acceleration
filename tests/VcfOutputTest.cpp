#include "catch.hpp"
#include "../src/vcfoutput.hpp"
#include "../src/commandlineparser.hpp"
#include "../src/gzstream.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

using namespace std;

namespace {
string read_file_text(const string& filename) {
	ifstream input(filename, ios::binary);
	return string((istreambuf_iterator<char>(input)), istreambuf_iterator<char>());
}
}

TEST_CASE("VcfOutput writes legacy plain VCF atomically", "[VcfOutput]") {
	string filename = "./pangenie-vcfoutput-test.vcf";
	std::remove(filename.c_str());

	{
		VcfOutput out(filename, false);
		out.stream() << "##fileformat=VCFv4.2\nold result\n";
		out.close();
	}
	REQUIRE(read_file_text(filename) == "##fileformat=VCFv4.2\nold result\n");

	// A failure before close must not publish the partial output.
	try {
		VcfOutput out(filename, false);
		out.stream() << "partial new result";
		REQUIRE(read_file_text(filename) == "##fileformat=VCFv4.2\nold result\n");
		throw runtime_error("simulated failure");
	} catch (const runtime_error&) {
	}
	REQUIRE(read_file_text(filename) == "##fileformat=VCFv4.2\nold result\n");

	{
		VcfOutput out(filename, false);
		out.stream() << "new result\n";
		out.close();
	}
	REQUIRE(read_file_text(filename) == "new result\n");

	std::remove(filename.c_str());
}

TEST_CASE("vcf_output_filename selects compressed and legacy names", "[VcfOutput]") {
	REQUIRE(vcf_output_filename("result_genotyping", true) == "result_genotyping.vcf.gz");
	REQUIRE(vcf_output_filename("result_genotyping", false) == "result_genotyping.vcf");
}

TEST_CASE("Early return and failed sidecar staging preserve the previous files", "[VcfOutput][atomic]") {
	for (bool compressed : {false, true}) {
		const string path = vcf_output_filename("./pangenie-sidecar-test", compressed);
		const string tbi = path + ".tbi", csi = path + ".csi";
		ofstream(path) << "previous";
		ofstream(tbi) << "index";
		{
			VcfOutput out(path, compressed);
			out.stream() << "not committed";
		}
		REQUIRE(read_file_text(path) == "previous");
		REQUIRE(filesystem::create_directory(csi));
		{
			VcfOutput out(path, compressed);
			out.stream() << "new";
			REQUIRE_THROWS(out.close());
		}
		REQUIRE(read_file_text(path) == "previous");
		REQUIRE(read_file_text(tbi) == "index");
		REQUIRE(filesystem::is_directory(csi));
		filesystem::remove(csi);
		ofstream(csi) << "index 2";
		{
			VcfOutput out(path, compressed);
			out.stream().setstate(ios::badbit);
			REQUIRE_THROWS(out.close());
		}
		REQUIRE(read_file_text(path) == "previous");
		REQUIRE(read_file_text(tbi) == "index");
		REQUIRE(read_file_text(csi) == "index 2");
		VcfOutput out(path, compressed);
		out.stream() << "committed";
		out.close();
		REQUIRE_FALSE(filesystem::exists(tbi));
		REQUIRE_FALSE(filesystem::exists(csi));
		filesystem::remove(path);
	}
}

TEST_CASE("Repeated single-value options cannot silently replace earlier input", "[CommandLineParser]") {
	CommandLineParser parser;
	parser.add_mandatory_argument('i', "input");
	char program[] = "parser", option[] = "-i", first[] = "first", second[] = "second";
	char* args[] = {program, option, first, option, second, nullptr};
	optind = 0;
	REQUIRE_THROWS_AS(parser.parse(5, args), runtime_error);
	REQUIRE(parser.get_argument('i') == "first");
	optind = 0;
}

namespace {
struct OutputFixture {
	string root = "./vcf group-XXXXXX";
	string old_path = getenv("PATH") ? getenv("PATH") : "";
	OutputFixture() {
		if (!mkdtemp(root.data())) throw runtime_error("cannot make test directory");
	}
	~OutputFixture() {
		setenv("PATH", old_path.c_str(), 1);
		error_code ec;
		filesystem::remove_all(root, ec);
	}
	void use_local_tools() const { REQUIRE(setenv("PATH", root.c_str(), 1) == 0); }
	void check_cleanup() const {
		for (auto& entry : filesystem::directory_iterator(root)) REQUIRE_FALSE(entry.is_directory());
	}
};
}

TEST_CASE("All VCFs must finish before publishing the group", "[VcfOutput][atomic]") {
	for (bool compressed : {false, true}) {
		OutputFixture fixture;
		const string first = fixture.root + "/one", second = fixture.root + "/two";
		ofstream(first) << "previous";
		ofstream(first + ".csi") << "old CSI";
		VcfOutput a(first, compressed), b(second, compressed);
		a.stream() << "new";
		b.stream().setstate(ios::badbit);
		REQUIRE_THROWS(VcfOutput::publish({&a, nullptr, &b}));
		REQUIRE(read_file_text(first) == "previous");
		REQUIRE(read_file_text(first + ".csi") == "old CSI");
		REQUIRE_FALSE(filesystem::exists(second));
		fixture.check_cleanup();
	}
}

TEST_CASE("Roll back earlier replacements if a later rename fails", "[VcfOutput][atomic]") {
	for (bool previous : {true, false}) {
		OutputFixture fixture;
		const string first = fixture.root + "/one.vcf.gz", second = fixture.root + "/two.vcf.gz";
		if (previous) {
			ofstream(first) << "old data";
			ofstream(first + ".tbi") << "old TBI";
			ofstream(first + ".csi") << "old CSI";
		}
		ofstream(second) << "second old data";
		ofstream(second + ".csi") << "second old CSI";
		// Simulate a missing second staged file after both index jobs have succeeded.
		string stub = fixture.root + "/bcftools";
		ofstream(stub) << "#!/bin/sh\nset -eu\nflag=\"${6%/*/*}/called\"\n"
		               "if test -e \"$flag\"; then /bin/mv \"$6\" \"$4\"; "
		               "else echo index > \"$4\"; echo ok > \"$flag\"; fi\n";
		filesystem::permissions(stub, filesystem::perms::owner_exec, filesystem::perm_options::add);
		fixture.use_local_tools();
		VcfOutput a(first, true), b(second, true);
		a.stream() << "updated one";
		b.stream() << "updated two";
		REQUIRE_THROWS_AS(VcfOutput::publish({&a, &b}, true), filesystem::filesystem_error);
		REQUIRE(filesystem::exists(fixture.root + "/called"));
		if (previous) {
			REQUIRE(read_file_text(first) == "old data");
			REQUIRE(read_file_text(first + ".tbi") == "old TBI");
			REQUIRE(read_file_text(first + ".csi") == "old CSI");
		} else {
			REQUIRE_FALSE(filesystem::exists(first));
			REQUIRE_FALSE(filesystem::exists(first + ".csi"));
		}
		REQUIRE(read_file_text(second) == "second old data");
		REQUIRE(read_file_text(second + ".csi") == "second old CSI");
		fixture.check_cleanup();
	}
}

TEST_CASE("Missing bcftools fails only when indexing is requested", "[VcfOutput][atomic]") {
	OutputFixture fixture;
	fixture.use_local_tools();
	const string name = fixture.root + "/one.vcf.gz";
	ofstream(name) << "old data";
	ofstream(name + ".csi") << "old CSI";
	VcfOutput indexed(name, true);
	REQUIRE_THROWS_AS(VcfOutput::publish({&indexed}, true), system_error);
	REQUIRE(read_file_text(name) == "old data");
	REQUIRE(read_file_text(name + ".csi") == "old CSI");
	VcfOutput plain(name, false);
	REQUIRE_THROWS_AS(VcfOutput::publish({&plain}, true), runtime_error);
	VcfOutput unindexed(name, true);
	unindexed.close();
	REQUIRE_FALSE(filesystem::exists(name + ".csi"));
	fixture.check_cleanup();
}

TEST_CASE("Real bcftools indexes every staged VCF before publication", "[.bcftools]") {
	OutputFixture fixture;
	const string first = fixture.root + "/one.vcf.gz", second = fixture.root + "/two.vcf.gz";
	const string header = "##fileformat=VCFv4.2\n#CHROM\tPOS\tID\tREF\tALT\tQUAL\tFILTER\tINFO\n";
	ofstream(first) << "old data";
	ofstream(first + ".tbi") << "old TBI";
	ofstream(second + ".csi") << "old CSI";
	VcfOutput a(first, true), b(second, true);
	a.stream() << header;
	b.stream() << header;
	VcfOutput::publish({&a, nullptr, &b}, true);
	REQUIRE_FALSE(filesystem::exists(first + ".tbi"));
	for (auto& name : {first, second}) {
		GzInputStream vcf(name), csi(name + ".csi");
		string contents{istreambuf_iterator<char>(vcf), {}};
		string index{istreambuf_iterator<char>(csi), {}};
		REQUIRE(contents == header);
		REQUIRE(index.substr(0, 4) == "CSI\1");
		REQUIRE_FALSE(vcf.failed());
		REQUIRE_FALSE(csi.failed());
	}
	fixture.check_cleanup();
}
