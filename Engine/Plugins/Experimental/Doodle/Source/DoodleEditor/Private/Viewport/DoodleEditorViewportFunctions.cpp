// Copyright Epic Games, Inc. All Rights Reserved.

#include "Viewport/DoodleEditorViewportFunctions.h"
#include "DoodleEditorModule.h"
#include "DoodleEditorViewportIntegration.h"
#include "Modules/ModuleManager.h"
#include "Widgets/SDoodleEditorCanvas.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

TSharedPtr<FEditorViewportIntegration> GetEditorViewportIntegration()
{
	const FEditorModule& EditorModule = FModuleManager::LoadModuleChecked<FEditorModule>(UE_MODULE_NAME);
	return EditorModule.GetEditorViewportIntegration();
}

TSharedPtr<SEditorCanvas> FindEditorCanvas(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<const FEditorViewportIntegration> EditorViewportIntegration = GetEditorViewportIntegration())
	{
		return EditorViewportIntegration->FindCanvas(InEditorViewport);
	}
	return nullptr;
}

} // Anonymous namespace
} // Private

void OpenViewportCanvas(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<FEditorViewportIntegration> EditorViewportIntegration = Private::GetEditorViewportIntegration())
	{
		EditorViewportIntegration->OpenCanvas(InEditorViewport);
	}
}

const FDoodleScene* FindViewportScene(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<const SEditorCanvas> EditorCanvas = Private::FindEditorCanvas(InEditorViewport))
	{
		return EditorCanvas->GetScene();
	}
	return nullptr;
}

void ModifyViewportScene(TSharedPtr<SEditorViewport> InEditorViewport, FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc, bool bInTransact)
{
	if (const TSharedPtr<SEditorCanvas> EditorCanvas = Private::FindEditorCanvas(InEditorViewport))
	{
		EditorCanvas->ModifyScene(InDescription, InFunc, bInTransact);
	}
}

} // UE::Doodle
