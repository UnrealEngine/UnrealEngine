// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/Requires.h"
#include "Templates/TypeCompatibleBytes.h"
#include "Misc/Crc.h"

#include <stdint.h>
#include <type_traits>


namespace UE
{
	// Murmur3 32-bit mixing step and fmix finalizers. Defined here (not a shared header) so the
	// very low-level Templates/TypeHash.h stays lean - in particular it avoids pulling
	// <initializer_list> into a near-ubiquitous header. The initializer-list Murmur32/64 helpers
	// live in Containers/HashTable.h.
	[[nodiscard]] inline constexpr uint32 MurmurStep32(uint32 Hash, uint32 Element)
	{
		Element *= 0xcc9e2d51u;
		Element = (Element << 15) | (Element >> (32 - 15));
		Element *= 0x1b873593u;

		Hash ^= Element;
		Hash = (Hash << 13) | (Hash >> (32 - 13));
		return Hash * 5u + 0xe6546b64u;
	}

	[[nodiscard]] inline constexpr uint32 MurmurFinalize32(uint32 Hash)
	{
		Hash ^= Hash >> 16;
		Hash *= 0x85ebca6b;
		Hash ^= Hash >> 13;
		Hash *= 0xc2b2ae35;
		Hash ^= Hash >> 16;
		return Hash;
	}

	[[nodiscard]] inline constexpr uint64 MurmurFinalize64(uint64 Hash)
	{
		Hash ^= Hash >> 33;
		Hash *= 0xff51afd7ed558ccdull;
		Hash ^= Hash >> 33;
		Hash *= 0xc4ceb9fe1a85ec53ull;
		Hash ^= Hash >> 33;
		return Hash;
	}

	namespace Private
	{
		// FORCENOINLINE: this is reached at every uint64/pointer GetTypeHash site (PointerHash routes
		// through it too), and inlining the full MurmurFinalize64 at each one measurably bloats code
		// size on size-constrained targets (Switch/mobile). Emitting it once + calling keeps the binary
		// small; constexpr is preserved so compile-time hashing still folds.
		[[nodiscard]] FORCENOINLINE inline constexpr uint32 GetTypeHash64(uint64 Value)
		{
			// Fully avalanche the 64 bits and take the low 32. The previous fold
			// ((uint32)Value + (uint32)(Value >> 32) * 23) left the low word unmixed, so aligned or
			// low-entropy 64-bit keys clustered badly once reduced to hash-table buckets.
			return (uint32)MurmurFinalize64(Value);
		}

		// std::is_integral / std::is_scalar do not classify the native 128-bit integer types as
		// integral on every standard library (notably the MSVC STL used by clang-cl), which would
		// silently route GetTypeHash(__int128) to a narrowing uint32 overload instead of the 16-byte
		// branch below. Detect them explicitly so the wide branch is reached on every toolchain that
		// has a native 128-bit integer.
		template <typename T>
		inline constexpr bool TIsNative128BitInteger_V = false;
#if defined(__SIZEOF_INT128__)
		template <> inline constexpr bool TIsNative128BitInteger_V<__int128> = true;
		template <> inline constexpr bool TIsNative128BitInteger_V<unsigned __int128> = true;
#endif
	}
}

/**
 * Combines two hash values to get a third.
 * Note - this function is not commutative.
 *
 * This function cannot change for backward compatibility reasons.
 * You may want to choose HashCombineFast for a better in-memory hash combining function.
 */
[[nodiscard]] inline constexpr uint32 HashCombine(uint32 A, uint32 C)
{
	uint32 B = 0x9e3779b9;
	A += B;

	A -= B; A -= C; A ^= (C>>13);
	B -= C; B -= A; B ^= (A<<8);
	C -= A; C -= B; C ^= (B>>13);
	A -= B; A -= C; A ^= (C>>12);
	B -= C; B -= A; B ^= (A<<16);
	C -= A; C -= B; C ^= (B>>5);
	A -= B; A -= C; A ^= (C>>3);
	B -= C; B -= A; B ^= (A<<10);
	C -= A; C -= B; C ^= (B>>15);

	return C;
}
template <
	typename... Types
	UE_REQUIRES((std::is_convertible_v<Types, uint32> && ...))
>
[[nodiscard]] inline constexpr uint32 HashCombine(uint32 A, Types... Vals)
{
	if constexpr (sizeof...(Types) > 0)
	{
		A = HashCombine(A, HashCombine((uint32)Vals...));
	}
	return A;
}

