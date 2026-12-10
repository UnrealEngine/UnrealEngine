// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialInterfaceEditorOnlyData.h"

#include "MaterialCachedData.h"
#include "Materials/MaterialInterface.h"
#include "UObject/PropertyPortFlags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialInterfaceEditorOnlyData)

UMaterialInterfaceEditorOnlyData::UMaterialInterfaceEditorOnlyData()
{
}

UMaterialInterfaceEditorOnlyData::UMaterialInterfaceEditorOnlyData(FVTableHelper& Helper)
	: Super(Helper)
{
}

UMaterialInterfaceEditorOnlyData::~UMaterialInterfaceEditorOnlyData()
{
}

void UMaterialInterfaceEditorOnlyData::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	bool bSavedCachedExpressionData = false;
	if ((Ar.IsCooking() || (FPlatformProperties::RequiresCookedData() && Ar.IsSaving() && (Ar.GetPortFlags() & PPF_Duplicate))) && (bool)CachedExpressionData)
	{
		bSavedCachedExpressionData = true;
	}

	Ar << bSavedCachedExpressionData;

	if (bSavedCachedExpressionData)
	{
		// if we do not have our CachedExpressionData set at this point,
		// it means this object's name doesn't match the default created object name and we need to fix our pointer into the material interface
		if (CachedExpressionData == nullptr)
		{
#if WITH_EDITORONLY_DATA
			UMaterialInterface* Owner = Cast<UMaterialInterface>(GetOuter());
			Owner->EditorOnlyData = this;
			CachedExpressionData = Owner->CachedExpressionData->EditorOnlyData;
#endif
		}

		check(CachedExpressionData);
		UScriptStruct* Struct = FMaterialCachedExpressionEditorOnlyData::StaticStruct();
		Struct->SerializeTaggedProperties(Ar, (uint8*)CachedExpressionData.Get(), Struct, nullptr);
		bLoadedCachedExpressionData = true;
	}
}
