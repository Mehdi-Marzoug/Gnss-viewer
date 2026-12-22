#pragma once

#include <cstddef>
#include <list>
#include <optional>
#include <unordered_map>
#include <utility>

namespace gnss::core {

/// Fixed-capacity O(1) LRU cache to bound RAM usage on arbitrarily large files.
template <typename Key, typename Value>
class LruCache {
public:
    explicit LruCache(size_t capacity = 256) : capacity_(capacity) {}

    [[nodiscard]] size_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] size_t size() const noexcept { return map_.size(); }

    void clear() {
        list_.clear();
        map_.clear();
    }

    /// Returns a pointer to the cached value if present (and promotes it to MRU).
    Value* get(const Key& key) {
        auto it = map_.find(key);
        if (it == map_.end()) {
            return nullptr;
        }
        list_.splice(list_.begin(), list_, it->second);
        return &it->second->second;
    }

    /// Insert or update a key-value pair, evicting the LRU entry if over capacity.
    Value& put(const Key& key, Value value) {
        auto it = map_.find(key);
        if (it != map_.end()) {
            it->second->second = std::move(value);
            list_.splice(list_.begin(), list_, it->second);
            return it->second->second;
        }

        if (capacity_ == 0) {
            // Degenerate zero-capacity cache: keep nothing.
            list_.clear();
            map_.clear();
        } else if (list_.size() >= capacity_) {
            const auto& oldest = list_.back().first;
            map_.erase(oldest);
            list_.pop_back();
        }

        list_.emplace_front(key, std::move(value));
        map_[key] = list_.begin();
        return list_.front().second;
    }

private:
    size_t capacity_;
    std::list<std::pair<Key, Value>> list_;
    std::unordered_map<Key, typename std::list<std::pair<Key, Value>>::iterator> map_;
};

} // namespace gnss::core
