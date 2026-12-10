// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Templates/Function.h"

class FIoChunkId;

class IIoDebugCommands
{
public:
	using FGetChunkIds = TFunction<void(TArray<FIoChunkId>&)>;

	virtual			~IIoDebugCommands() = default;
	virtual void	RegisterIoStore(const TCHAR* Name, FGetChunkIds&& GetChunkIds) = 0;
	virtual void	UnregisterIoStore(const TCHAR* Name) = 0;

#if !UE_BUILD_SHIPPING
	static CORE_API IIoDebugCommands& Get();
#endif //!UE_BUILD_SHIPPING
};
