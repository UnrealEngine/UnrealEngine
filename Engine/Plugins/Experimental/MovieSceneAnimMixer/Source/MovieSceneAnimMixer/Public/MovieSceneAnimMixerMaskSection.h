// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include <UAF/BlendMask/UAFBlendMask.h>

#include "HierarchyTable.h"
#include "MovieSceneAnimationMixerItemInterface.h"
#include "MovieSceneAnimationMixerLayer.h"
#include "MovieSceneSection.h"
#include "Channels/MovieSceneObjectPathChannel.h"
#include "EntitySystem/IMovieSceneEntityProvider.h"

#include "MovieSceneAnimMixerMaskSection.generated.h"

struct FMovieSceneMaskBlendProvider;

UCLASS(MinimalAPI, DisplayName="Mask")
class UMovieSceneAnimMixerMaskSection
	: public UMovieSceneSection
	, public IMovieSceneEntityProvider
	, public IMovieSceneAnimationMixerItemInterface
{
public:

	UMovieSceneAnimMixerMaskSection();

	GENERATED_BODY()

	void SetAnimMixerLayer(UMovieSceneAnimationMixerLayer* InLayer) { OwningLayer = InLayer; }

	TObjectKey<UUAFBlendMask> GetBlendMask() { return BlendMask; }

#if WITH_EDITOR
	virtual bool SupportsVerticalDragging() const override { return false; }

	virtual bool IsVisibleInAddSectionMenu() const override {return false; }
#endif

private:

	UPROPERTY(EditAnywhere, Category="Default")
	TObjectPtr<UUAFBlendMask> BlendMask = nullptr;

	TSharedPtr<FMovieSceneMaskBlendProvider> BlendProvider;

	UPROPERTY()
	TObjectPtr<UMovieSceneAnimationMixerLayer> OwningLayer;

	virtual void ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity) override;

	FColor MaskTintColor = FColor(110, 25, 50);
};
