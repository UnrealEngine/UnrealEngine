// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFChooserEditorModule.h"
#include "Modules/ModuleManager.h"
#include "UAFGraphChooserWidget.h"
#include "UAFVariableMenus.h"

#define LOCTEXT_NAMESPACE "UAFChooserEditorModule"

namespace UE::UAFChooserEditor
{
	
void FModule::StartupModule()
{
	RegisterChooserWidgets();
	RegisterVariableMenus();
}

void FModule::ShutdownModule()
{
}
	
}

IMPLEMENT_MODULE(UE::UAFChooserEditor::FModule, UAFChooserEditor);

#undef LOCTEXT_NAMESPACE
