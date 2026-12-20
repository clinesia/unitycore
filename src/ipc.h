#pragma once
#include <windows.h>
namespace unity {
#ifdef UNITYCORE_TEST_HOST
void run_fixture_pipe(HANDLE stop);
#else
void run_production_pipe(HANDLE stop);
#endif
}
