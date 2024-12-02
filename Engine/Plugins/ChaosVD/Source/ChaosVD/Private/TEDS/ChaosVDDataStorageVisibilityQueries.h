// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "ChaosVDDataStorageVisibilityQueries.generated.h"

UCLASS()
class UChaosVDDataStorageVisibilityQueries : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UChaosVDDataStorageVisibilityQueries() override = default;

	void RegisterQueries(IEditorDataStorageProvider& DataStorage) override;

private:

	/**
	 * Adds the Visibility columns to new actors that do not have one already.
	 */
	void RegisterParticleAddVisibilityColumn(IEditorDataStorageProvider& DataStorage) const;

	/**
	 * Takes the visibility set on an actor and copies it to the Data Storage if they differ.
	 */
	void RegisterParticleVisibilityToColumnQuery(IEditorDataStorageProvider& DataStorage) const;
	/**
	 * Takes the visibility stored in the Data Storage and copies it to the actor's visibility if the FTypedElementSyncBackToWorldTag
	 * has been set and the visibility differ.
	 */
	void RegisterVisibilityColumnToParticleQuery(IEditorDataStorageProvider& DataStorage) const;
};
