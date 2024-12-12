// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorFrameworkModule.h"

#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"

namespace UE::Editor::Private
{
	static TAutoConsoleVariable<bool> EditorUseForwardRightUpDisplayNames(
		TEXT("Editor.UseForwardRightUpDisplayNames"),
		false,
		TEXT("When true, the editor uses (Forward, Right, Up) nomenclature for coordinate axes"),
		ECVF_ReadOnly
	);
}

void FEditorFrameworkModule::StartupModule()
{
}

void FEditorFrameworkModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FEditorFrameworkModule, EditorFramework);
