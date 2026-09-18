// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorViewportCanvasContext.h"
#include "EditorViewportClient.h"
#include "Engine/World.h"
#include "SEditorViewport.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

namespace UE::Doodle
{

FViewportCanvasContext::FViewportCanvasContext(UUnrealEdViewportToolbarContext* InToolbarContext)
	: ViewportToolbarContextWeak(InToolbarContext)
{
}

UObject* FViewportCanvasContext::GetProviderScope() const
{
	if (const UUnrealEdViewportToolbarContext* const ViewportToolbarContext = ViewportToolbarContextWeak.Get())
	{
		if (const TSharedPtr<const SEditorViewport> Viewport = ViewportToolbarContext->Viewport.Pin())
		{
			if (const TSharedPtr<const FEditorViewportClient> ViewportClient = Viewport->GetViewportClient())
			{
				return ViewportClient->GetWorld();
			}
		}
	}
	return nullptr;
}

UObject* FViewportCanvasContext::FindContextObject(UClass* InContextObjectClass) const
{
	if (!InContextObjectClass)
	{
		return nullptr;
	}

	UUnrealEdViewportToolbarContext* const ToolbarContext = ViewportToolbarContextWeak.Get();
	if (ToolbarContext && ToolbarContext->IsA(InContextObjectClass))
	{
		return ToolbarContext;
	}

	UObject* const Scope = GetProviderScope();
	return Scope && Scope->IsA(InContextObjectClass) ? Scope : nullptr;
}

} // UE::Doodle
