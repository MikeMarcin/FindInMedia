#ifndef FIM_DIAGNOSTICS_HPP
#define FIM_DIAGNOSTICS_HPP
#include <filesystem>
#include <memory>

namespace fim::diagnostics {
	/// \brief Only fixed event codes and numeric results may cross the logging boundary.
	enum class event { start,
					   stop,
					   discovery,
					   captions,
					   caption_http,
					   chess_index,
					   file_import,
					   media_process };
	/// \brief Own one process logger from before worker startup through worker shutdown.
	class session final
	{
	public:
		explicit session(const std::filesystem::path& aProfile, bool aCli = false) noexcept;
		~session();

	private:
		struct impl;
		std::unique_ptr<impl> Impl;
	};
	/// \brief Emit a bounded diagnostic without paths, tool output or user content.
	void record(event aEvent, int aResult = 0) noexcept;
}
#endif
