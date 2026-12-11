#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_LOCAL_ASR_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_LOCAL_ASR_HPP

#include "fim/core.hpp"
#include <stop_token>

namespace fim {
	/// \brief Captions produced by the configured local Whisper model.
	struct local_transcription
	{
		track              Track;
		caption_provenance Provenance;
	};

	/// \brief True when an operator explicitly supplied a local model.
	bool local_asr_configured();

	/// \brief Convert a local media file to searchable timed captions.
	local_transcription transcribe_local(std::string_view aMedia, std::string_view aLanguage, std::stop_token aStop);

	/// \brief Download permitted audio and transcribe it when local ASR is enabled.
	local_transcription transcribe_youtube(std::string_view aUrl, std::string_view aLanguage, std::stop_token aStop,
										   std::string_view aDownloader = { });
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_LOCAL_ASR_HPP
