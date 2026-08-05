// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "EntitySkeletalAnimationTedsFactory.generated.h"

/**
 * Registers skeletal_animation Verse types with the VerseTypeAsset relation system.
 */
UCLASS()
class UEntitySkeletalAnimationTedsFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	virtual void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	virtual void PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
};
