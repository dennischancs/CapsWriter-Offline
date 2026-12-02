#pragma once

#include <filesystem>
#include <string>

// Extracts an embedded runtime to the current user's local cache on first use.
// Returns the absolute path of the runtime executable or fills in an error.
std::filesystem::path EnsureBundledRuntime(std::wstring& error);
