#ifndef SGE_UTILS_FRAME_ARENA_HPP_
#define SGE_UTILS_FRAME_ARENA_HPP_

#include <cstddef>
#include <type_traits>
#include <utility>

namespace sge {

namespace FrameArena {
    void Init(size_t size);
    void* Allocate(size_t size, size_t alignment);
    void* Copy(const void* data, size_t dataSize);
    void Clear();

    template <typename T, typename... TArgs>
    T* Allocate(TArgs&&... args) {
        static_assert(std::is_trivially_destructible_v<T>, "T must be trivially destructible.");
        void* buf = static_cast<T*>(Allocate(sizeof(T), alignof(T)));
        return ::new (buf) T(std::forward<TArgs>(args)...);
    }

    template <typename T>
    T* Copy(const T& data) {
        return static_cast<T*>(Copy(&data, sizeof(T)));
    }
};

}

#endif // SGE_UTILS_FRAME_ARENA_HPP_