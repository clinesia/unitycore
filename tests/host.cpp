#include <windows.h>
#include <cwchar>
#include <thread>

int wmain(int argc, wchar_t** argv) {
    if (argc > 2) return 1;
    const bool production = argc == 2 && std::wcscmp(argv[1], L"--check-production") == 0;
    const bool standalone = argc == 2 && std::wcscmp(argv[1], L"--check-standalone") == 0;
    if (argc == 2 && !production && !standalone) return 1;
    const auto module = LoadLibraryExW(production ? L"UnityCore.asi" : L"UnityCoreDev.asi", nullptr,
        LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) return 2;
    const auto start = reinterpret_cast<void (__cdecl*)()>(GetProcAddress(module, "InitializeASI"));
    const auto status = reinterpret_cast<int (__cdecl*)()>(GetProcAddress(module, "UnityCoreStatus"));
    const auto stop = reinterpret_cast<BOOL (__cdecl*)()>(GetProcAddress(module, "UnityCoreShutdown"));
    if (!start || !status || !stop) return 3;
    const int expected = production ? 2 : 3;
    for (int attempt = 0; attempt < (standalone ? 1 : 2); ++attempt) {
        if (!standalone && (!production || attempt != 0)) {
            std::thread first(start);
            std::thread second(start);
            first.join();
            second.join();
        }
        for (int wait = 0; (status() == 0 || status() == 1) && wait < 100; ++wait) Sleep(20);
        if (status() != expected) { stop(); return 4; }
        if (!stop() || status() != 5) return 5;
    }
    if (!FreeLibrary(module)) return 6;
    if (GetModuleHandleW(production ? L"UnityCore.asi" : L"UnityCoreDev.asi")) return 7;
    return 0;
}
