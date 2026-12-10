// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Templates/Function.h"
#include "Editor/EditorLevelUtilsTypes.h"

#if WITH_EDITOR

class AActor;
class ULevel;
class ULevelStreaming;
class UObject;
class UWorld;

/**
 * Editor-side level-management operations callable from the runtime Engine module.
 *
 * The AddLevelToWorld / CreateNewStreamingLevelForWorld param-struct overloads use the
 * Engine-owned F*Params structs (see EditorLevelUtilsTypes.h).
 */
class IEditorLevelUtilsProvider
{
public:
	virtual ~IEditorLevelUtilsProvider() = default;

	/** UEditorLevelUtils::MoveActorsToLevel (ULevel* destination overload). */
	virtual int32 MoveActorsToLevel(const TArray<AActor*>& ActorsToMove, ULevel* DestLevel, bool bWarnAboutReferences, bool bWarnAboutRenaming, bool bMoveAllOrFail, TArray<AActor*>* OutActors) = 0;

	/** UEditorLevelUtils::CopyActorsToLevel. */
	virtual int32 CopyActorsToLevel(const TArray<AActor*>& ActorsToMove, ULevel* DestLevel, bool bWarnAboutReferences, bool bWarnAboutRenaming, bool bMoveAllOrFail, TArray<AActor*>* OutActors) = 0;

	/** UEditorLevelUtils::RemoveLevelFromWorld. */
	virtual bool RemoveLevelFromWorld(ULevel* InLevel, bool bClearSelection, bool bResetTransBuffer) = 0;

	/** UEditorLevelUtils::RemoveLevelsFromWorld. */
	virtual bool RemoveLevelsFromWorld(TArray<ULevel*> InLevels, bool bClearSelection, bool bResetTransBuffer) = 0;

	/**
	 * Subscriber-side bridge for UEditorLevelUtils::OnMoveActorsToLevelEvent. The callback is
	 * bound weakly to InUserObject (matching the existing AddUObject usage) and removed by object
	 * identity via RemoveOnMoveActorsToLevelByObject.
	 */
	virtual void AddOnMoveActorsToLevel(UObject* InUserObject, TFunction<void(const TArray<AActor*>&, const ULevel*)> Callback) = 0;
	virtual void RemoveOnMoveActorsToLevelByObject(const void* InUserObject) = 0;

	/** UEditorLevelUtils::AddLevelToWorld(InWorld, FAddLevelToWorldParams) overload. */
	virtual ULevelStreaming* AddLevelToWorld(UWorld* InWorld, const FAddLevelToWorldParams& InParams) = 0;

	/** UEditorLevelUtils::CreateNewStreamingLevelForWorld(World, FCreateNewStreamingLevelForWorldParams) overload. */
	virtual ULevelStreaming* CreateNewStreamingLevelForWorld(UWorld& InWorld, const FCreateNewStreamingLevelForWorldParams& InParams) = 0;
};

extern ENGINE_API IEditorLevelUtilsProvider* GEditorLevelUtilsProvider;

#endif // WITH_EDITOR
