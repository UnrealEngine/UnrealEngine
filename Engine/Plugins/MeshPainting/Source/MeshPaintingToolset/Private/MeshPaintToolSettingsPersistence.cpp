// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintToolSettingsPersistence.h"

#include "Engine/Engine.h"
#include "InteractiveTool.h"
#include "UObject/Package.h"

TCHAR const* FMeshPaintToolSettingHelpers::GetCacheIdentifier()
{
	return TEXT("MeshPaint");
}

void FMeshPaintToolSettingHelpers::SavePropertiesForClassHierarchy(UInteractiveTool* InTool, UInteractiveToolPropertySet* InProperties)
{
	// Properties are saved in a cache on the class CDO. 
	// So we need to iterate the class structure and save for each class in the hierarchy.
	// That way classes that share a base class will both use the same cache for their shared properties.
	// Specifically we keep the same base class brush settings when switching between the different painting tools.
	const FString CacheIdentifier(GetCacheIdentifier());
	InProperties->SaveProperties(InTool, CacheIdentifier);

	UEngine::FCopyPropertiesForUnrelatedObjectsParams Params;
	Params.bOnlyHandleDirectSubObjects = true;

	UClass* Class = InProperties->GetClass();
	if (Class != UInteractiveToolPropertySet::StaticClass())
	{
		Class = Class->GetSuperClass();
		while (Class != UInteractiveToolPropertySet::StaticClass())
		{
			UInteractiveToolPropertySet* Properties = NewObject<UInteractiveToolPropertySet>(GetTransientPackage(), Class);
			UEngine::CopyPropertiesForUnrelatedObjects(InProperties, Properties, Params);
			Properties->SaveProperties(InTool, CacheIdentifier);
			Class = Class->GetSuperClass();
		}
	}
}

void FMeshPaintToolSettingHelpers::RestorePropertiesForClassHierarchy(UInteractiveTool* InTool, UInteractiveToolPropertySet* InProperties)
{
	// Restore from leaf class down the hierarchy, with each base class overriding what was written before.
	const FString CacheIdentifier(GetCacheIdentifier());
	InProperties->RestoreProperties(InTool, CacheIdentifier);

	UEngine::FCopyPropertiesForUnrelatedObjectsParams Params;
	Params.bOnlyHandleDirectSubObjects = true;

	UClass* Class = InProperties->GetClass();
	if (Class != UInteractiveToolPropertySet::StaticClass())
	{
		Class = Class->GetSuperClass();
		while (Class != UInteractiveToolPropertySet::StaticClass())
		{
			UInteractiveToolPropertySet* Properties = NewObject<UInteractiveToolPropertySet>(GetTransientPackage(), Class);
			Properties->RestoreProperties(InTool, CacheIdentifier);
			UEngine::CopyPropertiesForUnrelatedObjects(Properties, InProperties, Params);
			Class = Class->GetSuperClass();
		}
	}
}
