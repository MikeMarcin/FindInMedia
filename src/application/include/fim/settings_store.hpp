#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_SETTINGS_STORE_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_SETTINGS_STORE_HPP

#include "fim/core.hpp"
#include <stop_token>

namespace fim {
	/// \brief Settings read from disk and whether the file can be written.
	struct stored_settings
	{
		settings    Values;
		bool        Writable{ true };
		std::string Error;
	};

	/// \brief Reads settings; returns defaults and an error message when the file is invalid.
	///
	/// Effects: call on an owning worker, never from presentation code.
	stored_settings read_settings(std::string_view aFilename);
	/// \brief Atomically writes settings; throws fim::error on failure.
	void write_settings(std::string_view aFilename, const settings& aSettings, std::stop_token aStop = { });
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_SETTINGS_STORE_HPP
