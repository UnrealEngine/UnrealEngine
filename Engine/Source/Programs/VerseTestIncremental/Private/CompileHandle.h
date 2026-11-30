// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBlob.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "IO/IoHash.h"
#include "Memory/MemoryView.h"

#include <new>

class ICompileSession;

/** Handles resolve through this. */
extern ICompileSession* GCurrentCompileSession;

/** Identity of the Index'th handle of a query. Index 0 is the query's output. */
FIoHash MakeHandleIdentity(const FIoHash& QueryIdentity, uint32 Index);

/** Reads a slot as raw bytes. */
class TCompileHandleUntyped
{
public:
	/** See MakeHandleIdentity. Zero for a null handle. */
	FIoHash Identity;

	const void* GetUntyped() const;

	/** Finalized with no value. Reads the handle, like Get. */
	bool IsEmpty() const;

	/** No bytes if the handle is empty. */
	FMemoryView GetBytes() const;

	/** Hash of the value, zero if the handle is empty. Reads the handle, like Get. */
	FIoHash GetContentHash() const;
};

/** What the session needs to do with the value in a typed slot. */
struct FDataItemType
{
	void (*Destroy)(void* DataItem);

	TArray64<uint8> (*Save)(const void* DataItem);

	bool (*Resave)(FMemoryView Blob, TArray64<uint8>& OutBlob);
};

template <typename T>
inline const FDataItemType TDataItemType = {
	[](void* DataItem) { static_cast<T*>(DataItem)->~T(); },
	[](const void* DataItem) { return SaveNessBlob(*static_cast<const T*>(DataItem)); },
	[](FMemoryView Blob, TArray64<uint8>& OutBlob)
	{
		T Scratch{};
		if (!LoadNessBlob(Blob, Scratch))
		{
			return false;
		}
		OutBlob = SaveNessBlob(Scratch);
		return true;
	}};

/** Fills a slot with raw bytes. */
class FOutputHandleUntyped : public TCompileHandleUntyped
{
public:
	/** Fills the pending slot with Size zeroed bytes. Call once. Readers do not see it until it is finalized. */
	FMutableMemoryView AllocateBytes(uint64 Size) const;

	/** Publishes the value to readers; do not write to it afterwards. Done automatically when the query returns. */
	void Finalize() const;

	/** Publishes the slot with no value. Call in place of allocating. */
	void FinalizeEmpty() const;

protected:
	/** Type is null for raw bytes. */
	void* AllocateUntyped(uint64 Size, uint64 Alignment, const FDataItemType* Type) const;
};

template <typename T>
class TOutputHandle;

template <typename T>
class TCompileHandle : public TCompileHandleUntyped
{
public:
	TCompileHandle() = default;

	TCompileHandle(const TOutputHandle<T>& OutputHandle);

	/** Null if the handle is empty. */
	const T* Get() const;

	// The memory holds a T, not bytes that mean anything to a reader.
	FMemoryView GetBytes() const = delete;
};

template <typename T>
class TOutputHandle : public FOutputHandleUntyped
{
public:
	/**
	 * Fills the pending slot with a default constructed T. Call once. Readers do not see it until it is finalized.
	 * T must be reflected for Ness, or have a custom Ness binding.
	 */
	T* Allocate() const;

	FMutableMemoryView AllocateBytes(uint64 Size) const = delete;
};

template <typename T>
TCompileHandle<T>::TCompileHandle(const TOutputHandle<T>& OutputHandle)
{
	Identity = OutputHandle.Identity;
}

// The handle a reader gets for an output handle
template <typename T>
TCompileHandle<T> ToReadHandle(const TOutputHandle<T>& OutputHandle)
{
	return OutputHandle;
}

inline TCompileHandleUntyped ToReadHandle(const FOutputHandleUntyped& OutputHandle)
{
	return OutputHandle;
}

template <typename T>
const T* TCompileHandle<T>::Get() const
{
	return static_cast<const T*>(GetUntyped());
}

template <typename T>
T* TOutputHandle<T>::Allocate() const
{
	void* Memory = AllocateUntyped(sizeof(T), alignof(T), &TDataItemType<T>);
	return new (Memory) T();
}
