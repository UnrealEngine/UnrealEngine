// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraph/Scripting/SceneGraphScriptingSelection.h"

#include "Component.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelEditorSubsystem.h"
#include "SceneGraph/Scripting/SceneGraphScripting.h"
#include "Toolkits/IToolkit.h"
#include "Toolkits/ToolkitManager.h"

namespace UE::SceneGraphScripting
{
	static UTypedElementSelectionSet* GetLevelEditorSelectionSet()
	{
		ULevelEditorSubsystem* LevelEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
		return LevelEditorSubsystem ? LevelEditorSubsystem->GetSelectionSet() : nullptr;
	}

	FEditorSelection FindLevelEditorSelection()
	{
		UTypedElementSelectionSet* SelectionSet = GetLevelEditorSelectionSet();
		if (!SelectionSet)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No level editor is open."));
			return FEditorSelection();
		}
		return FEditorSelection{ SelectionSet, FindEditorWorld() };
	}

	FEditorSelection FindAssetEditorSelection(const UObject& Asset)
	{
		const TSharedPtr<IToolkit> Toolkit = FToolkitManager::Get().FindEditorForAsset(&Asset);
		if (!Toolkit)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not open in an asset editor. Open it with OpenEditorForAsset first."), *Asset.GetPathName()));
			return FEditorSelection();
		}
		// A mode manager without its own selection set or preview scene hands back the level editor's set or world.
		const FEditorModeTools& ModeManager = Toolkit->GetEditorModeManager();
		UTypedElementSelectionSet* SelectionSet = ModeManager.GetEditorSelectionSet();
		UWorld* World = ModeManager.GetWorld();
		if (!SelectionSet || SelectionSet == GetLevelEditorSelectionSet() || World == FindEditorWorld())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The asset editor of '%s' does not show entities."), *Asset.GetPathName()));
			return FEditorSelection();
		}
		return FEditorSelection{ SelectionSet, World };
	}

	FTypedElementHandle AcquireSelectionElement(const UObject* Object, const UWorld* World)
	{
		if (!IsValid(Object) || !World || Object->GetWorld() != World)
		{
			return FTypedElementHandle();
		}
		if (const verse::entity* Entity = Cast<verse::entity>(Object))
		{
			return UE::EntityTypedElementSupport::GetEntitySelectionElement(Entity);
		}
		if (const verse::component* Component = Cast<verse::component>(Object))
		{
			return UE::EntityTypedElementSupport::AcquireTypedElementHandle(Component, /*bAllowCreate=*/ true);
		}
		return FTypedElementHandle();
	}
}
