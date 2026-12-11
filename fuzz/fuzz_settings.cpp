#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "FuzzCheck.hpp"
#include "config/IniDocument.hpp"
#include "config/Settings.hpp"

using namespace spindle::config;

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    std::vector<IniIssue> issues;
    const IniDocument doc = IniDocument::parse(text, &issues);
    const LoadedSettings loaded = loadSettings(doc);

    // Saving and reading back keeps the document and what it means.
    const std::string written = doc.serialize();
    const IniDocument reread = IniDocument::parse(written);
    SPINDLE_FUZZ_CHECK(reread.serialize() == written);
    SPINDLE_FUZZ_CHECK(loadSettings(reread).settings == loaded.settings);

    // The settings menu stores what was loaded; the next boot has to load exactly that, with no complaints.
    IniDocument stored = doc;
    storeSettings(loaded.settings, stored);
    const LoadedSettings back = loadSettings(IniDocument::parse(stored.serialize()));
    SPINDLE_FUZZ_CHECK(back.settings == loaded.settings);
    SPINDLE_FUZZ_CHECK(back.invalidCount() == 0);

    const LoadedSettings mobile = loadSettings(doc, Settings::mobileDefaults());
    IniDocument storedMobile = doc;
    storeSettings(mobile.settings, storedMobile);
    SPINDLE_FUZZ_CHECK(loadSettings(IniDocument::parse(storedMobile.serialize()), Settings::mobileDefaults()).settings == mobile.settings);
    return 0;
}
