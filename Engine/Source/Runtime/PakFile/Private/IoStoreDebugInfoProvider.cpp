// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreDebugInfoProvider.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Features/IModularFeatures.h"

namespace UE::IoStore
{

FName FIoStoreDebugInfoProvider::GetProviderName() const
{
	return FName("IoStore");
}

void FIoStoreDebugInfoProvider::GetActions(const FString& TargetId, TArray<UE::IoDispatcherDebug::FActionInfo>& OutActions) const
{
}

void FIoStoreDebugInfoProvider::ExecuteAction(
	FName ActionName,
	const FString& TargetId,
	TConstArrayView<TPair<FString, FString>> Params,
	TUniqueFunction<void(UE::IoDispatcherDebug::FActionResult&&)>&& OnComplete)
{
	UE::IoDispatcherDebug::FActionResult Result;
	Result.Message = FString::Printf(TEXT("IoStore does not support action '%s'"), *ActionName.ToString());
	OnComplete(MoveTemp(Result));
}

void FIoStoreDebugInfoProvider::RegisterDebugInfoProvider()
{
	IModularFeatures::Get().RegisterModularFeature(UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider::FeatureName, this);
}

void FIoStoreDebugInfoProvider::UnregisterDebugInfoProvider()
{
	IModularFeatures::Get().UnregisterModularFeature(UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider::FeatureName, this);
}

} // namespace UE::IoStore

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
