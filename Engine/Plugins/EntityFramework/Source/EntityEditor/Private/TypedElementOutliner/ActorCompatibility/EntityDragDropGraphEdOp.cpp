// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityDragDropGraphEdOp.h"

#include "IContentBrowserDataModule.h"
#include "ContentBrowserDataSubsystem.h"
#include "ContentBrowserDelegates.h" // FAssetViewDragAndDropExtender
#include "ContentBrowserModule.h"
#include "Delegates/Delegate.h"
#include "Entity.h"
#include "Input/DragAndDrop.h" //FDragDropOperation
#include "SceneGraphEditorUtil.h"

bool UE::FEntityDragDropGraphEdOp::AddContentBrowserExtender(FDelegateHandle& OnDropHandleOut)
{
	if (!FModuleManager::Get().IsModuleLoaded("ContentBrowser"))
	{
		return false;
	}

	FContentBrowserModule& ContentBrowserModule = FModuleManager::GetModuleChecked<FContentBrowserModule>("ContentBrowser");
	TArray<FAssetViewDragAndDropExtender>& Extenders = ContentBrowserModule.GetAssetViewDragAndDropExtenders();
	
	Extenders.Add(FAssetViewDragAndDropExtender(FAssetViewDragAndDropExtender::FOnDropDelegate::CreateLambda(
		[](const FAssetViewDragAndDropExtender::FPayload& Payload)
		{
			if (!Payload.DragDropOp->IsOfType<UE::FEntityDragDropGraphEdOp>())
			{
				return false;
			}
			UE::FEntityDragDropGraphEdOp* Op = static_cast<UE::FEntityDragDropGraphEdOp*>(Payload.DragDropOp.Get());

			// Make sure we're dealing with a single entity (we have functions that support multi-entity prefab
			// creation by grouping first, but so far we've avoided exposing that to the user... they can always
			// group first themselves).
			if (Op->Entities.Num() != 1)
			{
				return false;
			}

			verse::entity* Entity = Op->Entities[0].Get();
			if (!ensure(Entity))
			{
				return false;
			}

			FString* InitialPath = nullptr;

			// Try to get the initial path to use in our popup
			FString PathStorage;
			if (Payload.PackagePaths.Num() > 0)
			{
				// EContentBrowserPathType::Internal seems to be the type of path needed for the creation dialog to
				// initialize its path properly. This conversion is based on what is done inside SContentBrowser::GetCurrentPath

				IContentBrowserDataModule* Interface = IContentBrowserDataModule::GetPtr();
				if (Interface && EContentBrowserPathType::Internal == 
					Interface->GetSubsystem()->TryConvertVirtualPath(FNameBuilder(Payload.PackagePaths[0]), PathStorage))
				{
					InitialPath = &PathStorage;
				}
			}

			UE::SceneGraphEditorUtil::CreatePrefabFromEntity_UIAction(Entity, InitialPath);
			return true;
		})));

	OnDropHandleOut = Extenders.Last().OnDropDelegate.GetHandle();

	return true;
}

void UE::FEntityDragDropGraphEdOp::RemoveContentBrowserExtender(FDelegateHandle& OnDropHandle)
{
	if (!OnDropHandle.IsValid()
		|| !FModuleManager::Get().IsModuleLoaded("ContentBrowser"))
	{
		return;
	}

	FContentBrowserModule& ContentBrowserModule = FModuleManager::GetModuleChecked<FContentBrowserModule>("ContentBrowser");
	TArray<FAssetViewDragAndDropExtender>& Extenders = ContentBrowserModule.GetAssetViewDragAndDropExtenders();

	for (int32 i = 0; i < Extenders.Num(); ++i)
	{
		if (Extenders[i].OnDropDelegate.GetHandle() == OnDropHandle)
		{
			Extenders.RemoveAt(i);
			return;
		}
	}
}
