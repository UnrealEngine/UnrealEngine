// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

namespace UE::IoStore
{

/**
 * Shared UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider implementation for the file IoDispatcher backends to implementation
 * commond functionality for all backends.
 */
class FIoStoreDebugInfoProvider : public UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider
{
public:
	virtual FName GetProviderName() const override;
	virtual void GetActions(const FString& TargetId, TArray<UE::IoDispatcherDebug::FActionInfo>& OutActions) const override;
	virtual void ExecuteAction(
		FName ActionName,
		const FString& TargetId,
		TConstArrayView<TPair<FString, FString>> Params,
		TUniqueFunction<void(UE::IoDispatcherDebug::FActionResult&&)>&& OnComplete) override;

protected:
	FIoStoreDebugInfoProvider() = default;
	~FIoStoreDebugInfoProvider() = default;

	void RegisterDebugInfoProvider();
	void UnregisterDebugInfoProvider();
};

} // namespace UE::IoStore

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
