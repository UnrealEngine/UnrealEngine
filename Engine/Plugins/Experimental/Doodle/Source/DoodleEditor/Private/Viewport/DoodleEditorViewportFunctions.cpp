// Copyright Epic Games, Inc. All Rights Reserved.

#include "Viewport/DoodleEditorViewportFunctions.h"
#include "DoodleEditorModule.h"
#include "DoodleEditorToolboxContext.h"
#include "DoodleEditorViewportIntegration.h"
#include "Modules/ModuleManager.h"
#include "Share/DoodleEditorShareRequest.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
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

TSharedPtr<SEditorCanvas> FindEditorCanvas(TSharedPtr<const SEditorViewport> InEditorViewport)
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

const FDoodleScene* FindViewportScratchScene(TSharedPtr<const SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<const SEditorCanvas> EditorCanvas = Private::FindEditorCanvas(InEditorViewport))
	{
		return EditorCanvas->GetScratchScene();
	}
	return nullptr;
}

TSharedPtr<SEditorViewport> FindEditorViewport(const FShareRequest& InRequest)
{
	if (const UDoodleEditorToolboxContext* ToolboxContext = InRequest.GetContext())
	{
		if (const UUnrealEdViewportToolbarContext* const ViewportContext = ToolboxContext->FindCanvasContext<UUnrealEdViewportToolbarContext>())
		{
			return ViewportContext->Viewport.Pin();
		}
	}
	return nullptr;
}

} // UE::Doodle
