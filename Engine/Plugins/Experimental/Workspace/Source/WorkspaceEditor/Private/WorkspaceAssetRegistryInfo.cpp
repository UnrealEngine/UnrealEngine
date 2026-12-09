// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WorkspaceAssetRegistryInfo.h"

#include "UObject/SoftObjectPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WorkspaceAssetRegistryInfo)

FWorkspaceOutlinerItemExport& FWorkspaceOutlinerItemExport::GetResolvedExport()
{
	if (HasData() && Data.GetScriptStruct() == FWorkspaceOutlinerAssetReferenceItemData::StaticStruct())
	{
		return Data.GetMutable<FWorkspaceOutlinerAssetReferenceItemData>().ReferredExport;
	}

	return *this;
}

const FWorkspaceOutlinerItemExport& FWorkspaceOutlinerItemExport::GetResolvedExport() const
{
	if (HasData() && Data.GetScriptStruct() == FWorkspaceOutlinerAssetReferenceItemData::StaticStruct())
	{
		return Data.Get<FWorkspaceOutlinerAssetReferenceItemData>().ReferredExport;
	}

	return *this;
}

bool FWorkspaceOutlinerItemExport::RemapAssetPath(const FSoftObjectPath& InOldAssetPath, const FSoftObjectPath& InNewAssetPath)
{
	const FString FullPathBefore = GetFullPath();
	for (int32 SegmentIndex = 0; SegmentIndex < Path.PathSegments.Num(); ++SegmentIndex)
	{
		const FSoftObjectPath SegmentPath(Path.PathSegments[SegmentIndex].ToString());
		if (SegmentPath.IsValid() && SegmentPath.GetAssetPath() == InOldAssetPath.GetAssetPath())
		{
			Path.PathSegments[SegmentIndex] = *FSoftObjectPath(InNewAssetPath.GetAssetPath(), SegmentPath.GetSubPathUtf8String()).ToString();

			// Only the root document identifier repeats the asset name; a deeper identifier is a name of its own
			if (SegmentIndex == 0 && Path.PathSegments.IsValidIndex(1) && Path.PathSegments[1] == InOldAssetPath.GetAssetFName())
			{
				Path.PathSegments[1] = InNewAssetPath.GetAssetFName();
			}
		}
	}

	// Soft paths inside the item data, such as a referred object, follow through the same archive the state uses
	if (Data.IsValid())
	{
		FSoftObjectPathFixupArchive FixupArchive(InOldAssetPath.GetAssetPathString(), InNewAssetPath.GetAssetPathString());
		Data.Serialize(FixupArchive);
	}

	bool bChanged = !GetFullPath().Equals(FullPathBefore, ESearchCase::CaseSensitive);
	if (FWorkspaceOutlinerAssetReferenceItemData* ReferenceData = Data.GetMutablePtr<FWorkspaceOutlinerAssetReferenceItemData>())
	{
		bChanged |= ReferenceData->ReferredExport.RemapAssetPath(InOldAssetPath, InNewAssetPath);
	}

	return bChanged;
}

bool FWorkspaceOutlinerItemExport::ResolvesAllAssetPaths() const
{
	for (const FName& Segment : Path.PathSegments)
	{
		const FSoftObjectPath SegmentPath(Segment.ToString());
		if (SegmentPath.IsValid() && SegmentPath.ResolveObject() == nullptr && SegmentPath.TryLoad() == nullptr)
		{
			return false;
		}
	}

	return true;
}
