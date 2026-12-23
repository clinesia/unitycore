#include "native_fixture.h"
#include <cstdio>
int wmain(int argc,wchar_t** argv){
    try {if(argc!=2 || !fixture::create(argv[1])) return 1; std::puts("signed isolated fixture created");return 0;}
    catch(...) {return 1;}
}
