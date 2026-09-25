// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetComponentEditorUtilities/DecalAssetComponentEditorUtilities.h"

#include "DecalEntityComponent.h"

FTopLevelAssetPath FDecalAssetComponentEditorUtilities::GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const
{
	const verse::decal_component* DecalComponent = Cast<verse::decal_component>(InComponent);

	return DecalComponent != nullptr ? FTopLevelAssetPath(DecalComponent->GetDecalAssetName().ToString()) : FTopLevelAssetPath();
}
