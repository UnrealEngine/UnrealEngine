// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#if defined(__clang__) || defined(__GNUC__)
#define V_NO_SANITIZE_ADDRESS __attribute__((no_sanitize_address))
#else
#define V_NO_SANITIZE_ADDRESS
#endif

#include "VVMValue.h"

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

#if USING_THREAD_SANITISER || USING_INSTRUMENTATION
// Lets TSAN_ATOMIC hold a VValue: its copy operations are user-provided, so std::atomic<VValue> is ill-formed, and this holds
// the bits instead. Include this header wherever TSAN_ATOMIC(VValue) is used.
template <>
class TTSANSafeValue<Verse::VValue>
{
	std::atomic<uint64> Bits{Verse::VValue().Encode()};

public:
	TTSANSafeValue() = default;
	TTSANSafeValue(Verse::VValue InValue)
		: Bits(InValue.Encode())
	{
	}
	TTSANSafeValue(const TTSANSafeValue& Other)
		: Bits(Other.Bits.load(std::memory_order_relaxed))
	{
	}
	TTSANSafeValue& operator=(const TTSANSafeValue& Other)
	{
		Bits.store(Other.Bits.load(std::memory_order_relaxed), std::memory_order_relaxed);
		return *this;
	}

	operator Verse::VValue() const { return Verse::VValue::Decode(Bits.load(std::memory_order_relaxed)); }
	void operator=(Verse::VValue InValue) { Bits.store(InValue.Encode(), std::memory_order_relaxed); }
	bool operator==(const TTSANSafeValue& Other) const { return Bits.load(std::memory_order_relaxed) == Other.Bits.load(std::memory_order_relaxed); }
};
#endif // USING_THREAD_SANITISER || USING_INSTRUMENTATION

#endif // WITH_VERSE_VM
