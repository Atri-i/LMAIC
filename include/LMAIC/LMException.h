// LMAIC framework
#pragma once

#include <exception>
#include <stdexcept>
#include <string>

class LMException : public std::runtime_error {
public:
    explicit LMException(const std::string& message, std::exception_ptr cause = std::current_exception())
        : std::runtime_error(message), mCause(std::move(cause)) {}

    [[nodiscard]] const std::exception_ptr& cause() const noexcept { return mCause; }

private:
    std::exception_ptr mCause;
};
