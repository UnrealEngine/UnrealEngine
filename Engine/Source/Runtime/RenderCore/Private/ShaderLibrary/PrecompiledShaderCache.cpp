// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrecompiledShaderCache.h"

#include <atomic>

const TCHAR* LexToString(EPrecompiledShaderCacheStatus Status)
{
	switch (Status)
	{
	case EPrecompiledShaderCacheStatus::Ready:
		return TEXT("Ready");
	case EPrecompiledShaderCacheStatus::NotPublished:
		return TEXT("NotPublished");
	case EPrecompiledShaderCacheStatus::Incompatible:
		return TEXT("Incompatible");
	case EPrecompiledShaderCacheStatus::Disabled:
		return TEXT("Disabled");
	case EPrecompiledShaderCacheStatus::Failed:
		return TEXT("Failed");
	}
	return TEXT("Unknown");
}

namespace UE::PrecompiledShaderCache
{
	static std::atomic<IPrecompiledShaderCacheProvider*> GProvider = nullptr;

	void SetProvider(IPrecompiledShaderCacheProvider* InProvider)
	{
		GProvider.store(InProvider, std::memory_order_release);
	}

	IPrecompiledShaderCacheProvider* GetProvider()
	{
		return GProvider.load(std::memory_order_acquire);
	}
}
