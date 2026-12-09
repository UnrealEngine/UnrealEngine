// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "NiagaraMeshRendererProperties.h"
#include "Particles/Material/ParticleModuleMeshMaterial.h"

class FCascadeMeshMaterialConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleMeshMaterial::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeMeshMaterialConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		UParticleModuleMeshMaterial* Module = CastChecked<UParticleModuleMeshMaterial>(Args.CascadeModule);

		// Mesh material is only valid for a mesh renderer.
		UNiagaraMeshRendererProperties* MeshProps = Cast<UNiagaraMeshRendererProperties>(Args.EmitterContext->FindRenderer(TEXT("MeshRenderer")));
		if (MeshProps == nullptr)
		{
			return;
		}

		MeshProps->bOverrideMaterials = true;
		MeshProps->OverrideMaterials.Empty();
		for (UMaterialInterface* Material : Module->MeshMaterials)
		{
			FNiagaraMeshMaterialOverride Override;
			Override.ExplicitMat = Material;
			MeshProps->OverrideMaterials.Add(Override);
		}
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeMeshMaterialConverter()
{
	return MakeUnique<FCascadeMeshMaterialConverter>();
}
