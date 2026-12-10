#include <windows.h>
#include <stdio.h>
int main(void) {
    static const char* names[] = {"ntdll.dll","kernel32.dll","kernelbase.dll","ucrtbase.dll","msvcrt.dll","user32.dll","gdi32.dll","ole32.dll","advapi32.dll","winmm.dll","shell32.dll","win32u.dll","wow64.dll","wow64cpu.dll"};
    for (unsigned i = 0; i < sizeof names / sizeof *names; i++) {
        HMODULE h = GetModuleHandleA(names[i]);
        if (h) printf("%-16s %08lX\n", names[i], (unsigned long)(uintptr_t)h);
        else printf("%-16s (not loaded)\n", names[i]);
    }
    printf("self             %08lX\n", (unsigned long)(uintptr_t)GetModuleHandleA(NULL));
    return 0;
}
