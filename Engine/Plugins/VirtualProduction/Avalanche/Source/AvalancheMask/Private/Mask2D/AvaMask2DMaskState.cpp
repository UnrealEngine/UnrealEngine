// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mask2D/AvaMask2DMaskState.h"
#include "AvaMaskSettings.h"
#include "AvaMaskUtilities.h"
#include "Materials/MaterialInstanceDynamic.h"

#if WITH_EDITOR
#include "Components/DMMaterialProperty.h"
#include "DMDefs.h"
#include "Material/DynamicMaterialInstance.h"
#include "Model/DynamicMaterialModelEditorOnlyData.h"
#endif

void FAvaMask2DMaskState::Apply(UMaterialInstanceDynamic* InMaterial) const
{
	if (!InMaterial)
	{
		return;
	}

	InMaterial->BlendMode = UE::AvaMask::Internal::GetTargetBlendMode(MaterialParameters.BlendMode, InMaterial->BlendMode);

#if WITH_EDITOR
	if (UDynamicMaterialInstance* MaterialDesigner = Cast<UDynamicMaterialInstance>(InMaterial))
	{
		UE::AvaMask::Internal::SetOutputProcessor(MaterialDesigner, OutputProcessor, InMaterial->BlendMode);
	}
#endif

	MaterialParameters.ApplyToMID(InMaterial);
}

void FAvaMask2DMaskState::Store(UMaterialInstanceDynamic* InMaterial)
{
	if (!InMaterial)
	{
		return;
	}

	MaterialParameters.StoreFromMaterial(InMaterial);

#if WITH_EDITOR
	if (UDynamicMaterialInstance* MaterialDesigner = Cast<UDynamicMaterialInstance>(InMaterial))
	{
		OutputProcessor = UE::AvaMask::Internal::GetOutputProcessor(MaterialDesigner, InMaterial->BlendMode);
	}
#endif
}

FAvaMask2DMaterialState::FAvaMask2DMaterialState(UMaterialInstanceDynamic* InMaterial)
	: MaterialWeak(InMaterial)
{
	MaskState.Store(InMaterial);
}

bool FAvaMask2DMaterialState::operator==(const UMaterialInstanceDynamic* InMaterial) const
{
	return MaterialWeak == InMaterial;
}

void FAvaMask2DMaterialState::Apply() const
{
	if (UMaterialInstanceDynamic* Material = MaterialWeak.Get())
	{
		MaskState.Apply(Material);
	}
}

void FAvaMask2DMaterialState::Store()
{
	if (UMaterialInstanceDynamic* Material = MaterialWeak.Get())
	{
		MaskState.Store(Material);
	}
}

bool FAvaMask2DMaterialState::IsDependentOf(UMaterialInterface* InMaterial) const
{
	UMaterialInstanceDynamic* const Material = MaterialWeak.Get();
	return Material && Material->IsDependent(InMaterial);
}
