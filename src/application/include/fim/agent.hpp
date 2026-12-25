#ifndef FIM_SRC_APPLICATION_INCLUDE_FIM_AGENT_HPP
#define FIM_SRC_APPLICATION_INCLUDE_FIM_AGENT_HPP

#include "fim/core.hpp"
#include <stop_token>

namespace fim {
	/// \brief The product name of an agent identifier from settings.
	std::string_view agent_name(std::string_view aAgent);

	/// \brief What is known about an installed command-line agent.
	struct agent_status
	{
		enum class state { unknown,
						   missing,
						   signed_out,
						   ready };
		state       State{ state::unknown };
		std::string Path;
		std::string Version;
	};
	/// \brief Looks for an agent and asks it for its version and whether it is signed in. Sends nothing else.
	agent_status check_agent(std::string_view aAgent, std::stop_token aStop = { });

	/// \brief An agent problem that asking again would only repeat, such as a missing sign-in.
	class agent_unavailable : public error
	{
	public:
		using error::error;
	};
	/// \brief Asks an agent one question and returns its reply.
	///
	/// It runs under the owner's own sign-in, in an empty folder, with every tool switched off and no saved session.
	/// Throws agent_unavailable when it cannot answer at all, and fim::error when this reply failed.
	std::string ask_agent(std::string_view aAgent, std::string_view aModel, std::string_view aPrompt, std::stop_token aStop);
} // namespace fim

#endif // FIM_SRC_APPLICATION_INCLUDE_FIM_AGENT_HPP
