// Debug-only abort/segv backtrace hook.
//
// When NDEBUG is not defined (i.e. CMAKE_BUILD_TYPE=Debug), this TU installs a
// static SIGABRT/SIGSEGV handler at startup that prints a backtrace_symbols_fd
// stack trace to stderr before exiting. This is how we capture the origin of
// glibc `_GLIBCXX_ASSERTIONS` trips (which call abort() without a stack) and
// any SIGSEGV from UB that doesn't involve a heap overflow ASan would catch.
//
// Requires linker flag `-rdynamic` (set in CMake) so that function names are
// visible in the dynamic symbol table; otherwise backtrace_symbols_fd only
// prints addresses.
//
// Release builds compile this TU to nothing.

#ifndef NDEBUG

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <execinfo.h>
#include <unistd.h>

namespace {

void print_backtrace(const char *label) {
    dprintf(STDERR_FILENO, "\n=== %s; backtrace ===\n", label);
    void *frames[128];
    int n = backtrace(frames, 128);
    backtrace_symbols_fd(frames, n, STDERR_FILENO);
}

void handle_fatal_signal(int sig) {
    const char *sig_name = "SIGNAL";
    if (sig == SIGABRT) sig_name = "SIGABRT";
    else if (sig == SIGSEGV) sig_name = "SIGSEGV";
    print_backtrace(sig_name);
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

[[noreturn]] void terminate_handler() {
    print_backtrace("std::terminate");
    std::_Exit(134);
}

struct InstallAbortHandler {
    InstallAbortHandler() {
        std::signal(SIGABRT, handle_fatal_signal);
        std::signal(SIGSEGV, handle_fatal_signal);
        std::set_terminate(terminate_handler);
        dprintf(STDERR_FILENO, "[debug_abort_hook] installed\n");
    }
};

[[maybe_unused]] const InstallAbortHandler g_install;

} // namespace

#endif // NDEBUG
