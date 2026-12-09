// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationInsightsRuntimePrivate.h"

uint64 UE::Navigation::FNavigationInsightsTestAccess::GetAllocatedSize(const FNavigationDebugRecordQueue& Queue)
{
	uint64 Bytes = Queue.Records.GetAllocatedSize() + Queue.Dropped.GetAllocatedSize();
	for (const FNavigationDebugRecord& Record : Queue.Records)
	{
		Bytes += Record.Text.GetAllocatedSize() + Record.Polygon.Data.GetAllocatedSize()
			+ Record.Polygon.ViewerSource.DisplayName.GetAllocatedSize();
	}

	return Bytes;
}

int32 UE::Navigation::FNavigationInsightsTestAccess::GetDroppedOwnerCount(const FNavigationDebugRecordQueue& Queue)
{
	return Queue.Dropped.Num();
}
