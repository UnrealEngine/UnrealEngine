// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraph/Scripting/SceneGraphScriptingSelection.h"

#include "Component.h"
#include "Editor.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelEditorSubsystem.h"
#include "SceneGraph/Scripting/SceneGraphScripting.h"

namespace UE::SceneGraphScripting
{
	UTypedElementSelectionSet* GetLevelEditorSelectionSet()
	{
		ULevelEditorSubsystem* LevelEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
		UTypedElementSelectionSet* SelectionSet = LevelEditorSubsystem ? LevelEditorSubsystem->GetSelectionSet() : nullptr;
		if (!SelectionSet)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No level editor is open."));
		}
		return SelectionSet;
	}

	FTypedElementHandle AcquireSelectionElement(const UObject* Object)
	{
		const UWorld* EditorWorld = FindEditorWorld();
		if (!IsValid(Object) || !EditorWorld || Object->GetWorld() != EditorWorld)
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
