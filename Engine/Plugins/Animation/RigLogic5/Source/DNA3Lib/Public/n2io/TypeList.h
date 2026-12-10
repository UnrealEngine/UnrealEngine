// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "n2io/Macros.h"

N2IO_IGNORE_STDLIB_WARNINGS_PUSH
#include <cstddef>
#include <type_traits>
N2IO_IGNORE_STDLIB_WARNINGS_POP

namespace n2io {

// Compile-time list of types. Public so schema authors can write
// negative-case fixtures against the schema-integrity traits; the impl
// helpers below are not schema-author surface.

template<class... Ts>
struct TypeList {};

namespace impl {

template<std::size_t... Is>
struct IndexSequence {};

// The right half shifted past the left.
template<class TLeft, class TRight>
struct JoinIndexSequences;

template<std::size_t... Ls, std::size_t... Rs>
struct JoinIndexSequences<IndexSequence<Ls...>, IndexSequence<Rs...>> {
    using type = IndexSequence<Ls..., (sizeof...(Ls) + Rs)...>;
};

// 0 .. N-1, built by halving so the instantiation chain is log-deep.
template<std::size_t N>
struct MakeIndexSequence
    : JoinIndexSequences<typename MakeIndexSequence<N / 2u>::type, typename MakeIndexSequence<N - N / 2u>::type> {};

template<>
struct MakeIndexSequence<0u> {
    using type = IndexSequence<>;
};

template<>
struct MakeIndexSequence<1u> {
    using type = IndexSequence<0u>;
};

// A pack laid out as one class with a position-tagged base per element:
// indexing is one overload resolution.
template<std::size_t I, class T>
struct IndexedType {
    using type = T;
};

template<class TSeq, class... Ts>
struct IndexedPack;

template<std::size_t... Is, class... Ts>
struct IndexedPack<IndexSequence<Is...>, Ts...> : IndexedType<Is, Ts>... {};

template<std::size_t I, class T>
IndexedType<I, T> indexedTypeAt(const IndexedType<I, T>&);

template<class TIndexedType>
struct IndexedTypeOf;

template<std::size_t I, class T>
struct IndexedTypeOf<IndexedType<I, T>> {
    using type = T;
};

// Out-of-bounds I is a hard error (no base carries the position); callers
// keep I < length.
template<class TList, std::size_t I>
struct At;

template<class... Ts, std::size_t I>
struct At<TypeList<Ts...>, I> {
    using type = typename IndexedTypeOf<decltype(indexedTypeAt<I>(
        IndexedPack<typename MakeIndexSequence<sizeof...(Ts)>::type, Ts...>{}))>::type;
};

template<class TList>
struct LengthOf;

template<class... Ts>
struct LengthOf<TypeList<Ts...>> {
    static constexpr std::size_t value = sizeof...(Ts);
};

template<class A, class B>
struct Concat;

template<class... As, class... Bs>
struct Concat<TypeList<As...>, TypeList<Bs...>> {
    using type = TypeList<As..., Bs...>;
};

template<class T, class Pack>
struct PushFront;

template<class T, class... Ts>
struct PushFront<T, TypeList<Ts...>> {
    using type = TypeList<T, Ts...>;
};

// All-of / any-of folds without recursion (the BoolPack shift idiom).
template<bool...>
struct BoolPack;

template<bool... Bs>
struct AllOf {
    static const bool value = std::is_same<BoolPack<true, Bs...>, BoolPack<Bs..., true>>::value;
};

template<bool... Bs>
struct AnyOf {
    static const bool value = !std::is_same<BoolPack<false, Bs...>, BoolPack<Bs..., false>>::value;
};

template<class T, class Pack>
struct Contains;

template<class T, class... Ts>
struct Contains<T, TypeList<Ts...>> {
    static constexpr bool value = AnyOf<std::is_same<T, Ts>::value...>::value;
};

template<class TList>
struct Unique;

template<>
struct Unique<TypeList<>> {
    static constexpr bool value = true;
};

template<class THead, class... TTail>
struct Unique<TypeList<THead, TTail...>> {
    static constexpr bool value = !Contains<THead, TypeList<TTail...>>::value && Unique<TypeList<TTail...>>::value;
};

}  // namespace impl

}  // namespace n2io
