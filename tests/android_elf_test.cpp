#include "../src/android_elf.h"

static int fail(const char* text) {
    write(2, text, strlen(text));
    write(2, "\n", 1);
    return 1;
}

int main(int argc, char** argv) {
    if (argc != 2) return fail("usage: android_elf_test <fixture directory>");
    const char* kinds[] = {"sysv", "gnu", "both"};
    for (const char* kind : kinds) {
        char name[80], path[320];
        snprintf(name, sizeof(name), "libphime-test-%s.so", kind);
        snprintf(path, sizeof(path), "%s/%s", argv[1], name);
        void* h = dlopen(path, PM_RTLD_NOW);
        if (!h) return fail("fixture dlopen failed");
        androidElf::Exports e = androidElf::loaded(name);
        if (!e.symbols) return fail("loaded module not found");
        void* fn = e.find("phime_test_value");
        if (!fn || fn != dlsym(h, "phime_test_value")) return fail("function address mismatch");
        if (((int(*)())fn)() != 42) return fail("function call failed");
        void* data = e.find("phime_test_data");
        if (!data || data != dlsym(h, "phime_test_data") || *(int*)data != 123)
            return fail("data symbol mismatch");
        if (e.find("phime_test_missing")) return fail("missing symbol resolved");
        if (e.find("getpid")) return fail("undefined import resolved as local export");
        write(1, kind, strlen(kind));
        write(1, ": PASS\n", 7);
    }
    if (androidElf::loaded("libphime-not-loaded.so").symbols) return fail("missing module resolved");
    if (androidElf::Exports{}.find("anything")) return fail("empty exports resolved");
    return 0;
}
