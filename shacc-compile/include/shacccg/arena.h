// Vita3K emulator project / shacc-compile clean-room port
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#pragma once

#include <shacccg/shacccg.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string_view>
#include <utility>
#include <vector>

namespace shacc {

struct AllocatorCallbacks {
    SceShaccCgAllocFunc alloc_fn = nullptr;
    SceShaccCgFreeFunc free_fn = nullptr;
    void *user_data = nullptr;

    void *allocate(size_t size) const {
        if (alloc_fn) {
            return alloc_fn(user_data, size);
        }
        return std::malloc(size);
    }

    void deallocate(void *ptr) const {
        if (!ptr) {
            return;
        }
        if (free_fn) {
            free_fn(user_data, ptr);
            return;
        }
        std::free(ptr);
    }
};

class Arena {
public:
    static constexpr size_t DEFAULT_BLOCK_SIZE = 16384;

    explicit Arena(AllocatorCallbacks callbacks = {}, size_t block_size = DEFAULT_BLOCK_SIZE)
        : callbacks_(callbacks), default_block_size_(block_size) {}

    ~Arena() {
        release_all();
    }

    Arena(const Arena &) = delete;
    Arena &operator=(const Arena &) = delete;

    void *alloc_raw(size_t size, size_t align = alignof(std::max_align_t)) {
        if (size == 0) {
            size = 1;
        }
        if (align < sizeof(void *)) {
            align = sizeof(void *);
        }

        if (!blocks_.empty()) {
            Block &cur = blocks_.back();
            size_t aligned = (cur.used + (align - 1)) & ~(align - 1);
            if (aligned + size <= cur.capacity) {
                void *ptr = cur.data + aligned;
                cur.used = aligned + size;
                return ptr;
            }
        }

        size_t cap = std::max(default_block_size_, size + align);
        auto *mem = static_cast<uint8_t *>(callbacks_.allocate(cap));
        if (!mem) {
            return nullptr;
        }
        blocks_.push_back(Block{mem, cap, 0});
        Block &cur = blocks_.back();
        size_t aligned = (cur.used + (align - 1)) & ~(align - 1);
        void *ptr = cur.data + aligned;
        cur.used = aligned + size;
        return ptr;
    }

    template <typename T, typename... Args>
    T *make(Args &&...args) {
        void *mem = alloc_raw(sizeof(T), alignof(T));
        if (!mem) {
            return nullptr;
        }
        return new (mem) T(std::forward<Args>(args)...);
    }

    template <typename T>
    T *alloc_array(size_t count) {
        if (count == 0) {
            return nullptr;
        }
        void *mem = alloc_raw(sizeof(T) * count, alignof(T));
        if (!mem) {
            return nullptr;
        }
        auto *arr = static_cast<T *>(mem);
        for (size_t i = 0; i < count; ++i) {
            new (&arr[i]) T();
        }
        return arr;
    }

    const char *strdup(std::string_view sv) {
        char *buf = static_cast<char *>(alloc_raw(sv.size() + 1, 1));
        if (!buf) {
            return nullptr;
        }
        if (!sv.empty()) {
            std::memcpy(buf, sv.data(), sv.size());
        }
        buf[sv.size()] = '\0';
        return buf;
    }

    uint8_t *copy_bytes(const void *src, size_t size, size_t align = 16) {
        uint8_t *buf = static_cast<uint8_t *>(alloc_raw(size, align));
        if (!buf) {
            return nullptr;
        }
        if (src && size > 0) {
            std::memcpy(buf, src, size);
        }
        return buf;
    }

    void release_all() {
        for (auto it = blocks_.rbegin(); it != blocks_.rend(); ++it) {
            callbacks_.deallocate(it->data);
        }
        blocks_.clear();
    }

    const AllocatorCallbacks &callbacks() const {
        return callbacks_;
    }

private:
    struct Block {
        uint8_t *data = nullptr;
        size_t capacity = 0;
        size_t used = 0;
    };

    AllocatorCallbacks callbacks_;
    size_t default_block_size_;
    std::vector<Block> blocks_;
};

} // namespace shacc
