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

TSharedPtr<SEditorCanvas> OpenViewportCanvas(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<FEditorViewportIntegration> EditorViewportIntegration = Private::GetEditorViewportIntegration())
	{
		return EditorViewportIntegration->OpenCanvas(InEditorViewport);
	}
	return nullptr;
}

const FDoodleScene* FindViewportScratchScene(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<const SEditorCanvas> EditorCanvas = Private::FindEditorCanvas(InEditorViewport))
	{
		return EditorCanvas->GetScratchScene();
	}
	return nullptr;
}

} // UE::Doodle
