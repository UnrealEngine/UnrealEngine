// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "pma/PolyAllocator.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365)
#endif
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace pma {

namespace impl {

// A move between containers whose allocators are unequal and do not propagate has to move every element. The standard
// library of Visual Studio 2015 exchanges the nodes of a list and of the unordered containers there - a move
// assignment of the latter ends the process, the other moves leave each container freeing the other's nodes to its
// own resource - and libstdc++ before 7.4 and 8.3 leaks the buckets of the unordered container assigned to.
template<class TContainer>
class ElementWiseMove : public TContainer {
public:
    using TContainer::TContainer;

    ElementWiseMove() = default;
    ElementWiseMove(const ElementWiseMove&) = default;
    ElementWiseMove(ElementWiseMove&&) = default;

    // Takes the container itself, so that its own constructor of this signature is not inherited
    ElementWiseMove(TContainer&& rhs, const typename TContainer::allocator_type& alloc) :
        TContainer(alloc) {
        if (alloc == rhs.get_allocator()) {
            TContainer::swap(rhs);
            return;
        }
        // rhs is taken whole first, so that no container outliving this constructor ever holds a moved-from element
        TContainer taken(std::move(rhs));
        TContainer moved = emptied<TContainer>(taken, alloc, nullptr);
        for (auto it = taken.begin(); it != taken.end(); ++it) {
            moved.insert(moved.end(), std::move(mutableOf(*it)));
        }
        TContainer::swap(moved);
    }

    ElementWiseMove& operator=(const ElementWiseMove&) = default;

    ElementWiseMove& operator=(ElementWiseMove&& rhs) noexcept(std::is_nothrow_move_assignable<TContainer>::value) {
        using Traits = std::allocator_traits<typename TContainer::allocator_type>;
        const bool exchanges =
            Traits::propagate_on_container_move_assignment::value || (this->get_allocator() == rhs.get_allocator());
        if (exchanges) {
            TContainer::operator=(std::move(rhs));
        } else {
            ElementWiseMove moved(std::move(rhs), this->get_allocator());
            TContainer::swap(moved);
        }
        return *this;
    }

    ElementWiseMove& operator=(std::initializer_list<typename TContainer::value_type> elements) {
        TContainer::operator=(elements);
        return *this;
    }

private:
    template<class UContainer>
    static UContainer emptied(const UContainer& like,
                              const typename UContainer::allocator_type& alloc,
                              typename UContainer::hasher* /*unused*/) {
        // Sized for the elements, not for the buckets the other holds, which may be many more than it needs
        UContainer container(0u, like.hash_function(), like.key_eq(), alloc);
        container.max_load_factor(like.max_load_factor());
        container.reserve(like.size());
        return container;
    }

    template<class UContainer>
    static UContainer emptied(const UContainer& /*unused*/, const typename UContainer::allocator_type& alloc, ...) {
        return UContainer(alloc);
    }

    // A set stores its elements mutable and hands them out const; the const key of a map is copied
    static typename TContainer::value_type& mutableOf(const typename TContainer::value_type& element) {
        return const_cast<typename TContainer::value_type&>(element);
    }
};

template<class TContainer>
void swap(ElementWiseMove<TContainer>& lhs, ElementWiseMove<TContainer>& rhs) {
    lhs.swap(rhs);
}

#if defined(_MSC_VER) && (_MSC_VER < 1910)
template<class TList>
using MovableList = ElementWiseMove<TList>;

template<class TUnordered>
using MovableUnordered = ElementWiseMove<TUnordered>;
// The patch level of libstdc++ is not visible here, so every release before 9 counts as leaking
#elif defined(__GLIBCXX__) && (!defined(_GLIBCXX_RELEASE) || (_GLIBCXX_RELEASE < 9))
template<class TList>
using MovableList = TList;

template<class TUnordered>
using MovableUnordered = ElementWiseMove<TUnordered>;
#else
template<class TList>
using MovableList = TList;

template<class TUnordered>
using MovableUnordered = TUnordered;
#endif

}  // namespace impl

template<typename T, typename Allocator = PolyAllocator<T>>
using String = std::basic_string<T, std::char_traits<T>, Allocator>;

template<typename T, typename Allocator = PolyAllocator<T>>
using Vector = std::vector<T, Allocator>;

template<typename T, typename Allocator = PolyAllocator<Vector<T>>>
using Matrix = Vector<Vector<T>, Allocator>;

template<typename T, typename Allocator = PolyAllocator<T>>
using List = impl::MovableList<std::list<T, Allocator>>;

template<typename T, typename Allocator = PolyAllocator<T>>
using Set = std::set<T, std::less<T>, Allocator>;

template<typename T, typename Allocator = PolyAllocator<T>>
using UnorderedSet = impl::MovableUnordered<std::unordered_set<T, std::hash<T>, std::equal_to<T>, Allocator>>;

template<typename K, typename V, typename Allocator = PolyAllocator<std::pair<const K, V>>>
using Map = std::map<K, V, std::less<K>, Allocator>;

template<typename K, typename V, typename Allocator = PolyAllocator<std::pair<const K, V>>>
using UnorderedMap = impl::MovableUnordered<std::unordered_map<K, V, std::hash<K>, std::equal_to<K>, Allocator>>;

}  // namespace pma

// libstdc++ before GCC 13 (LWG 3705) specializes std::hash only for std::allocator strings
#if defined(__GLIBCXX__) && (!defined(_GLIBCXX_RELEASE) || (_GLIBCXX_RELEASE < 13))
namespace std {

template<std::size_t Alignment, class TDefaultMemoryResource>
struct hash<basic_string<char, char_traits<char>, pma::PolyAllocator<char, Alignment, TDefaultMemoryResource>>> {
    size_t operator()(const basic_string<char, char_traits<char>, pma::PolyAllocator<char, Alignment, TDefaultMemoryResource>>&
                          str) const noexcept {
        return _Hash_impl::hash(str.data(), str.size());
    }
};

}  // namespace std
#endif  // defined(__GLIBCXX__) && (!defined(_GLIBCXX_RELEASE) || (_GLIBCXX_RELEASE < 13))
