// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EnvironmentQuery/EnvQueryTest.h"
#include "UObject/ObjectMacros.h"
#include "VerseTagTypeInfoContainer.h"

#include "EnvQueryTest_EntityTags.generated.h"

UENUM()
enum class EEnvQueryEntityTagsMatch : uint8
{
	/** The entity has every tag of the container. An empty container matches every entity. */
	All,
	/** The entity has at least one tag of the container. An empty container matches no entity. */
	Any,
};

/**
 * Filters or scores entity items by their Verse tags. A tag matches when the entity has it or one of its
 * child tags. An entity that is gone is treated as an entity with no tags.
 */
UCLASS(MinimalAPI, meta = (DisplayName = "Entity Tags"))
class UEnvQueryTest_EntityTags : public UEnvQueryTest
{
	GENERATED_BODY()

public:
	ENTITYEQS_API UEnvQueryTest_EntityTags();

	/**
	 * Verse tags to look for on each entity item. A tag also matches its child tags.
	 * The tag picker drops a parent tag when one of its child tags is added; a parent already matches its children,
	 * so add only the parent in Any mode. Abstract tags cannot be picked.
	 */
	UPROPERTY(EditDefaultsOnly, Category = EntityTags)
	FVerseTagTypeInfoContainer Tags;

	/** Whether an entity must have all the tags of Tags or at least one of them. */
	UPROPERTY(EditDefaultsOnly, Category = EntityTags)
	EEnvQueryEntityTagsMatch MatchMode = EEnvQueryEntityTagsMatch::All;

protected:
	ENTITYEQS_API virtual void RunTest(FEnvQueryInstance& QueryInstance) const override;
	ENTITYEQS_API virtual FText GetDescriptionDetails() const override;
};
