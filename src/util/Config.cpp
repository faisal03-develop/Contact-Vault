#include "util/Config.h"

#include "os/AtomicFile.h"
#include "util/Validation.h"

#include <fstream>

namespace cvault::util {

bool isValidCountryCode(std::string_view code) {
    if (code.size() < 2 || code.size() > 5 || code[0] != '+' || code[1] == '0') {
        return false;
    }
    for (std::size_t i = 1; i < code.size(); ++i) {
        if (code[i] < '0' || code[i] > '9') return false;
    }
    return true;
}

Config loadConfig(const std::filesystem::path& file) {
    Config config;
    std::ifstream in(file);
    if (!in) {
        std::error_code ec;
        if (!std::filesystem::exists(file, ec)) {
            saveConfig(file, config);
        }
        return config;
    }
    std::string line;
    while (std::getline(in, line)) {
        const std::string text = trim(line);
        if (text.empty() || text[0] == '#') continue;
        const auto eq = text.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = trim(text.substr(0, eq));
        const std::string value = trim(text.substr(eq + 1));
        if (key == "default_country_code" && isValidCountryCode(value)) {
            config.defaultCountryCode = value;
        }
    }
    return config;
}

void saveConfig(const std::filesystem::path& file, const Config& config) {
    os::AtomicFile out(file);
    out.write("# ContactVault settings\n"
              "\n"
              "# Country code that replaces the leading 0 of local phone numbers,\n"
              "# so 0300 1234567 and +92 300 1234567 are recognised as the same number.\n"
              "default_country_code = " +
              config.defaultCountryCode + "\n");
    out.commit();
}

} // namespace cvault::util
