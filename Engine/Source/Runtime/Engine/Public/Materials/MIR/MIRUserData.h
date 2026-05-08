// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MIR/MIRUtils.h"
#include "Containers/Map.h"
#include "Misc/MemStack.h"
#include "Misc/Optional.h"
#include "Templates/UnrealTemplate.h"

#if WITH_EDITOR

#define UE_API ENGINE_API

namespace MIR {

// A typed container for arbitrary user data, backed by an external FMemStackBase.
//
// Entries are keyed by a (FName, TypeId) pair. The no-name overloads use FName{} as the
// implicit name, so by-type and by-name entries occupy disjoint slots and a Get<T>()
// against an entry written with Emplace<U>() returns empty when T != U (type mismatch
// is treated as "not present", protecting against silent miscasts).
//
// All stored values are owned by this container: memory is taken from the allocator and
// the destructor (if non-trivial) runs when this FUserData is destroyed. Use Emplace for
// in-place construction with forwarded args, or Put to store an existing value by copy/move.
//
// The latest Put/Emplace wins for the matching Get. Earlier overrides remain owned and
// are still destroyed when this FUserData dies.
struct FUserData
{
	explicit FUserData(FMemStackBase& InAllocator);
	~FUserData();

	UE_NONCOPYABLE(FUserData);

	// Constructs T in memory owned by this container under given Name, forwarding Args to T's constructor.
	template <typename T, typename... TArgs>
	T* Emplace(FName Name, TArgs&&... Args);

	// Equivalent to Emplace<T>(FName{}, Args...).
	template <typename T, typename... TArgs>
	T* Emplace(TArgs&&... Args);

	// Stores Value under given Name. Equivalent to Emplace<decay_t<T>>(Name, Forward<T>(Value)).
	template <typename T>
	void Put(FName Name, T&& Value);

	// Equivalent to Put<T>(FName{}, Forward<T>(Value)).
	template <typename T>
	void Put(T&& Value);

	// Returns a pointer to the previously registered entry under (Name, T), or null if absent
	// or if the slot at Name was registered with a different type.
	template <typename T>
	T* Get(FName Name);

	// Equivalent to Get<T>(FName{}).
	template <typename T>
	T* Get();

	// Returns the stored value at (Name, T), or DefaultValue if absent or registered with a different type.
	// DefaultValue is taken by value so lvalues and rvalues both work; it's MoveTemp'd into the return slot
	// when no entry exists. For primitives and small types this lowers to plain copies.
	template <typename T>
	T GetOrDefault(FName Name, T DefaultValue);

	// Equivalent to GetOrDefault<T>(FName{}, DefaultValue).
	template <typename T>
	T GetOrDefault(T DefaultValue);

	/*--------------------------------- Internal ---------------------------------*/

	// Destroys all owned objects and clears all previously set user datas.
	// Note: this will NOT flush the allocator memory.
	void Empty();

	// Registers Destructor to be invoked on Data when this container is destroyed.
	UE_API void DeferDestruct(void* Data, void (*Destructor)(void*));
	
	// Stable per-type integer used as half of the lookup key.
	template <typename T>
	static uintptr_t GetTypeId()
	{
		static const uint8 Id = 0;
		return reinterpret_cast<uintptr_t>(&Id);
	}

	// Backing allocator from which all owned values and bookkeeping nodes are taken.
	FMemStackBase& Allocator;

	// Map from (Name, TypeId) to the stored value pointer.
	TMap<TPair<FName, uintptr_t>, void*> Data;

	// Linked list of registered destructors, walked at destruction in reverse insertion order.
	struct FOwnedNode;
	FOwnedNode* OwnedHead = nullptr;
};


template <typename T, typename... TArgs>
T* FUserData::Emplace(FName Name, TArgs&&... Args)
{
	T* Ptr = new (Allocator.Alloc(sizeof(T), alignof(T))) T { Forward<TArgs>(Args)... };
	Data.FindOrAdd(TPair<FName, uintptr_t>{ Name, GetTypeId<T>() }) = Ptr;
	if constexpr (!std::is_trivially_destructible_v<T>)
	{
		DeferDestruct(Ptr, +[] (void* P) { static_cast<T*>(P)->~T(); });
	}
	return Ptr;
}

template <typename T, typename... TArgs>
T* FUserData::Emplace(TArgs&&... Args)
{
	return Emplace<T>(FName{}, Forward<TArgs>(Args)...);
}

template <typename T>
void FUserData::Put(FName Name, T&& Value)
{
	Emplace<typename TDecay<T>::Type>(Name, Forward<T>(Value));
}

template <typename T>
void FUserData::Put(T&& Value)
{
	Emplace<typename TDecay<T>::Type>(FName{}, Forward<T>(Value));
}

template <typename T>
T* FUserData::Get(FName Name)
{
	void* Found;
	if (MIR::Find(Data, TPair<FName, uintptr_t>{ Name, GetTypeId<T>() }, Found))
	{
		return static_cast<T*>(Found);
	}
	return nullptr;
}

template <typename T>
T* FUserData::Get()
{
	return Get<T>(FName{});
}

template <typename T>
T FUserData::GetOrDefault(FName Name, T DefaultValue)
{
	T* Ptr = Get<T>(Name);
	return Ptr ? *Ptr : MoveTemp(DefaultValue);
}

template <typename T>
T FUserData::GetOrDefault(T DefaultValue)
{
	return GetOrDefault<T>(FName{}, MoveTemp(DefaultValue));
}

} // namespace MIR

#undef UE_API

#endif // WITH_EDITOR
