// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "ActorFolderSyncQueries.generated.h"

/*
 * Factory that contains queries that are used to sync general data for actor folders to and from TEDS
 */
UCLASS()
class UTedsActorFolderSyncFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual ~UTedsActorFolderSyncFactory() override = default;
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

private:
	void RegisterLabelQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
	void RegisterTypeInfoQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
	void RegisterMiscQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) const;
};


