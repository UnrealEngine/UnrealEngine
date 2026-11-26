// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#include <new>

class ICompileSession;

/** Handles resolve through this. */
extern ICompileSession* GCurrentCompileSession;

class TCompileHandleUntyped
{
public:
	uint64 HandleId = 0;

	const void* GetUntyped() const;

protected:
	void* AllocateUntyped(uint64 Size, uint64 Alignment, void (*Destroy)(void*)) const;

	void FinalizeUntyped() const;
};

template <typename T>
class TOutputHandle;

template <typename T>
class TCompileHandle : public TCompileHandleUntyped
{
public:
	TCompileHandle() = default;

	TCompileHandle(const TOutputHandle<T>& OutputHandle);

	const T* Get() const;
};

template <typename T>
class TOutputHandle : public TCompileHandleUntyped
{
public:
	/** Fills the empty slot with a default constructed T. Call once. Readers do not see it until it is finalized. */
	T* Allocate() const;

	/** Publishes the value to readers; do not write to it afterwards. Done automatically when the query returns. */
	void Finalize() const { FinalizeUntyped(); }
};

template <typename T>
TCompileHandle<T>::TCompileHandle(const TOutputHandle<T>& OutputHandle)
{
	HandleId = OutputHandle.HandleId;
}

template <typename T>
const T* TCompileHandle<T>::Get() const
{
	return static_cast<const T*>(GetUntyped());
}

template <typename T>
T* TOutputHandle<T>::Allocate() const
{
	void* Memory = AllocateUntyped(sizeof(T), alignof(T), [](void* DataItem) { static_cast<T*>(DataItem)->~T(); });
	return new (Memory) T();
}
