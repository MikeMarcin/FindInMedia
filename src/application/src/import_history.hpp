#ifndef FIM_IMPORT_HISTORY_HPP
#define FIM_IMPORT_HISTORY_HPP
#include "fim/import_queue.hpp"
namespace fim {
	/// \brief Restore desktop jobs or recover earlier caption batches on the history worker.
	std::vector<import_job> read_imports(const std::filesystem::path& aDirectory);
	/// \brief Atomically save restart information without duplicating media or transcripts.
	void write_imports(const std::filesystem::path& aDirectory, const std::vector<import_job>& aJobs);
}
#endif
