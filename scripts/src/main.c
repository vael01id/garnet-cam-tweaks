/*
 * main.c — CLI dispatcher & freestanding entrypoint (AArch64 + x86_64).
 */
#include "patcher.h"

static int main_c(int argc, char **argv) {
    if (argc < 4) {
        xputs(2, "Usage: garnet_patcher <patch-camx|patch-hal|patch-tuned|patch-sensormod|patch-media-profiles|patch-apk|patch-apk-aosp> ...\n");
        return 2;
    }
    if (xstrcmp(argv[1], "patch-camx") == 0 && argc == 4)      return cmd_patch_camx(argv[2], argv[3]);
    if (xstrcmp(argv[1], "patch-hal") == 0 && argc == 5)       return cmd_patch_hal(argv[2], argv[3], argv[4]);
    if (xstrcmp(argv[1], "patch-tuned") == 0 && argc == 5)     return cmd_patch_tuned(argv[2], argv[3], argv[4]);
    if (xstrcmp(argv[1], "patch-sensormod") == 0 && argc == 5) return cmd_patch_sensormod(argv[2], argv[3], argv[4]);
    if (xstrcmp(argv[1], "patch-media-profiles") == 0 && argc == 4) return cmd_patch_media_profiles(argv[2], argv[3]);
    if (xstrcmp(argv[1], "patch-apk") == 0 && argc == 4)       return cmd_patch_apk(argv[2], argv[3], 0);
    if ((xstrcmp(argv[1], "patch-apk-aosp") == 0 ||
         xstrcmp(argv[1], "patch-apk-direct") == 0) && argc == 4) return cmd_patch_apk(argv[2], argv[3], 1);
    xputs(2, "ERR: invalid arguments\n");
    return 2;
}

void _start_c(long *sp) {
    int argc = (int)sp[0];
    char **argv = (char **)(sp + 1);
    sc1(SYS_exit_group, main_c(argc, argv));
}

#if defined(__aarch64__)
__asm__(
    ".global _start\n"
    "_start:\n"
    "  mov x0, sp\n"
    "  and sp, x0, #-16\n"
    "  bl _start_c\n"
);
#elif defined(__x86_64__)
__asm__(
    ".global _start\n"
    "_start:\n"
    "  mov %rsp, %rdi\n"
    "  and $-16, %rsp\n"
    "  call _start_c\n"
);
#endif
