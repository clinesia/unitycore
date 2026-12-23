#include "asset_package.h"
#include <iostream>

using namespace uc::release;

namespace {
int emit(std::string_view diagnostic, int exitCode) {
    std::cout << diagnostic << '\n' << std::flush;
    return std::cout ? exitCode : 5;
}
}

int wmain(int argc, wchar_t** argv) {
    PackageOperation op = PackageOperation::Inspect;
    int first = 1;
    if (argc > 1) {
        const std::wstring_view command(argv[1]);
        if (command == L"inspect") op = PackageOperation::Inspect;
        else if (command == L"list") op = PackageOperation::List;
        else if (command == L"compare") op = PackageOperation::Compare;
        else if (command == L"record") op = PackageOperation::Record;
        else if (command == L"initialize") op = PackageOperation::Initialize;
        else if (command == L"recover") op = PackageOperation::Recover;
        else first = argc == 4 ? 1 : -1;
        if (command == L"inspect" || command == L"list" || command == L"compare" || command == L"record" ||
            command == L"initialize" || command == L"recover") first = 2;
    }
    const int count = op == PackageOperation::Compare ? 2 : 1;
    if (first < 0 || argc != first + 2 + count) {
        std::cerr << "Usage: UnityCoreAssetPackage [inspect|list|compare|record|initialize|recover] POLICY_ROOT STATE_ROOT PACKAGE [PACKAGE]\n";
        return emit("{\"schema_version\":1,\"status\":\"UsageError\",\"exit_code\":2}", 2);
    }
    try {
        std::array<std::filesystem::path, 2> packages;
        for (int i = 0; i < count; ++i) packages[i] = argv[first + 2 + i];
        const auto result = administerPackage(op, argv[first], argv[first + 1], std::span(packages).first(count));
        return emit(result.diagnostic.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace), result.exitCode);
    } catch (...) {
        return emit("{\"schema_version\":1,\"status\":\"StateIoError\",\"exit_code\":5}", 5);
    }
}
