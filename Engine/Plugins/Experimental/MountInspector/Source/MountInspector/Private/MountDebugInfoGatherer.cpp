// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MountDebugInfoGatherer.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Features/IModularFeatures.h"

void FMountDebugInfoGatherer::Gather()
{
	using namespace UE::IoDispatcherDebug;

	/** Held for the whole gather so a provider can't unregister and be destroyed while it is being asked for its report. */
	IModularFeatures::FScopedLockModularFeatureList ScopedLock;
	TArray<IIoDispatcherDebugInfoProvider*> Providers = IModularFeatures::Get().GetModularFeatureImplementations<IIoDispatcherDebugInfoProvider>(IIoDispatcherDebugInfoProvider::FeatureName);

	Reports.Reset(Providers.Num());
	for (IIoDispatcherDebugInfoProvider* Provider : Providers)
	{
		FProviderReport& NewReport = Reports.AddDefaulted_GetRef();
		NewReport.ProviderName = Provider->GetProviderName();

		FMountInfoBuilder Builder(NewReport.MountInfo);
		Provider->GatherMountInfo(Builder);
	}
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
