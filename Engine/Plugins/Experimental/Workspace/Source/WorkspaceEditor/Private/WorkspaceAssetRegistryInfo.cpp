// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorkspaceAssetRegistryInfo.h"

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

void FWorkspaceOutlinerItemExport::RemapAssetPath(const FSoftObjectPath& InOldAssetPath, const FSoftObjectPath& InNewAssetPath)
{
	for (int32 SegmentIndex = 0; SegmentIndex < Path.PathSegments.Num(); ++SegmentIndex)
	{
		const FSoftObjectPath SegmentPath(Path.PathSegments[SegmentIndex].ToString());
		if (SegmentPath.IsValid() && SegmentPath.GetAssetPath() == InOldAssetPath.GetAssetPath())
		{
			Path.PathSegments[SegmentIndex] = *FSoftObjectPath(InNewAssetPath.GetAssetPath(), SegmentPath.GetSubPathUtf8String()).ToString();

			// A root document identifier repeats the asset name, so it follows the rename
			const int32 IdentifierIndex = SegmentIndex + 1;
			if (Path.PathSegments.IsValidIndex(IdentifierIndex) && Path.PathSegments[IdentifierIndex] == InOldAssetPath.GetAssetFName())
			{
				Path.PathSegments[IdentifierIndex] = InNewAssetPath.GetAssetFName();
			}
		}
	}

	if (FWorkspaceOutlinerAssetReferenceItemData* ReferenceData = Data.GetMutablePtr<FWorkspaceOutlinerAssetReferenceItemData>())
	{
		if (ReferenceData->ReferredObjectPath.GetAssetPath() == InOldAssetPath.GetAssetPath())
		{
			ReferenceData->ReferredObjectPath = FSoftObjectPath(InNewAssetPath.GetAssetPath(), ReferenceData->ReferredObjectPath.GetSubPathUtf8String());
		}
		ReferenceData->ReferredExport.RemapAssetPath(InOldAssetPath, InNewAssetPath);
	}
}
