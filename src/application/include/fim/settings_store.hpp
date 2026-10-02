#pragma once

#include "fim/core.hpp"
#include <stop_token>

namespace fim {
struct StoredSettings {
    Settings values;
    bool writable{true};
    std::string error;
};

// Effects: call on an owning worker, never from presentation code.
StoredSettings read_settings(std::string_view filename);
void write_settings(std::string_view filename, const Settings &settings, std::stop_token stop = {});
} // namespace fim
