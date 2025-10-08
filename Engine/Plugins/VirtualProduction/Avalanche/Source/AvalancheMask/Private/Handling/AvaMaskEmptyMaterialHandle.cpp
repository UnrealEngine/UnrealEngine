// Copyright Epic Games, Inc. All Rights Reserved.

#include "Handling/AvaMaskEmptyMaterialHandle.h"

#include "AvaMaskMaterialInstanceHandle.h"
#include "AvaMaskMaterialReference.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

FAvaMaskEmptyMaterialHandle::FAvaMaskEmptyMaterialHandle()
	: FAvaMaterialInstanceHandle(nullptr)
{
}

const EBlendMode FAvaMaskEmptyMaterialHandle::GetBlendMode()
{
	if (const UMaterialInterface* Material = GetMaterial())
	{
		return Material->GetBlendMode();
	}

	return EBlendMode::BLEND_Translucent;
}

void FAvaMaskEmptyMaterialHandle::SetBlendMode(const EBlendMode InBlendMode)
{
	const EBlendMode TargetBlendMode = UE::AvaMask::Internal::GetTargetBlendMode(GetBlendMode(), InBlendMode);
	if (UMaterialInstanceDynamic* MaterialInstance = GetMaterialInstance())
	{
		MaterialInstance->BasePropertyOverrides.bOverride_BlendMode = true;
		MaterialInstance->BasePropertyOverrides.BlendMode = TargetBlendMode;
		MaterialInstance->BlendMode = TargetBlendMode;
#if WITH_EDITOR
		MaterialInstance->UpdateCachedData();
#endif
	}
}

void FAvaMaskEmptyMaterialHandle::SetChildMaterial(UMaterialInstanceDynamic* InChildMaterial)
{
	// do nothing
}

bool FAvaMaskEmptyMaterialHandle::SaveOriginalState(const FStructView& InHandleData)
{
	// do nothing
	return true;
}

bool FAvaMaskEmptyMaterialHandle::ApplyOriginalState(const FStructView& InHandleData, TUniqueFunction<void(UMaterialInterface*)>&& InMaterialSetter)
{
	InMaterialSetter(nullptr);
	return true;
}

bool FAvaMaskEmptyMaterialHandle::ApplyModifiedState(const FAvaMask2DSubjectParameters& InModifiedParameters, const FStructView& InHandleData,
	TUniqueFunction<void(UMaterialInterface*)>&& InMaterialSetter)
{
	if (UMaterialInterface* MaterialInstance = GetOrCreateMaterialInstance())
	{
		SetBlendMode(InModifiedParameters.MaterialParameters.BlendMode);
		SetMaskParameters(
			InModifiedParameters.MaterialParameters.Texture
			, InModifiedParameters.MaterialParameters.BaseOpacity
			, InModifiedParameters.MaterialParameters.Channel
			, InModifiedParameters.MaterialParameters.bInvert
		);
		InMaterialSetter(MaterialInstance);
	}

	return true;
}

FString FAvaMaskEmptyMaterialHandle::GetMaterialName()
{
	return FAvaMaterialInstanceHandle::GetMaterialName();
}

UMaterialInterface* FAvaMaskEmptyMaterialHandle::GetMaterial()
{
	return FAvaMaterialInstanceHandle::GetMaterial();
}

void FAvaMaskEmptyMaterialHandle::CopyParametersFrom(UMaterialInstance* InSourceMaterial)
{
	FAvaMaterialInstanceHandle::CopyParametersFrom(InSourceMaterial);
}

void FAvaMaskEmptyMaterialHandle::SetParentMaterial(UMaterialInterface* InMaterial)
{
	// do nothing
}

UMaterialInterface* FAvaMaskEmptyMaterialHandle::GetParentMaterial()
{
	return nullptr;
}

bool FAvaMaskEmptyMaterialHandle::IsValid() const
{
	return true;
}

bool FAvaMaskEmptyMaterialHandle::IsSupported(const FAvaMaskMaterialReference& InInstance, FName InTag)
{
	return InTag == UE::AvaMask::Internal::HandleTag && InInstance.GetObject() == nullptr;
}

UMaterialInstanceDynamic* FAvaMaskEmptyMaterialHandle::GetMaterialInstance()
{
	return FAvaMaterialInstanceHandle::GetMaterialInstance();
}

UMaterialInstanceDynamic* FAvaMaskEmptyMaterialHandle::GetOrCreateMaterialInstance()
{
	if (UMaterialInstanceDynamic* MaterialInstance = GetMaterialInstance())
	{
		return MaterialInstance;
	}

	UMaterialInstanceDynamic* MaterialInstance = nullptr;
	if (UMaterial* DefaultMaskMaterial = LoadObject<UMaterial>(nullptr, TEXT("/Script/Engine.Material'/Avalanche/MaskResources/M_AvalancheMaskDefaultTranslucent.M_AvalancheMaskDefaultTranslucent'")))
	{
		UObject* Outer = GetTransientPackage();
		MaterialInstance = UMaterialInstanceDynamic::Create(DefaultMaskMaterial, Outer);
		WeakMaterialInstance = MaterialInstance;
	}

	return MaterialInstance;
}
