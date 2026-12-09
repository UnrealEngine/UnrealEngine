// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "pma/MemoryResource.h"
#include "pma/resources/DefaultMemoryResource.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <exception>
#include <memory>
#include <scoped_allocator>
#include <tuple>
#include <type_traits>
#include <utility>
#ifdef _MSC_VER
    #pragma warning(pop)
    #pragma warning(disable : 4068)
#endif

namespace pma {

namespace impl {

using min_align_t = void*;

template<typename T, typename U>
struct max_align_of {
    using type = typename std::conditional<(alignof(T) > alignof(U)), T, U>::type;
};

template<typename T, std::size_t Alignment, class TDefaultMemoryResource>
class PolyAllocator {
public:
    using value_type = T;
    using traits_type = std::allocator_traits<PolyAllocator>;

    template<typename U, std::size_t UAlignment, class UDefaultMemoryResource>
    friend class PolyAllocator;

public:
    PolyAllocator() {
#ifdef __clang__
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wexit-time-destructors"
#endif
        static TDefaultMemoryResource dmr;
#ifdef __clang__
    #pragma clang diagnostic pop
#endif
        pMemRes = &dmr;
    }

    PolyAllocator(MemoryResource* memRes) :
        PolyAllocator{} {
        if (memRes != nullptr) {
            pMemRes = memRes;
        }
    }

    PolyAllocator(std::nullptr_t /*unused*/) :
        PolyAllocator{} {
    }

    template<class U, std::size_t UAlignment, class UDefaultMemoryResource>
    PolyAllocator(const PolyAllocator<U, UAlignment, UDefaultMemoryResource>& rhs) :
        pMemRes{rhs.pMemRes} {
    }

    void* allocateBytes(std::size_t size, std::size_t alignment = Alignment) {
        return pMemRes->allocate(size, alignment);
    }

    void deallocateBytes(void* ptr, std::size_t size, std::size_t alignment = Alignment) {
        pMemRes->deallocate(ptr, size, alignment);
    }

    template<typename U = value_type>
    typename std::enable_if<!std::is_void<U>::value, U*>::type allocateObject(std::size_t count,
                                                                              std::size_t alignment = objectAlignment<U>()) {
        return static_cast<U*>(allocateBytes(count * sizeof(U), alignment));
    }

    // An object is given back through an allocator of the type it was allocated with. Through an allocator of an
    // abstract base the memory resource is asked at the base's size and the allocator's alignment, which is right only
    // where the resource ignores both at a deallocation or the object's type is no larger and no more aligned than that.
    template<typename U = value_type>
    typename std::enable_if<!std::is_void<U>::value>::type deallocateObject(U* ptr,
                                                                            std::size_t count,
                                                                            std::size_t alignment = objectAlignment<U>()) {
        deallocateBytes(static_cast<void*>(ptr), count * sizeof(U), alignment);
    }

    template<typename U = value_type, typename... Args>
    U* newObject(Args&&... args) {
        auto ptr = traits_type::allocate(*this, 1ul);
        // The object is constructed here, so a null allocation ends the process, in every build; the
        // allocate verbs hand the resource's answer on as it is. gcc 6 and 7 null-check the placement
        // new behind construct: without this branch their -Wnull-dereference reports the caller's
        // first use of the object.
        if (ptr == nullptr) {
            std::terminate();
        }
        traits_type::construct(*this, ptr, std::forward<Args>(args)...);
        return ptr;
    }

    template<typename U = value_type>
    void deleteObject(U* ptr) {
        traits_type::destroy(*this, ptr);
        traits_type::deallocate(*this, ptr, 1ul);
    }

    // Allocation function as requested by standard-library containers
    value_type* allocate(std::size_t count) {
        return allocateObject(count);
    }

    // Deallocation function as requested by standard-library containers
    void deallocate(value_type* ptr, std::size_t count) {
        deallocateObject(ptr, count);
    }

    static std::size_t getAlignment() {
        return Alignment;
    }

    MemoryResource* getMemoryResource() const {
        return pMemRes;
    }

private:
    // Alignment is a floor: a rebind keeps it, so an element aligned beyond it is asked for at its own alignment.
    // alignof is not named for an abstract element: Visual Studio 2015 refuses it in this function.
    template<typename U>
    static constexpr std::size_t objectAlignment() {
        return objectAlignment<U>(std::is_abstract<U>{});
    }

    template<typename U>
    static constexpr std::size_t objectAlignment(std::true_type /*abstract*/) {
        return Alignment;
    }

    // Chosen by type, not by a conditional expression: gcc 7 reports one whose branches the instantiation makes equal
    // under -Wduplicated-branches.
    template<typename U>
    static constexpr std::size_t objectAlignment(std::false_type /*abstract*/) {
        return std::conditional<(alignof(U) > Alignment),
                                std::integral_constant<std::size_t, alignof(U)>,
                                std::integral_constant<std::size_t, Alignment>>::type::value;
    }

