#include <cmath>
#include <type_traits>
#include <atomic>
namespace std {
    using ::powf;
}

#if defined(__ANDROID__) && !defined(__cpp_lib_atomic_ref)
namespace std {
    template <class T>
    class atomic_ref {
        T* m_ptr;
    public:
        explicit atomic_ref(T& value) noexcept : m_ptr(&value) {}
        template <class Order>
        void store(T value, Order) const noexcept {
            __atomic_store_n(m_ptr, value, __ATOMIC_RELEASE);
        }
        template <class Order>
        T load(Order) const noexcept {
            return __atomic_load_n(m_ptr, __ATOMIC_ACQUIRE);
        }
    };
    template <class T>
    atomic_ref(T&) -> atomic_ref<T>;
}
#endif
