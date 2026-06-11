// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntityDetailsDisplayManager.h"
#include "DetailsViewObjectFilter.h"

#define UE_API ENTITYEDITOR_API

class FEntityDetailsViewObjectFilter : public FDetailsViewObjectFilter
{	
public:
	enum class EComponentRedirection
	{
		None,
		OwnerActor,
		ChildActorTemplate
	};

	UE_API FEntityDetailsViewObjectFilter(EComponentRedirection InComponentRedirection);

	/**
	 * Given a const TArray<UObject*>& SourceObjects, filters the objects and puts the objects which should
	 * be shown in the Details panel in the return TArray<FDetailsViewObjectRoot>. These may be some part of the
	 * original SourceObjects array, itself, or it may be some contained sub-objects within the SourceObjects.
	 *
	 * @param SourceObjects the original array from which to get the details panel root objects
	 */
	UE_API virtual TArray<FDetailsViewObjectRoot> FilterObjects(const TArray<UObject*>& SourceObjects) override;

private:
	TArray<FDetailsViewObjectRoot> FilterObjects_CardLayoutDisabled(const TArray<UObject*>& SourceObjects);
	TArray<FDetailsViewObjectRoot> FilterObjects_CardLayoutEnabled(const TArray<UObject*>& SourceObjects);
	EComponentRedirection ComponentRedirection = EComponentRedirection::None;

	/**
	 * The @code FEntityDetailsDisplayManager @endcode which provides an API to manage some of the characteristics of the
	 * details display
	 */
	TSharedPtr<FEntityDetailsDisplayManager> EntityDisplayManager;

};

#undef UE_API