/**
 * One hash-mixing step, without the final avalanche. To combine several values cheaply, fold them
 * with HashMixStep() and call HashMixFinalize() once at the end (see GetArrayHash) instead of paying
 * for a finalize on every element. HashCombineFast() is the single-value shorthand for both.
 *
 * Uses a Murmur3 32-bit mixing round, which is bijective in both A and B (holding either argument
 * fixed, distinct values of the other always produce distinct outputs), non-commutative, and
 * non-zero for (0, 0). Paired with the bijective HashMixFinalize(), two same-length sequences
 * differing in any single element can never collide.
 *
 * WARNING!  The intermediate value is NOT well mixed on its own - never use it directly as a hash.
 *           Always pass the folded accumulator through HashMixFinalize().
 */
[[nodiscard]] inline constexpr uint32 HashMixStep(uint32 A, uint32 B)
{
	return UE::MurmurStep32(A, B);
}

/**
 * Avalanches a HashMixStep() accumulator into a well-mixed final hash.
 *
 * FORCENOINLINE: this lands at every HashCombineFast()/GetArrayHash() site; inlining the Murmur fmix
 * at each one bloats code size (notably on Switch). Emitted once + called instead. constexpr is kept
 * so compile-time hashing still folds.
 */
[[nodiscard]] FORCENOINLINE inline constexpr uint32 HashMixFinalize(uint32 Hash)
{
	return UE::MurmurFinalize32(Hash);
}

/**
 * Combines two hash values to get a third.
 * Note - this function is not commutative.
 *
 * Folds B into A and fully avalanches the result. The previous version omitted the finalizer, which
 * left the output poorly mixed and clustered badly for structured keys (aligned pointers, sparse or
 * low-entropy data).
 *
 * WARNING!  This function is subject to change and should only be used for creating
 *           combined hash values which don't leave the running process,
 *           e.g. GetTypeHash() overloads.
 */
[[nodiscard]] inline constexpr uint32 HashCombineFast(uint32 A, uint32 B)
{
	return HashMixFinalize(HashMixStep(A, B));
}
template <
	typename... Types
	UE_REQUIRES((std::is_convertible_v<Types, uint32> && ...))
>
[[nodiscard]] inline constexpr uint32 HashCombineFast(uint32 A, Types... Vals)
{
	if constexpr (sizeof...(Types) == 0)
	{
		return A;
	}
	else
	{
		// Fold every value with the cheap (non-finalizing) combine, then avalanche once at the end.
		// Chaining the 2-arg HashCombineFast instead would finalize on every step (N-1 redundant
		// Murmur passes). This is the fast, well-distributed way to combine many values in one call.
		uint32 Hash = A;
		((Hash = HashMixStep(Hash, (uint32)Vals)), ...);
		return HashMixFinalize(Hash);
	}
}

[[nodiscard]] inline uint32 PointerHash(const void* Key)
{
	// GetTypeHash64 now finalizes internally, so no separate pre-mix is needed.
	return UE::Private::GetTypeHash64(reinterpret_cast<UPTRINT>(Key));
}

[[nodiscard]] inline uint32 PointerHash(const void* Key, uint32 C)
{
	// we can use HashCombineFast here because pointers are non-persistent
	return HashCombineFast(PointerHash(Key), C);
}


//
// Hash functions for common types.
//
// WARNING!  GetTypeHash result values are not expected to leave the running process.
//           Do not persist them to disk, send them to another running process or
//           expect them to be consistent across multiple runs.
//

template <
	typename ScalarType,
	std::enable_if_t<(std::is_scalar_v<ScalarType> || UE::Private::TIsNative128BitInteger_V<ScalarType>) && !std::is_same_v<ScalarType, TCHAR*> && !std::is_same_v<ScalarType, const TCHAR*>>* = nullptr
>
[[nodiscard]] inline uint32 GetTypeHash(ScalarType Value)
{
	if constexpr (std::is_integral_v<ScalarType> || UE::Private::TIsNative128BitInteger_V<ScalarType>)
	{
		if constexpr (sizeof(ScalarType) <= 4)
		{
			return Value;
		}
		else if constexpr (sizeof(ScalarType) == 8)
		{
			return UE::Private::GetTypeHash64(Value);
		}
		else if constexpr (sizeof(ScalarType) == 16)
		{
			const uint64 Low = (uint64)Value;
			const uint64 High = (uint64)(Value >> 64);
			// Combine the halves rather than XOR them: XOR is commutative and lossy, so (Low, High)
			// and (High, Low) would collide.
			return HashCombineFast(GetTypeHash(Low), GetTypeHash(High));
		}
		else
		{
			static_assert(sizeof(ScalarType) == 0, "Unsupported integral type");
			return 0;
		}
	}
	else if constexpr (std::is_floating_point_v<ScalarType>)
	{
		// -0.0 and +0.0 compare equal, so they must hash equally: normalize the sign of zero.
		// (NaN is intentionally left alone - NaN != NaN, so it can never be found as a key.)
		if (Value == ScalarType(0))
		{
			Value = ScalarType(0);
		}

		if constexpr (std::is_same_v<ScalarType, float>)
		{
			// GetTypeHash(uint32) is the identity, so finalize directly rather than via GetTypeHash.
			return UE::MurmurFinalize32(BitCast<uint32>(Value));
		}
		else if constexpr (std::is_same_v<ScalarType, double>)
		{
			// GetTypeHash(uint64) already avalanches via GetTypeHash64.
			return GetTypeHash(BitCast<uint64>(Value));
		}
		else
		{
			static_assert(sizeof(ScalarType) == 0, "Unsupported floating point type");
			return 0;
		}
	}
	else if constexpr (std::is_enum_v<ScalarType>)
	{
		return GetTypeHash((__underlying_type(ScalarType))Value);
	}
	else if constexpr (std::is_pointer_v<ScalarType>)
	{
		// Once the TCHAR* deprecations below are removed, we want to prevent accidental string hashing, so this static_assert should be commented back in
		//static_assert(!TIsCharType<std::remove_pointer_t<ScalarType>>::Value, "Pointers to string types should use a PointerHash() or FCrc::Stricmp_DEPRECATED() call depending on requirements");

		return PointerHash(Value);
	}
	else
	{
		static_assert(sizeof(ScalarType) == 0, "Unsupported scalar type");
		return 0;
	}
}

