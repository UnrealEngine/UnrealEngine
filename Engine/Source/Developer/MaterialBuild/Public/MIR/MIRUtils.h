// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Misc/MemStack.h"
#include "Templates/TypeHash.h"

#if WITH_EDITOR

#define UE_API MATERIALBUILD_API

#define UE_MIR_UNREACHABLE() { check(!"Unreachable"); UE_ASSUME(false); }
#define UE_MIR_TODO() UE_MIR_UNREACHABLE()

namespace MIR
{

// A simple string view without constructors, to be used inside FValues.
struct FSimpleStringView
{
	const TCHAR* Ptr; // The string characters
	int32        Len; // The string length (excluding null byte)

	FStringView ToView() const { return { Ptr, Len }; }
	FString ToString() const { return FString{ ToView() }; }
	operator FStringView() const { return ToView(); }
	FSimpleStringView& operator=(FStringView View) { Ptr = View.GetData(); Len = View.Len(); return *this; }
	const TCHAR* operator*() const { return Ptr; }
};

// Creates a T instance using specified memstack allocator.
template<typename T, typename... TArgs>
T* MemStackAlloc(FMemStackBase& Allocator, TArgs&&... Args)
{
	return new (Allocator.PushBytes(sizeof(T), alignof(T))) T{ Forward<TArgs>(Args)... };
}

// Use this to efficiently allocate a temporary array using MemStack, instead
// of using TArray and going through the global allocator. Only declare local variable
// of this struct (i.e. do not "new TTemporaryArray")
// Remark: The allocated memory lifespan is the same as the TTemporaryArray local variable
// (it is deallocated when TTemporaryArray goes out of scope).
template <typename T>
struct TTemporaryArray : public TArrayView<T>
{
	FMemMark MemMark;

	TTemporaryArray(int32 Num)
	: MemMark{ FMemStack::Get() }
	{
		*static_cast<TArrayView<T>*>(this) = { (T*)FMemStack::Get().Alloc(sizeof(T) * Num, alignof(T)), Num };
	}

	TTemporaryArray(TConstArrayView<T> Source)
	: TTemporaryArray { Source.Num() }
	{
		static_assert(std::is_trivially_copyable_v<T>);
		FMemory::Memcpy(TArrayView<T>::GetData(), Source.GetData(), Source.NumBytes());
	}

	operator TConstArrayView<T>() const
	{
		return { TArrayView<T>::GetData(), TArrayView<T>::Num() };
	}

	void Zero()
	{
		FMemory::Memzero(TArrayView<T>::GetData(), sizeof(T) * TArrayView<T>::Num());
	}
};

// Allocates an uninitialized array of trivially-copyable elements from the given memstack allocator.
// The returned view is valid until the surrounding FMemMark goes out of scope.
template <typename T>
TArrayView<T> AllocArray(FMemStackBase& Allocator, int32 Count)
{
	static_assert(TIsTriviallyCopyAssignable<T>::Value);
	if (Count == 0)
	{
		return {};
	}
	T* Data = (T*)Allocator.Alloc(sizeof(T) * Count, alignof(T));
	return { Data, Count };
}

// Zeroes an array of elements.
template <typename T>
void ZeroArray(TArrayView<T> Array)
{
	static_assert(TIsTriviallyCopyAssignable<T>::Value);
	FMemory::Memzero(Array.GetData(), Array.Num() * sizeof(T));
}

// Tries to find a value with given Key into given TMap intance. If it's found, its value is assigned to OutValue.
// Returns whether the value was found and OutValue was set.
template <typename TKey, typename TValue>
bool Find(const TMap<TKey, TValue>& Map, const TKey& Key, TValue& OutValue)
{
	if (auto ValuePtr = Map.Find(Key)) {
		OutValue = *ValuePtr;
		return true;
	}
	return false;
}

// Returns whether two array views are equal by comparing their elements.
// Requires operator== to be defined for T.
template <typename T>
bool ArrayViewEquals(TArrayView<T> A, TArrayView<T> B)
{
	if (A.Num() != B.Num())
	{
		return false;
	}
	for (int32 i = 0; i < A.Num(); ++i)
	{
		if (!(A[i] == B[i]))
		{
			return false;
		}
	}
	return true;
}

// Computes a hash from a byte buffer using word-aligned reads folded with HashMixStep, then avalanched once.
// The pointer must be 4-byte aligned.
UE_API uint32 HashBytes(const void* InPtr, uint32 Size);

// Computes the hash of an array view by combining the hashes of its elements.
// Requires GetTypeHash to be defined for T.
template <typename T>
uint32 ArrayViewHash(TArrayView<T> Array)
{
	uint32 Hash = ::GetTypeHash(Array.Num());
	for (const T& Element : Array)
	{
		Hash = HashCombine(Hash, GetTypeHash(Element));
	}
	return Hash;
}

// Combines the hashes of the given values in order: folds each with HashMixStep and avalanches once at the end. A pointer
// or a 64-bit integer is folded as its two halves, skipping the 64-bit avalanche of its own GetTypeHash.
// Requires GetTypeHash to be defined for each other value type.
template <typename T, typename... TArgs>
uint32 HashCombineAll(const T& Value, const TArgs&... Args)
{
	using ::GetTypeHash;
	auto Fold = [](uint32 Hash, const auto& Element)
	{
		using FElement = std::decay_t<decltype(Element)>;
		if constexpr (std::is_pointer_v<FElement> || (std::is_integral_v<FElement> && sizeof(FElement) == 8))
		{
			const uint64 Bits = (uint64)(UPTRINT)Element;
			return HashMixStep(HashMixStep(Hash, uint32(Bits)), uint32(Bits >> 32));
		}
		else
		{
			return HashMixStep(Hash, GetTypeHash(Element));
		}
	};
	uint32 Hash = Fold(0, Value);
	((Hash = Fold(Hash, Args)), ...);
	return HashMixFinalize(Hash);
}

} // namespace MIR

#undef UE_API

#endif // #if WITH_EDITOR
