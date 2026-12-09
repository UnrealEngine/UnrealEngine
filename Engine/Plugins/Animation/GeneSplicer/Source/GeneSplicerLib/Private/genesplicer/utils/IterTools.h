// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "genesplicer/Macros.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <type_traits>
#if defined(_MSC_VER) && !defined(__clang__) && (_MSC_VER < 1938) && (_MSC_VER >= 1900) && (__cplusplus >= 202002L)
    #include <span>
#endif
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

template<class TIterator, typename TDistance>
TIterator advanced(TIterator source, TDistance distance) {
    std::advance(source, distance);
    return source;
}

template<class TIterator, class Predicate>
typename TIterator::difference_type advanceWhile(TIterator& it, const TIterator& end, Predicate pred) {
    const auto start = it;
    while (it != end && pred(*it)) {
        ++it;
    }
    return it - start;
}

// Copies at most size elements. The destination capacity is the bound that matters: callers pair a source range with a
// buffer sized from a DIFFERENT deserialized field (see constructWithPadding, which pads from xs but copies each of
// xs/ys/zs), so a source longer than the destination is reachable from crafted input. Truncate explicitly on every
// toolchain: the MSVC checked-iterator forms below only trap - a crash, not a defence - and are kept because MSVC < 19.38
// debug builds reject (C4996) an unchecked pointer destination outright. The range is measured and then copied, so it
// has to be multi-pass: forward iterators or stronger (every caller passes pointers or contiguous-container iterators),
// never single-pass input iterators.
template<class TForwardIterator, class TOutputIterator>
inline void safeCopy(const TForwardIterator& start, const TForwardIterator& end, TOutputIterator destination, std::size_t size) {
    static_assert(
        std::is_base_of<std::forward_iterator_tag, typename std::iterator_traits<TForwardIterator>::iterator_category>::value,
        "safeCopy traverses the source twice and needs a forward iterator");
    const auto available = static_cast<std::size_t>(std::distance(start, end));
    const auto count = (available < size) ? available : size;
    // An empty destination is a null pointer, which MSVC's checked iterator rejects even for a zero-length copy.
    if (count == 0u) {
        return;
    }
    const auto last = advanced(start, static_cast<typename std::iterator_traits<TForwardIterator>::difference_type>(count));
#if defined(_MSC_VER) && !defined(__clang__) && (_MSC_VER < 1938)
    #if (_MSC_VER >= 1900) && (__cplusplus >= 202002L)
    std::copy(start, last, std::span{destination, count}.begin());
    #else
    std::copy(start, last, stdext::make_checked_array_iterator(destination, count));
    #endif
#else
    std::copy(start, last, destination);
#endif
}

}  // namespace gs4
