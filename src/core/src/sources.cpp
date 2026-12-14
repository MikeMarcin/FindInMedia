#include "fim/sources.hpp"
#include <algorithm>

namespace fim {
	namespace {
		bool identifier(std::string_view aValue)
		{
			return !aValue.empty() && aValue.size() <= 128 && std::all_of(aValue.begin(), aValue.end(), [](unsigned char aC) {
				return ((aC >= 'a' && aC <= 'z') || (aC >= 'A' && aC <= 'Z') || (aC >= '0' && aC <= '9')) || aC == '-' || aC == '_';
			});
		}
		std::string parameter(std::string_view aQuery, std::string_view aKey)
		{
			while (!aQuery.empty()) {
				const auto end  = aQuery.find('&');
				const auto part = aQuery.substr(0, end);
				if (part.starts_with(std::string(aKey) + "=")) {
					return std::string(part.substr(aKey.size() + 1));
				}
				if (end == std::string_view::npos) {
					break;
				}
				aQuery.remove_prefix(end + 1);
			}
			return { };
		}
	} // namespace
	void caption_retry::throttle(std::int64_t aNow)
	{
		const auto minutes = 15 << std::clamp(Attempts, 0, 5);
		At                 = aNow + minutes * 60'000;
		if (!exhausted()) {
			++Attempts;
		}
	}
	std::string source_kind_name(source_kind aKind)
	{
		switch (aKind) {
		case source_kind::video:
			return "video";
		case source_kind::playlist:
			return "playlist";
		case source_kind::channel:
			return "channel";
		case source_kind::channel_playlists:
			return "channel_playlists";
		}
		throw error("Unsupported source kind");
	}
	you_tube_source plan_youtube_source(std::string_view aInput, bool aPlaylistScope)
	{
		if (aInput.size() > 4096 || !aInput.starts_with("https://")) {
			throw error("Use an HTTPS YouTube video, playlist or channel URL");
		}
		aInput.remove_prefix(8);
		const auto slash = aInput.find('/');
		auto       host  = std::string(aInput.substr(0, slash));
		std::transform(host.begin(), host.end(), host.begin(),
					   [](unsigned char aC) { return aC >= 'A' && aC <= 'Z' ? aC + ('a' - 'A') : aC; });
		if (host != "youtube.com" && host != "www.youtube.com" && host != "m.youtube.com" && host != "youtu.be") {
			throw error("Use a YouTube URL without credentials or a custom port");
		}
		auto rest  = slash == std::string_view::npos ? std::string_view{ } : aInput.substr(slash);
		rest       = rest.substr(0, rest.find('#'));
		auto path  = rest.substr(0, rest.find('?'));
		auto query = rest.find('?') == std::string_view::npos ? std::string_view{ }
															  : rest.substr(rest.find('?') + 1);
		while (path.size() > 1 && path.ends_with('/')) {
			path.remove_suffix(1);
		}
		std::string video;
		if (host == "youtu.be" && path.size() > 1) {
			video = path.substr(1);
		} else if (path == "/watch") {
			video = parameter(query, "v");
		} else if (path.starts_with("/shorts/")) {
			video = path.substr(8);
		} else if (path.starts_with("/live/")) {
			video = path.substr(6);
		}
		if (!video.empty() && !aPlaylistScope) {
			if (video.size() != 11 || !identifier(video)) {
				throw error("Invalid YouTube video ID");
			}
			return { source_kind::video, video, "https://www.youtube.com/watch?v=" + video };
		}
		auto list = parameter(query, "list");
		if (host != "youtu.be" && (path == "/playlist" || path == "/watch") && identifier(list)) {
			return { source_kind::playlist, list, "https://www.youtube.com/playlist?list=" + list };
		}
		if (host != "youtu.be") {
			const auto  next = path.find('/', 1);
			auto        stem = path.substr(1, next == std::string_view::npos ? path.size() : next - 1);
			std::string channel;
			std::string suffix;
			if (stem.starts_with('@') && identifier(stem.substr(1))) {
				channel = stem;
				suffix  = next == std::string_view::npos ? "" : std::string(path.substr(next));
			} else if (stem == "channel" && next != std::string_view::npos) {
				auto       remaining = path.substr(next + 1);
				const auto end       = remaining.find('/');
				if (identifier(remaining.substr(0, end))) {
					channel = "channel/" + std::string(remaining.substr(0, end));
					suffix  = end == std::string_view::npos ? "" : std::string(remaining.substr(end));
				}
			}
			if (!channel.empty() && (suffix.empty() || suffix == "/videos" || suffix == "/shorts" || suffix == "/streams" || suffix == "/playlists")) {
				return { suffix == "/playlists" ? source_kind::channel_playlists : source_kind::channel,
						 channel,
						 "https://www.youtube.com/" + channel + (suffix.empty() ? "/videos" : suffix) };
			}
		}
		throw error("Use a YouTube video, playlist, @channel or /channel/ID URL");
	}
	milliseconds validate_pilot_selection(const std::vector<video_segment>& aSegments)
	{
		if (aSegments.size() < 2 || aSegments.size() > 3) {
			throw error("invalid_selection: Pilot requires 2–3 explicit selections");
		}
		milliseconds             analyzed{ };
		std::vector<std::string> seen;
		for (const auto& segment : aSegments) {
			if (segment.SourceIdentity.empty() || segment.SourceIdentity.size() > 4096 || std::find(seen.begin(), seen.end(), segment.SourceIdentity) != seen.end()) {
				throw error("invalid_selection: Choose distinct source identities");
			}
			if (segment.StartMs < 0 || segment.EndMs <= segment.StartMs || segment.EndMs - segment.StartMs > 20 * 60 * 1000) {
				throw error("budget_exceeded: Selection must be positive and at most 20 minutes");
			}
			analyzed += segment.EndMs - segment.StartMs;
			seen.push_back(segment.SourceIdentity);
		}
		if (analyzed > 30 * 60 * 1000) {
			throw error("budget_exceeded: Pilot exceeds 30 analyzed minutes");
		}
		return analyzed;
	}
} // namespace fim
