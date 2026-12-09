// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "RootEntitySyncQueries.generated.h"

// Sync queries for the root entities of a world (simulation and level entities)
UCLASS()
class URootEntitySyncQueries : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~URootEntitySyncQueries() override = default;

	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

private:
	/** Tags simulation and level entity rows with FSimulationEntityTag / FLevelEntityTag, and hides the world's top root entity from the UI. */
	void SetupQueries_AddRootEntityTags(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;

	/**
	 * Re-roots the level editor's editing scope when the editor world's level entity gets a row. 
	 */
	void SetupQueries_SyncLevelEditorScopeRoot(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
};
