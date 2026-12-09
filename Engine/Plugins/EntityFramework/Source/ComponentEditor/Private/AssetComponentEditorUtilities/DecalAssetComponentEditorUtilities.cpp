// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetComponentEditorUtilities/DecalAssetComponentEditorUtilities.h"

#include "DecalEntityComponent.h"

FTopLevelAssetPath FDecalAssetComponentEditorUtilities::GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const
{
	const verse::decal_component* DecalComponent = Cast<verse::decal_component>(InComponent);

	return DecalComponent != nullptr ? FTopLevelAssetPath(DecalComponent->GetDecalAssetName().ToString()) : FTopLevelAssetPath();
}
