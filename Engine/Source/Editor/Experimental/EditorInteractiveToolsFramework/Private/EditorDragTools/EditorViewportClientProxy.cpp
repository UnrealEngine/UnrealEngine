// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EditorDragTools/EditorViewportClientProxy.h"
#include "EditorInteractionEditorContext.h"
#include "GameFramework/Volume.h"
#include "EditorModeInteractionContext.h"
#include "EditorViewportClientBase.h"
#include "InteractiveToolsContext.h"

IEditorViewportClientProxy* IEditorViewportClientProxy::CreateViewportClientProxy(FEditorViewportClientBase* InViewportClient)
{
	if (IEditorModeInteractionContext* ModeTool = InViewportClient->GetModeInteractionContext())
	{
		return CreateViewportClientProxy(ModeTool->GetModeManagerToolsContext());
	}
	return nullptr;
}

IEditorViewportClientProxy* IEditorViewportClientProxy::CreateViewportClientProxy(UInteractiveToolsContext* InInteractiveToolsContext)
{
	if (InInteractiveToolsContext)
	{
		if (FEditorViewportClientBase* EditorViewportClient = IEditorInteractionEditorAccess::GetChecked()->GetFocusedViewportClient(InInteractiveToolsContext))
		{
			if (EditorViewportClient->IsLevelEditorClient())
			{
				return new FLevelEditorViewportClientProxy(InInteractiveToolsContext);
			}
		}
	}

	return new FEditorViewportClientProxy(InInteractiveToolsContext);
}

FEditorViewportClientProxy::FEditorViewportClientProxy(UInteractiveToolsContext* InInteractiveToolsContext)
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
	if (TStrongObjectPtr<UInteractiveToolsContext> InteractiveToolsContext = InteractiveToolsContextWeak.Pin())
	{
		return IEditorInteractionEditorAccess::GetChecked()->GetFocusedViewportClient(InteractiveToolsContext.Get());
	}

	return nullptr;
}

FLevelEditorViewportClientProxy::FLevelEditorViewportClientProxy(UInteractiveToolsContext* InInteractiveToolsContext)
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
	if (TStrongObjectPtr<UInteractiveToolsContext> InteractiveToolsContext = InteractiveToolsContextWeak.Pin())
	{
		return IEditorInteractionEditorAccess::GetChecked()->GetFocusedViewportClient(InteractiveToolsContext.Get());
	}

	return nullptr;
}
