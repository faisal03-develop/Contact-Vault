#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace cvault::util {

// Settings from config.ini (key = value lines, '#' comments).
struct Config {
    std::string defaultCountryCode = "+92"; // replaces a leading 0 in phone numbers
};

// "+" followed by 1-4 digits, not starting with 0 (e.g. +92, +1, +44).
bool isValidCountryCode(std::string_view code);

// Reads the file, writing one with defaults if it does not exist. Unknown
// keys and invalid values are ignored (the default is kept).
Config loadConfig(const std::filesystem::path& file);

// Saves atomically.
void saveConfig(const std::filesystem::path& file, const Config& config);

} // namespace cvault::util
