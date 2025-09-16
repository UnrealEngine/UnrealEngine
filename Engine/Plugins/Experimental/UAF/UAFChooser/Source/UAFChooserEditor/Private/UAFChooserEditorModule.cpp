// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFChooserEditorModule.h"
#include "Modules/ModuleManager.h"
#include "UAFGraphChooserWidget.h"

#define LOCTEXT_NAMESPACE "UAFChooserEditorModule"

namespace UE::UAFChooserEditor
{
	
void FModule::StartupModule()
{
	RegisterChooserWidgets();
}

void FModule::ShutdownModule()
{
}
	
}

IMPLEMENT_MODULE(UE::UAFChooserEditor::FModule, UAFChooserEditor);

#undef LOCTEXT_NAMESPACE
