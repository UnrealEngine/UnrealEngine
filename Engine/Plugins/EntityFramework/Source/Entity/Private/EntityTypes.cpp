// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTypes.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityTypes)

#if WITH_EDITOR
#include "Entity.h"
#include "EntityEditorPreviewWrites.h"
#include "Editor/EditorEngine.h"
#include "Engine/World.h"
extern UNREALED_API UEditorEngine* GEditor;
#endif // WITH_EDITOR

namespace UE::SceneGraphUtil
{
#if WITH_EDITOR
	bool GIsTestingRuntimeFlow = false;

	bool IsEntityInGameWorld(TNotNull<const verse::entity*> Entity)
	{
		const UWorld* World = Entity->GetWorld();
		return World && World->IsGameWorld();
	}

	namespace Private
	{
		// Game thread only. A world appears once per open scope.
		static TArray<const UWorld*, TInlineAllocator<2>> GEditorPreviewWriteWorlds;
	}

	FScopedEditorPreviewWrites::FScopedEditorPreviewWrites(TNotNull<const UWorld*> InWorld)
		: World(InWorld)
	{
		check(IsInGameThread());
		Private::GEditorPreviewWriteWorlds.Add(World);
	}

	FScopedEditorPreviewWrites::~FScopedEditorPreviewWrites()
	{
		check(IsInGameThread());
		verify(Private::GEditorPreviewWriteWorlds.RemoveSingleSwap(World, EAllowShrinking::No) == 1);
	}

	bool IsInEditorPreviewWrites(TNotNull<const UObject*> Object)
	{
		if (!IsInGameThread() || Private::GEditorPreviewWriteWorlds.IsEmpty())
		{
			return false;
		}
		const UWorld* World = Object->GetWorld();
		// An entity has no world of its own while it is created or moved between parents, but its outers have one. Asking
		// them rather than taking the outer UWorld gives the world that owns a streamed or instanced level.
		for (const UObject* Outer = Object->GetOuter(); !World && Outer; Outer = Outer->GetOuter())
		{
			World = Outer->GetWorld();
		}
		return World && Private::GEditorPreviewWriteWorlds.Contains(World);
	}

	bool IsEntityInEditorWorld(TNotNull<const verse::entity*> Entity)
	{
		return !GIsTestingRuntimeFlow && !IsEntityInGameWorld(Entity);
	}

	bool IsEntityInEditorWorld(TNotNull<const verse::component*> Component)
	{
		const verse::entity* Entity = Component->GetEntity();
		return Entity && IsEntityInEditorWorld(Entity);
	}

	bool IsAuthoringEntityData(TNotNull<const verse::entity*> Entity)
	{
		return IsEntityInEditorWorld(Entity) && !IsInEditorPreviewWrites(Entity);
	}

	bool IsAuthoringEntityData(TNotNull<const verse::component*> Component)
	{
		const verse::entity* Entity = Component->GetEntity();
		return Entity && IsAuthoringEntityData(Entity);
	}

#endif // WITH_EDITOR

	const bool bIsEnforcingOneComponentOfATypeDefault = true;
	bool GIsEnforcingOneComponentOfAType = bIsEnforcingOneComponentOfATypeDefault;

	void RestoreIsEnforcingOneComponentOfATypeDefaults()
	{
		GIsEnforcingOneComponentOfAType = bIsEnforcingOneComponentOfATypeDefault;
	}

	FAutoConsoleVariableRef CVar_IsEnforcingOneComponentOfAType(
		TEXT("SceneGraph.EnforceOneComponentOfAType"),
		GIsEnforcingOneComponentOfAType,
		TEXT("Enforces one component of a type on the scenegraph entity"),
		ECVF_Cheat);

} // UE::SceneGraphUtil

