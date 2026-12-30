module;

#include <cstdlib>
#include <exception>
#include <source_location>
#include <string>
#include <string_view>

module ngine.core;

namespace ngine {

void verify(bool condition, std::string_view message, std::source_location location) {
    if (condition) {
        return;
    }
    log::fatal("Check failed: {} ({}:{})", message, location.file_name(), location.line());
    log::flush();
    std::abort();
}

namespace {

std::string describe_current_exception() {
    const std::exception_ptr current = std::current_exception();
    if (current == nullptr) {
        return "std::terminate() without an exception";
    }
    try {
        std::rethrow_exception(current);
    } catch (const std::exception& error) {
        return error.what();
    } catch (...) {
        return "not a std::exception";
    }
}

} // namespace

void log_unhandled_exceptions() noexcept {
    std::set_terminate([] {
        log::fatal("Unhandled exception: {}", describe_current_exception());
        log::flush();
        std::abort();
    });
}

} // namespace ngine
