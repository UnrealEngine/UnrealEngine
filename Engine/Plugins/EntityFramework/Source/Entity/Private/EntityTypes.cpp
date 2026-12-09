// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTypes.h"
#include "HAL/IConsoleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityTypes)

#if WITH_EDITOR
#include "Entity.h"
#include "Editor/EditorEngine.h"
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

	bool IsAuthoringEntityData(TNotNull<const verse::entity*> Entity)
	{
		return !GIsTestingRuntimeFlow && !IsEntityInGameWorld(Entity);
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

