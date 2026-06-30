// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISceneOutlinerActorPickerProvider.h"

/** SceneOutliner-side implementation of the actor/component picker provider. */
class FSceneOutlinerActorPickerProvider : public ISceneOutlinerActorPickerProvider
{
public:
	virtual TSharedRef<SWidget> CreateActorPickerTree(
		AActor* CurrentActor,
		bool bAllowPickingLevelInstanceContent,
		bool bShowTransient,
		FOnShouldFilterActor ActorFilter,
		FOnActorSelected OnActorSelected) const override;

	virtual TSharedRef<SWidget> CreateComponentPickerTree(
		UWorld* PickerWorld,
		bool bShowTransient,
		FOnShouldFilterActor ActorFilter,
		FOnShouldFilterComponent ComponentFilter,
		FOnComponentSelected OnComponentSelected) const override;

	virtual TSharedRef<SWidget> CreateActorPickerPopup(
		FOnShouldFilterActor ActorFilter,
		FOnActorSelected OnActorSelected) const override;
};
