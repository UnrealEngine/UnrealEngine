// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialCache/MaterialCacheSceneFieldTree.h"
#include "MaterialCache/MaterialCacheField.h"

void FMaterialCacheSceneFieldOctreeSemantics::SetElementId(FOctree& Octree, const FMaterialCacheSceneFieldElement& Element, FOctreeElementId2 Id)
{
	Octree.ElementIds.Add(Element.Guid, Id);
}

void FMaterialCacheSceneFieldTree::Register(const TSharedPtr<const FMaterialCacheFieldData>& Field)
{
	if (!Field.IsValid() || Octree.ElementIds.Contains(Field->Guid))
	{
		return;
	}

	FMaterialCacheSceneFieldElement Element;
	Element.Field  = Field;
	Element.Guid   = Field->Guid;
	Element.Bounds = FBoxSphereBounds(GetMaterialCacheFieldWorldBounds(*Field));

	Octree.AddElement(Element);
}

void FMaterialCacheSceneFieldTree::Unregister(const TSharedPtr<const FMaterialCacheFieldData>& Field)
{
	if (!Field.IsValid())
	{
		return;
	}

	const FOctreeElementId2* Id = Octree.ElementIds.Find(Field->Guid);
	if (!Id)
	{
		return;
	}

	const FOctreeElementId2 Removed = *Id;
	Octree.ElementIds.Remove(Field->Guid);
	Octree.RemoveElement(Removed);
}

TSharedPtr<const FMaterialCacheFieldData> FMaterialCacheSceneFieldTree::FindBestField(const FBoxSphereBounds& Bounds) const
{
	const FBox QueryBox = Bounds.GetBox();

	TSharedPtr<const FMaterialCacheFieldData> Best;
	double BestOverlap = 0.0;

	Octree.FindElementsWithBoundsTest(FBoxCenterAndExtent(Bounds), [&QueryBox, &Best, &BestOverlap](const FMaterialCacheSceneFieldElement& Element)
	{
		const FBox Overlap = QueryBox.Overlap(Element.Bounds.GetBox());
		if (!Overlap.IsValid)
		{
			return;
		}

		const double Volume = Overlap.GetVolume();
		if (Volume > BestOverlap)
		{
			BestOverlap = Volume;
			Best        = Element.Field;
		}
	});

	return Best;
}
