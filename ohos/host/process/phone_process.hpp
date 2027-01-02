#pragma once

#include <span>
#include <string_view>

namespace phone_process {

void enable();
bool enabled();

// Returns the worker's pid or a negative errno. The caller retains its descriptors.
int start(const char* entry, std::string_view parameters, std::span<const int> fds = {});
bool running(int pid);
bool stop(int pid);

}
