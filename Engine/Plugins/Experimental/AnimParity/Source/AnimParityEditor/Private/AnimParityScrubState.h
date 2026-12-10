// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "UObject/NameTypes.h"

namespace UE::AnimParity::Editor
{

/** Bones pinned from a comparison's bone table, each shown as its own track. */
struct FPinnedBones
{
	TArray<int32> Bones;
	TArray<FName> Names;

	/** Changes whenever a bone is pinned or unpinned, so the comparison track knows to rebuild its children. */
	uint32 Version = 0;

	bool IsPinned(int32 InBoneIndex) const
	{
		return Bones.Contains(InBoneIndex);
	}

	void Toggle(int32 InBoneIndex, FName InBoneName)
	{
		const int32 ExistingIndex = Bones.Find(InBoneIndex);
		if (ExistingIndex == INDEX_NONE)
		{
			Bones.Add(InBoneIndex);
			Names.Add(InBoneName);
		}
		else
		{
			Bones.RemoveAt(ExistingIndex);
			Names.RemoveAt(ExistingIndex);
		}
		++Version;
	}
};

/** What the Rewind Debugger tracks and the scrub drawing show. The setup tab and the bone table write it; the editor module owns it. */
struct FAnimParityScrubState
{
	/** Keyed by comparison subject. */
	TMap<uint64, FPinnedBones> PinnedBones;

	bool bShowCandidateGhost = true;
	bool bShowRoots = true;

	/** The bone selected in the bone table. Zero subject when none is selected. */
	uint64 SelectedSubjectId = 0;
	int32 SelectedBone = INDEX_NONE;

	/** Draws every bone the table's filters leave in. When false, draws the selected bone and its parents. */
	bool bDrawWholeSkeleton = false;

	/** The bones the table's filters leave in, set while a filter is active. */
	uint64 FilterSubjectId = 0;
	bool bFilterActive = false;
	TArray<int32> FilteredBones;

	/** Changes whenever the drawing settings do, so the drawing knows to rebuild. */
	uint32 Version = 0;
};

} // namespace UE::AnimParity::Editor
