// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVMaterialHelpers.h"
#include "Materials/MaterialInterface.h"

UMaterialInstanceDynamic* PV::Materials::CreateDefaultTranslucentMaterial(UObject* InOuter, const float InOpacity)
{
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/ProceduralVegetationEditor/Materials/ColliderTrimOutsideMaterial.ColliderTrimOutsideMaterial"));
	UMaterialInstanceDynamic* MatInstance = nullptr;
	
	if (Material != nullptr)
	{
		MatInstance = UMaterialInstanceDynamic::Create(Material, InOuter);
		if (MatInstance != nullptr)
		{
			MatInstance->SetScalarParameterValue(TEXT("Opacity"), InOpacity);
		}
	}
	return MatInstance;
}
