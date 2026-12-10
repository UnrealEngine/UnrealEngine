// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Decal/MassEngineDecalUtils.h"

#include "Decal/MassEngineDecalFragments.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"

namespace UE::MassEngine::Decal
{

UMaterialInterface* ResolveDecalMaterial(const FMassDecalFragment& DecalFragment)
{
	if (UMaterialInterface* AuthoredMaterial = DecalFragment.DecalMaterial)
	{
		if (const UMaterial* BaseMaterial = AuthoredMaterial->GetMaterial())
		{
			if (BaseMaterial->MaterialDomain == MD_DeferredDecal)
			{
				return AuthoredMaterial;
			}
		}
	}
	return Cast<UMaterialInterface>(UMaterial::GetDefaultMaterial(MD_DeferredDecal));
}

FTransform MakeTransformIncludingDecalSize(const FTransform& EntityTransform, const FVector& DecalSize)
{
	FTransform Result = EntityTransform;
	Result.SetScale3D(Result.GetScale3D() * DecalSize);
	return Result;
}

FBoxSphereBounds CalcDecalBounds(const FTransform& EntityTransform, const FVector& DecalSize)
{
	return FBoxSphereBounds(FVector::ZeroVector, DecalSize, DecalSize.Size()).TransformBy(EntityTransform);
}

} // namespace UE::MassEngine::Decal
