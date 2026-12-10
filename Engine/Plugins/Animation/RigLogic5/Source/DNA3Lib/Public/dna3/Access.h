// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <n2io/Buffer.h>

#include <type_traits>

namespace dna3 {

// A view's access is part of its type. A read-write handle
// (`Joints<ReadWrite>`, from a non-const Fragment) hands out the element
// types as declared and, on a Mutable backing, auto-creates a missing unit
// on first touch; a read-only handle (`Joints<ReadOnly>`, from a const
// Fragment) hands out const-qualified elements and never creates, dirties
// or writes, whatever the backing - and neither does any copy of it, since
// the tag survives `auto`.
struct ReadWrite {};
struct ReadOnly {};

namespace impl {

template<class T, class TAccess>
struct AccessAs;

template<class T>
struct AccessAs<T, ReadWrite> {
    using type = T;
};

template<class T>
struct AccessAs<T, ReadOnly> {
    using type = n2io::ConstAs<T, const T>;
};

}  // namespace impl

// The element type a TAccess handle hands out for a declared element type
// T: as declared for ReadWrite, const pushed inside the Buffer / Proxy
// nesting for ReadOnly.
template<class T, class TAccess>
using AccessAs = typename impl::AccessAs<T, TAccess>::type;

// A read-write handle converts to a read-only one, never the reverse.
template<class TFrom, class TTo>
using EnableAccessNarrowing =
    typename std::enable_if<std::is_same<TFrom, ReadWrite>::value && std::is_same<TTo, ReadOnly>::value, int>::type;

}  // namespace dna3
