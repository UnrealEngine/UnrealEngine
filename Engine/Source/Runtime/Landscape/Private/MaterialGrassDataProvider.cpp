// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialGrassDataProvider.h"

#include "Features/IModularFeatures.h"
#include "LandscapeGrassType.h"
#include "MaterialCachedData.h"
#include "Templates/UniquePtr.h"

#if WITH_EDITOR
#include "Materials/MaterialExpressionLandscapeGrassOutput.h"
#endif

namespace UE::Landscape::Private
{
	/**
	 * Landscape-side implementation of the Engine-defined IMaterialGrassDataProvider modular feature.
	 * Lets Engine's material cached-data builder populate landscape grass-type data without the Engine
	 * module referencing the Landscape-owned ULandscapeGrassType / UMaterialExpressionLandscapeGrassOutput.
	 */
	class FMaterialGrassDataProvider : public IMaterialGrassDataProvider
	{
	public:
#if WITH_EDITOR
		virtual void GatherGrassTypes(const UMaterialExpression* Expression, FMaterialCachedExpressionData& OutData) const override
		{
			if (const UMaterialExpressionLandscapeGrassOutput* GrassOutput = Cast<UMaterialExpressionLandscapeGrassOutput>(Expression))
			{
				for (const FGrassInput& Input : GrassOutput->GrassTypes)
				{
					OutData.NamedGrassTypes.Add(Input.Name, Input.GrassType);
				}
			}
		}
#endif

		virtual void MigrateDeprecatedGrassTypes(FMaterialCachedExpressionData& OutData) const override
		{
#if WITH_EDITORONLY_DATA
			// This situation should only happen when loading cooked data that doesn't have the new, named, grass types yet.
			check(OutData.NamedGrassTypes.IsEmpty());
			for (const TObjectPtr<UObject>& GrassTypeObject : OutData.GrassTypes_DEPRECATED)
			{
				if (ULandscapeGrassType* GrassType = Cast<ULandscapeGrassType>(GrassTypeObject))
				{
					// Just use the grass type's fallback name as a fallback:
					OutData.NamedGrassTypes.Add(GrassType->GetGrassNameFallback(), GrassType);
				}
			}
			// Note: GrassTypes_DEPRECATED is emptied by the caller (FMaterialCachedExpressionData::PostSerialize)
			// unconditionally, so the deprecated references are always released even if this provider is absent.
#endif // WITH_EDITORONLY_DATA
		}
	};

	static TUniquePtr<FMaterialGrassDataProvider> GMaterialGrassDataProvider;
}

void RegisterMaterialGrassDataProvider()
{
	using namespace UE::Landscape::Private;
	if (!GMaterialGrassDataProvider)
	{
		GMaterialGrassDataProvider = MakeUnique<FMaterialGrassDataProvider>();
		IModularFeatures::Get().RegisterModularFeature(IMaterialGrassDataProvider::FeatureName, GMaterialGrassDataProvider.Get());
	}
}

void UnregisterMaterialGrassDataProvider()
{
	using namespace UE::Landscape::Private;
	if (GMaterialGrassDataProvider)
	{
		IModularFeatures::Get().UnregisterModularFeature(IMaterialGrassDataProvider::FeatureName, GMaterialGrassDataProvider.Get());
		GMaterialGrassDataProvider.Reset();
	}
}
