// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFAnimNodeEditorModule.h"

#include "Modules/ModuleManager.h"
#include "IAnimNextEditorModule.h"
#include "IWorkspaceEditorModule.h"
#include "IWorkspaceEditor.h"

#define LOCTEXT_NAMESPACE "UAFAnimNodeEditorModule"

namespace UE::UAF::AnimNodeEditor
{

void FModule::StartupModule()
{

}

void FModule::ShutdownModule()
{

}
	
}

IMPLEMENT_MODULE(UE::UAF::AnimNodeEditor::FModule, UAFAnimNodeEditor);

#undef LOCTEXT_NAMESPACE
