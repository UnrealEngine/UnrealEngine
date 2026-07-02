// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools/EditorViewportClientProxy.h"
#include "EditorModeManager.h"
#include "GameFramework/Volume.h"
#include "EditorViewportClient.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "UnrealWidget.h"

IEditorViewportClientProxy* IEditorViewportClientProxy::CreateViewportClientProxy(FEditorViewportClientBase* InViewportClient)
{
	if (FEditorModeTools* ModeTool = InViewportClient->GetModeTools())
	{
		return CreateViewportClientProxy(ModeTool->GetInteractiveToolsContext());
	}
	return nullptr;
}

IEditorViewportClientProxy* IEditorViewportClientProxy::CreateViewportClientProxy(UModeManagerInteractiveToolsContext* InInteractiveToolsContext)
{
	if (InInteractiveToolsContext)
	{
		if (FEditorViewportClientBase* EditorViewportClient = InInteractiveToolsContext->GetFocusedViewportClient())
		{
			if (EditorViewportClient->IsLevelEditorClient())
			{
				return new FLevelEditorViewportClientProxy(InInteractiveToolsContext);
			}
		}
	}

	return new FEditorViewportClientProxy(InInteractiveToolsContext);
}

FEditorViewportClientProxy::FEditorViewportClientProxy(UModeManagerInteractiveToolsContext* InInteractiveToolsContext)
    : InteractiveToolsContextWeak(InInteractiveToolsContext)
{
}

bool FEditorViewportClientProxy::IsActorVisible(const AActor* InActor) const
{
	if (InActor)
	{
		return !InActor->IsA(AVolume::StaticClass());
	}

	return false;
}

const TArray<FName> FEditorViewportClientProxy::GetHiddenLayers() const
{
	return TArray<FName>();
}

FEditorViewportClientBase* FEditorViewportClientProxy::GetEditorViewportClient() const
{
	if (TStrongObjectPtr<UModeManagerInteractiveToolsContext> InteractiveToolsContext = InteractiveToolsContextWeak.Pin())
	{
		return InteractiveToolsContext->GetFocusedViewportClient();
	}

	return nullptr;
}

FLevelEditorViewportClientProxy::FLevelEditorViewportClientProxy(UModeManagerInteractiveToolsContext* InInteractiveToolsContext)
	: InteractiveToolsContextWeak(InInteractiveToolsContext)
{
}

bool FLevelEditorViewportClientProxy::IsActorVisible(const AActor* InActor) const
{
	if (InActor)
	{
		if (!InActor->IsA(AVolume::StaticClass()))
		{
			return true;
		}

		if (FEditorViewportClientBase* EditorViewportClient = GetEditorViewportClient())
		{
			return !EditorViewportClient->IsVolumeVisibleInViewport(*InActor);
		}
	}

	return false;
}

const TArray<FName> FLevelEditorViewportClientProxy::GetHiddenLayers() const
{
	if (FEditorViewportClientBase* EditorViewportClient = GetEditorViewportClient())
	{
		return EditorViewportClient->GetViewHiddenLayers();
	}

	return TArray<FName>();
}

FEditorViewportClientBase* FLevelEditorViewportClientProxy::GetEditorViewportClient() const
{
	if (TStrongObjectPtr<UModeManagerInteractiveToolsContext> InteractiveToolsContext = InteractiveToolsContextWeak.Pin())
	{
		return InteractiveToolsContext->GetFocusedViewportClient();
	}

	return nullptr;
}
