// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IO/IoDispatcherDebugInfo.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "UObject/NameTypes.h"

/** Collects a UE::IoDispatcherDebug::FMountInfoSummary from every registered UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider. Game thread only. */
class FMountDebugInfoGatherer
{
public:
	struct FProviderReport
	{
		FName ProviderName;
		UE::IoDispatcherDebug::FMountInfoSummary MountInfo;
	};

	/** Replaces the previous reports with a fresh one from every registered provider. */
	void Gather();

	TConstArrayView<FProviderReport> GetReports() const
	{
		return Reports;
	}

private:
	TArray<FProviderReport> Reports;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
