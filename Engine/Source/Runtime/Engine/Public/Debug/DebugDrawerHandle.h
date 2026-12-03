// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/IDelegateInstance.h"

/** Identifies a registration with UDebugDrawService. Invalid when default constructed or when registration failed. */
class FDebugDrawerHandle
{
public:
	FDebugDrawerHandle() = default;

	UE_DEPRECATED(6.0, "UDebugDrawService::Register now returns an FDebugDrawerHandle; store it as one instead of as an FDelegateHandle.")
	FDebugDrawerHandle(FDelegateHandle InHandle)
		: Handle(InHandle)
	{
	}

	UE_DEPRECATED(6.0, "UDebugDrawService::Register now returns an FDebugDrawerHandle; store it as one instead of as an FDelegateHandle.")
	operator FDelegateHandle() const
	{
		return Handle;
	}

	bool IsValid() const
	{
		return Handle.IsValid();
	}

	void Reset()
	{
		Handle.Reset();
	}

	friend bool operator==(const FDebugDrawerHandle& Lhs, const FDebugDrawerHandle& Rhs)
	{
		return Lhs.Handle == Rhs.Handle;
	}

	friend bool operator!=(const FDebugDrawerHandle& Lhs, const FDebugDrawerHandle& Rhs)
	{
		return Lhs.Handle != Rhs.Handle;
	}

	friend uint32 GetTypeHash(const FDebugDrawerHandle& InHandle)
	{
		return GetTypeHash(InHandle.Handle);
	}

private:
	friend class UDebugDrawService;

	FDelegateHandle Handle;
};
