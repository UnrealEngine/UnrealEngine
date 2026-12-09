// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
