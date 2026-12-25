#pragma once
#include <cstddef>
#include "framework/app/app.hpp"

namespace aiwatch {
struct AppDescriptor {
    AppId id;
    const char* name;
    App& instance;
};

// Non-owning immutable catalog. Entries and instances must outlive its consumers.
class AppRegistry final {
public:
    AppRegistry(const AppDescriptor* entries, std::size_t count)
        : entries_(entries), count_(count) {}
    bool validate() const;
    const AppDescriptor* find(AppId id) const;
    const AppDescriptor* begin() const { return entries_; }
    const AppDescriptor* end() const { return count_ ? entries_ + count_ : entries_; }
    std::size_t size() const { return count_; }
private:
    const AppDescriptor* entries_;
    std::size_t count_;
};
} // namespace aiwatch
