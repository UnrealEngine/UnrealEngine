// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ScenePrimitiveId.h"
#include "SceneExtensions.h"

/**
 * Owns the queue of level add/remove commands and the per-level registry of primitives whose proxies
 * request level change notifications (ShouldNotifyOnWorldAddRemove), and applies the queued commands
 * to the registered primitives during the scene update.
 */
class FLevelCommandSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FLevelCommandSceneExtension);

public:
	enum class EOp
	{
		Add,
		Remove
	};

	using ISceneExtension::ISceneExtension;

	static bool ShouldCreateExtension(FScene& InScene) { return true; }

	virtual ISceneExtensionUpdater* CreateUpdater() override;

	/** Queues a level command; render thread. Processed during the next scene update and then cleared. */
	void AddLevelCommand(FName LevelName, EOp Op);

	/**
	 * Applies the queued Remove commands. Must run just before the PreSceneUpdate updater broadcast:
	 * it queues VSM invalidations that the VSM invalidation updater collects.
	 */
	void OnPreSceneUpdate();

	/**
	 * Registers this update's added primitives and applies the queued Add commands to them. Must run
	 * after AddToScene (added primitives resolvable) and just before the PostSceneUpdate updater
	 * broadcast: the Add pass queues VSM invalidations collected by the VSM updater's PostSceneUpdate,
	 * and this extension's own updater clears the command queue there.
	 */
	void OnPostSceneUpdate();

private:
	friend class FLevelCommandSceneExtensionUpdater;

	/**
	 * Registers this update's added primitives (IncludeAdded filter). Re-added primitives need no
	 * handling: they keep their persistent ID and level name and are only unregistered on genuine removal.
	 */
	void RegisterPending();

	/** Applies the queued commands matching Op to the registered primitives of the named levels. */
	void ProcessLevelCommands(EOp OpToProcess);

	struct FLevelCommand
	{
		FName Name;
		EOp Op;
	};

	TArray<FLevelCommand> LevelCommands;
	TMap<FName, TSet<SceneData::FPrimitiveId>> LevelPrimitives;
};

class FLevelCommandSceneExtensionUpdater : public ISceneExtensionUpdater
{
	DECLARE_SCENE_EXTENSION_UPDATER(FLevelCommandSceneExtensionUpdater, FLevelCommandSceneExtension);

public:
	FLevelCommandSceneExtensionUpdater(FLevelCommandSceneExtension& InExtension) : Extension(&InExtension) {}

	virtual void PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet) override;
	virtual void PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet) override;

private:
	FLevelCommandSceneExtension* Extension = nullptr;
};
