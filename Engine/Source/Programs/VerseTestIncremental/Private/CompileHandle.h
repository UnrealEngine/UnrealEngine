// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBlob.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "HAL/UnrealMemory.h"
#include "IO/IoHash.h"
#include "Memory/MemoryView.h"
#include "Templates/UnrealTemplate.h"

#include <new>

class ICompileSession;
struct FDataItemType;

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

	/** ReaderType is the type the caller reads the value as. */
	const void* GetUntyped(const FDataItemType* ReaderType) const;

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

	// A new value from a saved blob, allocated with FMemory::Malloc. Null if the blob does not load.
	void* (*Load)(FMemoryView Blob);

	// Ness name of the type
	FString (*GetTypeName)();

	// See HashNessSchema
	FIoHash (*GetSchemaHash)();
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
	},
	[](FMemoryView Blob) -> void*
	{
		T* Loaded = new (FMemory::Malloc(sizeof(T), alignof(T))) T{};
		if (!LoadNessBlob(Blob, *Loaded))
		{
			Loaded->~T();
			FMemory::Free(Loaded);
			return nullptr;
		}
		return Loaded;
	},
	[]() { return GetNessTypeName<T>(); },
	[]()
	{
		static const FIoHash Hash = HashNessSchema<T>();
		return Hash;
	}};

/** Fills a slot with raw bytes. */
class FOutputHandleUntyped : public TCompileHandleUntyped
{
public:
	/** Publishes the bytes as the handle's value. A handle is finalized once. */
	void FinalizeBytes(TArray64<uint8>&& Bytes) const;

	/** Publishes the handle with no value. */
	void FinalizeEmpty() const;

	/** Instead of finalizing: readers of this handle read Target. Target does not need to be finalized. */
	void FinalizeForward(const TCompileHandleUntyped& Target) const;

protected:
	/** The session takes ownership of Object, which must be allocated with FMemory::Malloc. */
	void FinalizeUntyped(void* Object, const FDataItemType* Type) const;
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
	 * Publishes the value. A handle is finalized once.
	 * T must be reflected for Ness, or have a custom Ness binding.
	 */
	void Finalize(T Value) const;

	void FinalizeForward(const TCompileHandle<T>& Target) const;

	void FinalizeBytes(TArray64<uint8>&& Bytes) const = delete;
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
	return static_cast<const T*>(GetUntyped(&TDataItemType<T>));
}

template <typename T>
void TOutputHandle<T>::FinalizeForward(const TCompileHandle<T>& Target) const
{
	FOutputHandleUntyped::FinalizeForward(Target);
}

template <typename T>
void TOutputHandle<T>::Finalize(T Value) const
{
	void* Memory = FMemory::Malloc(sizeof(T), alignof(T));
	FinalizeUntyped(new (Memory) T(MoveTemp(Value)), &TDataItemType<T>);
}