    MemoryResource* pMemRes;
};

}  // namespace impl

template<typename T,
         std::size_t Alignment = alignof(typename impl::max_align_of<T, impl::min_align_t>::type),
         class TDefaultMemoryResource = DefaultMemoryResource>
class PolyAllocator : public std::scoped_allocator_adaptor<impl::PolyAllocator<T, Alignment, TDefaultMemoryResource>> {
private:
    using Impl = impl::PolyAllocator<T, Alignment, TDefaultMemoryResource>;
    using Base = std::scoped_allocator_adaptor<Impl>;

public:
    template<typename U>
    struct rebind {
        using other = PolyAllocator<U, Alignment, TDefaultMemoryResource>;
    };

    PolyAllocator() = default;

    PolyAllocator(MemoryResource* memRes) :
        Base{Impl{memRes}} {
    }

    template<class U, std::size_t UAlignment, class UDefaultMemoryResource>
    PolyAllocator(const PolyAllocator<U, UAlignment, UDefaultMemoryResource>& rhs) :
        Base{rhs} {
    }

    template<class U, std::size_t UAlignment, class UDefaultMemoryResource>
    PolyAllocator(const impl::PolyAllocator<U, UAlignment, UDefaultMemoryResource>& rhs) :
        Base{rhs} {
    }

    // The scoped allocator of the console standard libraries copies both
    // argument tuples of a pair construction, and turns a moved pair into
    // such tuples, so a pair built from a temporary or from anything moved
    // fails to build there alone. Refused here as well, under libstdc++
    // only: it hands a map's moved element over whole, the one moved pair
    // accepted, where the other libraries hand it over as a caller's
    // construction would - the MSVC library and libc++ 21 as a moved key
    // and a moved value. Refused too, with no temporary and no move at the
    // call, for what libstdc++ does inside: a deque's assignments, range
    // insert, resize to a value and shrink_to_fit instantiate a move, and
    // from GCC 12 an unordered map's range insert whose key type converts
    // can build the key first.
#if defined(__GLIBCXX__)
    using Base::construct;

    template<typename TFirst, typename TSecond, typename... TFirstArgs, typename... TSecondArgs>
    void construct(std::pair<TFirst, TSecond>* ptr,
                   std::piecewise_construct_t tag,
                   std::tuple<TFirstArgs...> first,
                   std::tuple<TSecondArgs...> second) {
        static_assert(std::is_copy_constructible<std::tuple<TFirstArgs...>>::value &&
                          std::is_copy_constructible<std::tuple<TSecondArgs...>>::value,
                      "pma::PolyAllocator refuses a pair construction from a temporary or a moved argument: the console "
                      "standard libraries copy the argument tuples of a pair construction. Pass named lvalues, or "
                      "construct the element first and assign to it, as in map[key] = std::move(value)");
        Base::construct(ptr, tag, std::move(first), std::move(second));
    }

    template<typename TFirst, typename TSecond, typename UFirst, typename USecond>
    void construct(std::pair<TFirst, TSecond>* ptr, UFirst&& first, USecond&& second) {
        construct(ptr,
                  std::piecewise_construct,
                  std::forward_as_tuple(std::forward<UFirst>(first)),
                  std::forward_as_tuple(std::forward<USecond>(second)));
    }

    // A moved pair of the element's own type and of a const key is taken for
    // a map's element.
    template<typename TFirst, typename TSecond, typename UFirst, typename USecond>
    void construct(std::pair<TFirst, TSecond>* ptr, std::pair<UFirst, USecond>&& value) {
        static_assert(std::is_const<TFirst>::value && std::is_same<std::pair<UFirst, USecond>, std::pair<TFirst, TSecond>>::value,
                      "pma::PolyAllocator refuses a pair construction from a moved pair, which a container also issues "
                      "when it relocates its elements: the console standard libraries cannot build it. Insert a named "
                      "pair or braces into a map, not std::make_pair, and keep a struct, not a std::pair, in a "
                      "container that moves its elements, such as a vector that grows");
        Base::construct(ptr, std::move(value));
    }
#endif  // defined(__GLIBCXX__)
};

template<typename T,
         std::size_t TAlignment,
         class TDefaultMemoryResource,
         typename U,
         std::size_t UAlignment,
         class UDefaultMemoryResource>
bool operator==(const PolyAllocator<T, TAlignment, TDefaultMemoryResource>& lhs,
                const PolyAllocator<U, UAlignment, UDefaultMemoryResource>& rhs) {
    return (TAlignment == UAlignment && lhs.getMemoryResource() == rhs.getMemoryResource());
}

template<typename T,
         std::size_t TAlignment,
         class TDefaultMemoryResource,
         typename U,
         std::size_t UAlignment,
         class UDefaultMemoryResource>
bool operator!=(const PolyAllocator<T, TAlignment, TDefaultMemoryResource>& lhs,
                const PolyAllocator<U, UAlignment, UDefaultMemoryResource>& rhs) {
    return !(lhs == rhs);
}

}  // namespace pma
