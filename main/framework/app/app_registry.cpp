#include "framework/app/app_registry.hpp"

namespace aiwatch {
bool AppRegistry::validate() const
{
    if (!entries_ || count_ == 0) return false;
    for (std::size_t i = 0; i < count_; ++i) {
        const auto& entry = entries_[i];
        if (entry.id == AppId::None || !entry.name || !entry.name[0]) return false;
        for (std::size_t j = 0; j < i; ++j) {
            if (entries_[j].id == entry.id || &entries_[j].instance == &entry.instance)
                return false;
        }
    }
    return true;
}

const AppDescriptor* AppRegistry::find(AppId id) const
{
    if (!entries_) return nullptr;
    for (const auto& entry : *this) {
        if (entry.id == id) return &entry;
    }
    return nullptr;
}
} // namespace aiwatch
