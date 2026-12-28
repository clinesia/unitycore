#include "model_status.h"
#include <windows.h>
#include <fstream>

namespace unity::models {
std::string status_json(const ModelStatus& s) {
    // Fixed vocabulary; anything that would need JSON escaping becomes '_'.
    const auto text = [](std::string_view v) {
        std::string out(v);
        for (auto& c : out) if (c < 0x20 || c > 0x7E || c == '"' || c == '\\') c = '_';
        return out;
    };
    return "{\"schema\":1,\"state\":\"" + text(s.state) + "\",\"reason\":\"" + text(s.reason) + "\",\"revision\":" + std::to_string(s.revision) +
        ",\"vehicles\":" + std::to_string(s.vehicles) + ",\"weapons\":" + std::to_string(s.weapons) + ",\"pid\":" + std::to_string(s.pid) + "}";
}
bool write_status(const std::filesystem::path& file, const ModelStatus& status) noexcept {
    try {
        if (file.empty()) return false;
        std::error_code error;
        std::filesystem::create_directories(file.parent_path(), error);
        auto temporary = file;
        temporary += L".tmp";
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            out << status_json(status);
            if (!out.flush()) return false;
        }
        return MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    } catch (...) { return false; }
}
}
