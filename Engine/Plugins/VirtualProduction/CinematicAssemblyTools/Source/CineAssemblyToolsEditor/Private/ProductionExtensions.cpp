// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProductionExtensions.h"

#include "CineAssemblyToolsEditorModule.h"

DEFINE_LOG_CATEGORY_STATIC(LogProductionExtensions, Log, All)

void FProductionExtensions::RegisterProductionExtension(const UScriptStruct& DataScriptStruct)
{
	if (!DataScriptStruct.IsInBlueprint())
	{
		// We do not allow or support blueprint generated structs
		ProductionExtensions.Add(&DataScriptStruct);
	}
	else
	{
		UE_LOG(LogProductionExtensions, Warning, TEXT("Blueprint structs are not supported as Production Extended Data types."))
	}
}

void FProductionExtensions::UnregisterProductionExtension(const UScriptStruct& DataScriptStruct)
{
	ProductionExtensions.Remove(&DataScriptStruct);
}
