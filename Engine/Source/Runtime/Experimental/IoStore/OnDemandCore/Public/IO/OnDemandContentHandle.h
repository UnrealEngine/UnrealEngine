// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/DelegateInstancesImplFwd.h"
#include "Templates/SharedPointer.h"
#include "Containers/SharedString.h"
#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "Misc/UEOps.h"
#include "HAL/Platform.h"

#define UE_API IOSTOREONDEMANDCORE_API

namespace UE::IoStore
{
using FSharedInternalContentHandle			= TSharedPtr<class FOnDemandInternalContentHandle, ESPMode::ThreadSafe>;

/**
 * Keeps referenced data pinned in the cache until released.
 */
class FOnDemandContentHandle
{
public:
	/** Creates a new invalid content handle. */ 
	FOnDemandContentHandle() = default;
	/** Destroy the handle and release any referenced content. */ 
	~FOnDemandContentHandle() = default;

	FOnDemandContentHandle(const FOnDemandContentHandle& Other) = default;
	FOnDemandContentHandle(FOnDemandContentHandle&& Other) = default;

	FOnDemandContentHandle& operator=(const FOnDemandContentHandle& Other) = default;
	FOnDemandContentHandle& operator=(FOnDemandContentHandle&& Other) = default;

	/** Destroy the handle and release any referenced content. */ 
	void Reset() { Handle.Reset(); }
	/** Returns whether the handle is valid. */
	bool IsValid() const { return Handle.IsValid(); }
	/** Create a new content handle .*/
	UE_API static FOnDemandContentHandle Create();
	/** Create a new content handle with a debug name. */
	UE_API static FOnDemandContentHandle Create(FSharedString DebugName);
	/** Create a new content handle with a debug name. */
	UE_API static FOnDemandContentHandle Create(FStringView DebugName);
	/** Returns a string representing the content handle. */
	UE_API friend FString LexToString(const FOnDemandContentHandle& Handle);

	bool operator==(FOnDemandContentHandle& Other) const
	{
		return Handle == Other.Handle;
	}

private:
	friend class FOnDemandIoStore;
	friend class FOnDemandContentInstaller;
	FSharedInternalContentHandle Handle;
};
}

#undef UE_API
