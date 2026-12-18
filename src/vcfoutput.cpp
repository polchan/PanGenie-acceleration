#include "vcfoutput.hpp"

#include <cstdlib>
#include <set>
#include <spawn.h>
#include <sys/wait.h>
#include <system_error>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;

namespace {
void build_csi(const fs::path& input, const fs::path& index) {
	// Pass paths as individual arguments, including spaces and shell metacharacters.
	std::string args[] = {"bcftools", "index", "-c", "-o", index.string(), "--", input.string()};
	std::vector<char*> argv;
	for (auto& arg : args) argv.push_back(arg.data());
	argv.push_back(nullptr);
	pid_t child;
	int error = posix_spawnp(&child, argv.front(), nullptr, nullptr, argv.data(), environ);
	if (error) throw std::system_error(error, std::generic_category(), "-I requires bcftools on PATH");
	int status;
	while (waitpid(child, &status, 0) == -1) {
		if (errno != EINTR) throw std::system_error(errno, std::generic_category(), "waitpid bcftools");
	}
	// Older glibc can report a failed exec in the child rather than via spawnp.
	if (WIFEXITED(status) && WEXITSTATUS(status) == 127)
		throw std::system_error(std::make_error_code(std::errc::io_error),
			"bcftools exited with status 127. Check PATH and runtime dependencies");
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0 ||
	    !fs::is_regular_file(fs::symlink_status(index)) || !fs::file_size(index))
		throw std::runtime_error("bcftools failed to create a CSI for " + input.string());
}

bool remove_file(const fs::path& path) noexcept {
	if (::unlink(path.c_str()) == 0 || errno == ENOENT) return true;
	std::fprintf(stderr, "Warning: cannot remove %s\n", path.c_str());
	return false;
}

struct Backup {
	fs::path target, backup;
	bool saved = false;

	void save(bool keep_visible) {
		auto type = fs::symlink_status(target);
		if (!fs::exists(type)) return;
		if (!fs::is_regular_file(type) && !fs::is_symlink(type))
			throw std::runtime_error("Unexpected output type: " + target.string());
		if (keep_visible) fs::create_hard_link(target, backup);
		else fs::rename(target, backup);
		saved = true;
	}

	void discard() const noexcept {
		if (saved) remove_file(backup);
	}

	bool restore() const noexcept {
		if (!saved || ::rename(backup.c_str(), target.c_str()) == 0) return true;
		std::fprintf(stderr, "Failed to restore %s from %s\n", target.c_str(), backup.c_str());
		return false;
	}
};

struct Publication {
	VcfOutput* output;
	Backup data, tbi, csi;
	bool published = false, indexed = false;

	Publication(VcfOutput* out, const fs::path& dir)
		: output(out), data{out->filename(), dir / fs::path(out->filename()).filename()},
		  tbi{out->filename() + ".tbi", data.backup.string() + ".tbi"},
		  csi{out->filename() + ".csi", data.backup.string() + ".csi"} {}

	void rollback() const noexcept {
		if (indexed && !remove_file(csi.target)) return;
		if (published) {
			// Never pair old indexes with new bytes if recovery itself fails.
			if (!(data.saved ? data.restore() : remove_file(data.target))) return;
		} else data.discard();
		csi.restore();
		tbi.restore();
	}
};
} // namespace

VcfOutput::VcfOutput(std::string filename, bool compressed)
	: filename_(std::move(filename)),
	  directory_((fs::path(filename_).parent_path() / ".pangenie-XXXXXX").string()) {
	if (!::mkdtemp(directory_.data()))
		throw std::system_error(errno, std::generic_category(), "Cannot stage " + filename_);
	try {
		const auto dir = fs::path(directory_);
		previous_ = dir / "previous";
		fs::create_directory(previous_);
		staged_ = dir / (compressed ? "new.vcf.gz" : "new.vcf");
		csi_ = staged_.string() + ".csi";
		if (compressed) bgzf_ = std::make_unique<BgzfOutputStream>(staged_.string());
		else plain_ = std::make_unique<PlainTextOutputStream>(staged_.string());
	} catch (...) {
		::rmdir(previous_.c_str());
		::rmdir(directory_.c_str());
		throw;
	}
}

VcfOutput::~VcfOutput() { abort(); }

void VcfOutput::abort() {
	if (finished_) return;
	finished_ = true;
	if (bgzf_) bgzf_->abort();
	if (plain_) plain_->abort();
	remove_file(staged_);
	remove_file(csi_);
	// Keep any backups that could not be restored for manual recovery.
	::rmdir(previous_.c_str());
	if (::rmdir(directory_.c_str()) != 0)
		std::fprintf(stderr, "Warning: check remaining files in %s for %s\n", directory_.c_str(), filename_.c_str());
}

void VcfOutput::publish(std::initializer_list<VcfOutput*> outputs, bool index) {
	std::vector<Publication> group;
	std::set<fs::path> targets;
	try {
		for (auto* out : outputs) {
			if (!out) continue;
			if (out->finished_ || (index && !out->bgzf_))
				throw std::runtime_error("Invalid VCF publication request for " + out->filename_);
			auto& file = group.emplace_back(out, out->previous_);
			for (auto* part : {&file.data, &file.tbi, &file.csi}) {
				if (!targets.insert(fs::absolute(part->target).lexically_normal()).second)
					throw std::runtime_error("Duplicate VCF output path: " + part->target.string());
			}
			if (out->bgzf_) out->bgzf_->close();
			else out->plain_->close();
			if (index) build_csi(out->staged_, out->csi_);
		}
		// Keep each old VCF readable until its individual atomic replacement.
		// A single unindexed VCF has no fallible operation after that rename.
		for (auto& file : group) {
			if (group.size() > 1 || index) file.data.save(true);
			file.tbi.save(false);
			file.csi.save(false);
		}
		for (auto& file : group) {
			fs::rename(file.output->staged_, file.data.target);
			file.published = true;
			if (index) {
				fs::rename(file.output->csi_, file.csi.target);
				file.indexed = true;
			}
		}
	} catch (...) {
		for (auto it = group.rbegin(); it != group.rend(); ++it) it->rollback();
		for (auto* out : outputs) if (out) out->abort();
		throw;
	}
	for (auto& file : group) {
		file.data.discard();
		file.tbi.discard();
		file.csi.discard();
		file.output->abort(); // Only the empty staging directory remains.
	}
}
