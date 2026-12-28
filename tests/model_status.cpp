#include "model_status.h"
#include "model_check.h"
#include <windows.h>
#include <fstream>
#include <iterator>
using namespace unity::models;
namespace fs = std::filesystem;
static std::string text(const fs::path& p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
int main() {
    CHECK(status_json({"ready", "", 7, 1, 2, 99}) == R"({"schema":1,"state":"ready","reason":"","revision":7,"vehicles":1,"weapons":2,"pid":99})");
    CHECK(status_json({"faulted", "a\"b\\c\n", 7, 0, 0, 99}) == R"({"schema":1,"state":"faulted","reason":"a_b_c_","revision":7,"vehicles":0,"weapons":0,"pid":99})");
    const auto root = fs::temp_directory_path() / ("uc-status-" + std::to_string(GetCurrentProcessId()));
    const auto file = root / "models" / "status.json";
    CHECK(write_status(file, {"host_unsupported", "", 0, 0, 0, 1}) && write_status(file, {"catalog_missing", "", 0, 0, 0, 1}));
    CHECK(text(file) == status_json({"catalog_missing", "", 0, 0, 0, 1}));
    CHECK(std::distance(fs::directory_iterator(root / "models"), {}) == 1); // no temporary file left
    CHECK(!write_status(file / "below_a_file" / "status.json", {"ready", "", 1, 1, 1, 1}));
    CHECK(!write_status({}, {"ready", "", 1, 1, 1, 1}));
    fs::remove_all(root);
    return finish("model status");
}
