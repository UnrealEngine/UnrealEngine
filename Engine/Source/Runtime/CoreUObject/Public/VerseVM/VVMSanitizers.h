// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#if defined(__clang__) || defined(__GNUC__)
#define V_NO_SANITIZE_ADDRESS __attribute__((no_sanitize_address))
#else
#define V_NO_SANITIZE_ADDRESS
#endif

#include <type_traits>

namespace Verse
{
// Instantiated (unevaluated) by V_TSAN_RACE_WRITE_BARRIER_GET so that the layout check emits no runtime code.
template <typename TBarrier>
struct TWriteBarrierRaceReadLayout
{
	using TValue = typename TBarrier::TValue;
	static_assert(sizeof(TBarrier) == sizeof(TValue) && alignof(TBarrier) == alignof(TValue), "TWriteBarrier must hold exactly its TValue");
};
} // namespace Verse

// Deliberately racy read of a TWriteBarrier field in a TSAN_SAFE function (lock-free fast path, GC visitor). A macro because
// TWriteBarrier::Get() is not inlined into a no_sanitize caller, so its load would stay instrumented. Callers add TSAN_AFTER.
#define V_TSAN_RACE_WRITE_BARRIER_GET(Field) \
	(static_cast<void>(sizeof(::Verse::TWriteBarrierRaceReadLayout<std::remove_cv_t<std::remove_reference_t<decltype(Field)>>>)), \
		*reinterpret_cast<const decltype((Field).Get())*>(&(Field)))

#endif // WITH_VERSE_VM
