// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

uint64 UE::Navigation::FNavigationInsightsTestAccess::GetAllocatedSize(const FNavMeshDirtyStats& Stats)
{
	const auto GetBoxBytes = [](const TArray<FNavMeshDirtyDebugBox>& Boxes)
	{
		uint64 Bytes = Boxes.GetAllocatedSize();
		for (const FNavMeshDirtyDebugBox& Box : Boxes)
		{
			Bytes += Box.SourceName.GetAllocatedSize() + Box.SourcePath.GetAllocatedSize()
				+ Box.MarkedTiles.GetAllocatedSize() + Box.RecordingMarkedTiles.GetAllocatedSize();
		}

		return Bytes;
	};
	uint64 Bytes = Stats.Sources.GetAllocatedSize() + Stats.SourceIds.GetAllocatedSize()
		+ GetBoxBytes(Stats.RecentDirtyEvents) + GetBoxBytes(Stats.RecentCompletedTiles);
	for (const TPair<FNavMeshDirtyStats::FSourceKey, FNavMeshDirtyStats::FSourceHistory>& Source : Stats.Sources)
	{
		Bytes += Source.Value.Name.GetAllocatedSize()
			+ Source.Value.SourcePath.GetAllocatedSize();
	}
	return Bytes;
}
