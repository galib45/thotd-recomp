#include <windows.h>
#include <stdio.h>
int main(void) {
    MEMORY_BASIC_INFORMATION mbi;
    unsigned long a = 0x300000;
    while (a < 0x500000 && VirtualQuery((void*)(uintptr_t)a, &mbi, sizeof mbi)) {
        printf("%08lX size %08lX state %lX type %lX\n", (unsigned long)(uintptr_t)mbi.BaseAddress,
               (unsigned long)mbi.RegionSize, (unsigned long)mbi.State, (unsigned long)mbi.Type);
        a = (unsigned long)(uintptr_t)mbi.BaseAddress + (unsigned long)mbi.RegionSize;
        if (!mbi.RegionSize) break;
    }
    return 0;
}
