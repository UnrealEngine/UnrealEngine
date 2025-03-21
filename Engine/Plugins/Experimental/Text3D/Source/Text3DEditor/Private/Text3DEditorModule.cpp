// Copyright Epic Games, Inc. All Rights Reserved.

#include "Text3DEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Styles/Text3DEditorStyle.h"

IMPLEMENT_MODULE(FText3DEditorModule, Text3DEditor)

void FText3DEditorModule::StartupModule()
{
	// Init style set
	FText3DEditorStyle::Get();
}
