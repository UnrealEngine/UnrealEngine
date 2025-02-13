// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

#include "SEditorViewport.h"

TSharedPtr<IPreviewProfileController> UUnrealEdViewportToolbarContext::GetPreviewProfileController() const
{
	if (const TSharedPtr<SEditorViewport> EditorViewport = Viewport.Pin())
	{
		return EditorViewport->GetPreviewProfileController();	
	}
	return nullptr;
}