template <
	typename T,
	uint32 N,
	std::enable_if_t<!std::is_same_v<const T, const TCHAR>>* = nullptr
>
UE_DEPRECATED(all, "Hashing arrays is deprecated - use PointerHash() instead to force a conversion to a pointer or GetArrayHash to hash the array contents")
inline uint32 GetTypeHash(T (&Array)[N])
{
	return PointerHash(Array);
}

template <typename T>
[[nodiscard]] inline uint32 GetArrayHash(const T* Ptr, uint64 Size, uint32 PreviousHash = 0)
{
	if (Size == 0)
	{
		return PreviousHash;
	}

	// Fold each element with the cheap (non-finalizing) combine, then avalanche once at the end.
	// This keeps array hashing fast while still producing a well-mixed result.
	uint32 Result = PreviousHash;
	while (Size)
	{
		Result = HashMixStep(Result, GetTypeHash(*Ptr));
		++Ptr;
		--Size;
	}

	return HashMixFinalize(Result);
}

// Use this when inside type that has GetTypeHash() (no in-parameters) implemented. It makes GetTypeHash dispatch in global namespace
template <typename T>
[[nodiscard]] UE_FORCEINLINE_HINT uint32 GetTypeHashHelper(const T& V) { return static_cast<uint32>(GetTypeHash(V)); }

// Use this when in a scope that has AppendHash to dispatch AppendHash using unqualified lookup.
template <typename BuilderType, typename ArgType>
inline void DispatchAppendHash(BuilderType& Builder, const ArgType& Arg)
{
	AppendHash(Builder, Arg);
}

/**
 * Combines the GetTypeHash() of every argument into one hash, so call sites don't have to spell out
 * GetTypeHash() around each value. Exactly equivalent to:
 *
 *     HashCombineFast(GetTypeHash(A), GetTypeHash(B), GetTypeHash(C))
 *
 * which makes the usual GetTypeHash() overload a one-liner:
 *
 *     friend uint32 GetTypeHash(const FMyKey& Key)
 *     {
 *         return HashCombineFastTypes(Key.Name, Key.Index, Key.bFlag);
 *     }
 *
 * Like the variadic HashCombineFast(), this folds with HashMixStep() and avalanches exactly once, so
 * it costs a single Murmur pass however many arguments are passed - as opposed to chaining the 2-arg
 * HashCombineFast(), which finalizes on every step. Arguments are folded left to right, so this is
 * not commutative. A single argument returns that argument's GetTypeHash() unchanged, mirroring how
 * HashCombineFast(A) returns A.
 *
 * Arguments go through GetTypeHashHelper(), so types that also have a member GetTypeHash() (which
 * would otherwise hide the free function) still resolve correctly.
 *
 * For values that can't be gathered into one argument list - because they come from a loop, or sit
 * behind #if branches - fold them with HashMixStep() and call HashMixFinalize() once at the end
 * instead (see GetArrayHash), or use FHashBuilder from Misc/HashBuilder.h.
 *
 * WARNING!  Inherits HashCombineFast()'s contract: the result is subject to change and should only be
 *           used for combined hash values which don't leave the running process. Do not persist it,
 *           serialize it, send it to another process, or rely on it across engine versions.
 */
template <typename FirstType, typename... RestTypes>
[[nodiscard]] inline uint32 HashCombineFastTypes(const FirstType& First, const RestTypes&... Rest)
{
	uint32 Hash = GetTypeHashHelper(First);
	if constexpr (sizeof...(RestTypes) > 0)
	{
		((Hash = HashMixStep(Hash, GetTypeHashHelper(Rest))), ...);
		Hash = HashMixFinalize(Hash);
	}
	return Hash;
}
