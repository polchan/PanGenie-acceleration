#ifndef ATOMICFILE_HPP
#define ATOMICFILE_HPP

#include <atomic>
#include <string>

#include <unistd.h>

/**
 * Create a unique temporary path in the same directory as the target file.
 * Callers write to the temporary path and atomically rename it over the target
 * only after the complete output has been finalized successfully.
 **/
inline std::string make_atomic_temp_filename(const std::string& filename) {
	static std::atomic<unsigned long> counter{0};
	unsigned long id = counter.fetch_add(1);
	return filename + ".tmp." + std::to_string(static_cast<long>(getpid())) + "." + std::to_string(id);
}

#endif // ATOMICFILE_HPP
