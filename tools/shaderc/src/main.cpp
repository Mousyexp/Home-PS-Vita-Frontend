// Clean-room C++20 Vita3K shader compiler (CCNSDR001).
// Loads Sony's libshacccg.suprx from ur0:data/ (dev machine only; never committed),
// invokes sceShaccCgCompileProgram directly (avoiding vitaShaRK issues in Vita3K),
// writes compiled .gxp binaries + report.txt to ux0:data/cocoon_shaderc/, and exits.

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/shacccg.h>
#include <psp2/sysmodule.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "cg_sources.hpp"

// Sony's libshacccg.suprx allocates from SceLibc's heap and needs ample memory.
extern "C" {
unsigned int _newlib_heap_size_user = 128 * 1024 * 1024;
unsigned int sceLibcHeapSize = 64 * 1024 * 1024;
}

namespace {

constexpr const char* kOutDir = "ux0:data/cocoon_shaderc";
SceShaccCgSourceFile g_main_source{};

SceShaccCgSourceFile* open_file_cb(
    const char* file_name,
    const SceShaccCgSourceLocation* /*included_from*/,
    const SceShaccCgCompileOptions* /*options*/,
    const char** error_string) {
    if (!file_name) return nullptr;
    if (std::strcmp(file_name, g_main_source.fileName) == 0 ||
        std::strcmp(file_name, "<built-in>") == 0) {
        return &g_main_source;
    }
    const char* base = std::strrchr(file_name, '/');
    base = base ? base + 1 : file_name;
    for (size_t i = 0; i < kEmbeddedIncludeCount; ++i) {
        if (std::strcmp(base, kEmbeddedIncludes[i].name) == 0) {
            auto* sf = new SceShaccCgSourceFile{};
            sf->fileName = kEmbeddedIncludes[i].name;
            sf->text = kEmbeddedIncludes[i].source;
            sf->size = static_cast<uint32_t>(kEmbeddedIncludes[i].length);
            return sf;
        }
    }
    if (error_string) *error_string = "embedded include not found";
    return nullptr;
}

void release_file_cb(const SceShaccCgSourceFile* file,
                     const SceShaccCgCompileOptions* /*options*/) {
    if (file && file != &g_main_source) {
        delete file;
    }
}

void write_file(const std::string& path, const void* data, size_t size) {
    SceUID fd = sceIoOpen(path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, data, size);
        sceIoClose(fd);
    }
}

}  // namespace

int main() {
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(kOutDir, 0777);

    std::string report;
    SceUID mod = sceKernelLoadStartModule("ur0:data/libshacccg.suprx", 0, nullptr, 0, nullptr, nullptr);
    if (mod < 0) {
        mod = sceKernelLoadStartModule("vs0:sys/external/libshacccg.suprx", 0, nullptr, 0, nullptr, nullptr);
    }
    if (mod < 0) {
        report = "ERROR: failed to load ur0:data/libshacccg.suprx\nDONE failed=1\n";
        write_file(std::string(kOutDir) + "/report.txt", report.data(), report.size());
        sceKernelExitProcess(1);
        return 1;
    }

    sceShaccCgSetDefaultAllocator(nullptr, nullptr);

    int ok_count = 0;
    int fail_count = 0;

    for (size_t i = 0; i < kEmbeddedShaderCount; ++i) {
        const auto& sh = kEmbeddedShaders[i];
        g_main_source.fileName = sh.name;
        g_main_source.text = sh.source;
        g_main_source.size = static_cast<uint32_t>(sh.length);

        SceShaccCgCallbackList cbs{};
        sceShaccCgInitializeCallbackList(&cbs, SCE_SHACCCG_TRIVIAL);
        cbs.openFile = open_file_cb;
        cbs.releaseFile = release_file_cb;

        SceShaccCgCompileOptions opts{};
        sceShaccCgInitializeCompileOptions(&opts);
        opts.mainSourceFile = sh.name;
        opts.targetProfile = sh.is_fragment
            ? SCE_SHACCCG_PROFILE_FP
            : SCE_SHACCCG_PROFILE_VP;
        opts.entryFunctionName = "main";
        opts.optimizationLevel = 3;
        opts.useFastmath = 1;

        const SceShaccCgCompileOutput* out = sceShaccCgCompileProgram(&opts, &cbs, 0);
        if (out && out->programData && out->programSize > 0) {
            write_file(std::string(kOutDir) + "/" + sh.out_gxp, out->programData, out->programSize);
            report += "OK ";
            report += sh.out_gxp;
            report += " (" + std::to_string(out->programSize) + " bytes)\n";
            ++ok_count;
        } else {
            report += "FAIL ";
            report += sh.name;
            report += "\n";
            ++fail_count;
        }
        if (out) {
            for (int d = 0; d < out->diagnosticCount; ++d) {
                const auto& diag = out->diagnostics[d];
                report += "  diag code " + std::to_string(diag.code) + ": ";
                if (diag.message) report += diag.message;
                report += "\n";
            }
            sceShaccCgDestroyCompileOutput(out);
        }
    }

    report += "DONE ok=" + std::to_string(ok_count) + " failed=" + std::to_string(fail_count) + "\n";
    write_file(std::string(kOutDir) + "/report.txt", report.data(), report.size());
    sceKernelExitProcess(fail_count == 0 ? 0 : 1);
    return fail_count == 0 ? 0 : 1;
}
