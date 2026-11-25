// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameplayTagContainer.h"
#include "MuR/GameplayTagSet.h"


namespace GameplayTagsUtils
{
	/** Converts a Gameplay Tag Container to the Mutable representation, carried by name. */
	CUSTOMIZABLEOBJECT_API
	UE::Mutable::Private::FGameplayTagSet MakeGameplayTagSet(const FGameplayTagContainer& Container);

	/** Converts a Mutable set of Gameplay Tags back to a Gameplay Tag Container.
	 * Names that are not registered Gameplay Tags any more are skipped. */
	CUSTOMIZABLEOBJECT_API
	FGameplayTagContainer MakeGameplayTagContainer(const UE::Mutable::Private::FGameplayTagSet& Set);
}
