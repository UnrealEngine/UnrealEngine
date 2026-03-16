// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HierarchyTableBlendProfile.h"
#include "MovieSceneAnimMixerBlendProvider.h"
#include "MovieSceneSignedObject.h"
#include "Decorations/IMovieSceneSectionProviderDecoration.h"
#include "Systems/MovieSceneAnimMixerSystem.h"

#include "MovieSceneAnimationMaskDecoration.generated.h"

class UMovieSceneAnimationMixerLayer;
class UUAFBlendMask;
class UMovieSceneTrack;

USTRUCT()
struct FMovieSceneMaskBlendProviderData : public FMovieSceneAnimMixerBlendProviderData
{
	GENERATED_BODY()
	TWeakObjectPtr<UUAFBlendMask> BlendMask;
};

USTRUCT()
struct FMovieSceneMaskBlendProvider : public FMovieSceneAnimMixerBlendProvider
{
	GENERATED_BODY()

	FMovieSceneMaskBlendProvider() {}

	virtual ~FMovieSceneMaskBlendProvider() = default;

	virtual TSharedPtr<FAnimNextEvaluationTask> GetBlendTask() override;

	virtual void RegisterTaskData(const TInstancedStruct<FMovieSceneAnimMixerBlendProviderData>& InData, const double Weight) override;

	void RegisterMaskAndWeight(TObjectPtr<UUAFBlendMask> BlendMask, const double EasingWeight);


private:

	void ResetAccumulationData();
	void ResetTaskData();

	// Skeleton Associated with the blend task.
	TWeakObjectPtr<USkeleton> MaskSkeleton;

	// Per bone weights based on values from blend mask, and the section's weight and easing, additively accumulated from all tables.
	TArray<float> AccumulationBoneWeights;
	// Bone weights to be passed to the UAF task.
	TArray<float> TaskBoneWeights;

	// Curve weights, similar to AccumulationBoneWeights, will be additively accumulated from sections based on their weight and easing.
	TMap<FName, float> CurveWeightsMap;
	// Named Value Array passed to the UAF Task
	UE::Anim::TNamedValueArray<FDefaultAllocator, UE::Anim::FCurveElement> TaskCurveWeights;

	// Attribute weights, also additively accumulated based on section weight and easing.
	TMap<UE::Anim::FAttributeId, float> AttributeWeightsMap;
	// Array passed to the UAF Task
	TArray<FBlendProfileStandaloneCachedData::FMaskedAttributeWeight> TaskAttributeWeights;
};

/**
 * Decorator for associating a mixer target to a per-bone blend mask (UAF Blend Mask). The anim mixer will then apply the animation only to the bones specified.
 * Bone, attribute and curve wieghts can be blended using sequencer easing.
 */
UCLASS(MinimalAPI, DisplayName="Mask")
class UMovieSceneAnimationMaskDecoration
	: public UMovieSceneSignedObject
	, public IMovieSceneSectionProviderDecoration
	, public IAnimMixerBlendProviderDecoration
{
public:
	GENERATED_BODY()

	UMovieSceneAnimationMaskDecoration(const FObjectInitializer& ObjInit);

	virtual TArrayView<TObjectPtr<UMovieSceneSection>> GetSections() override { return MaskSections;}

	virtual UMovieSceneSection* CreateNewSection() override;

	MOVIESCENEANIMMIXER_API virtual void AddSection(UMovieSceneSection* InSection) override;

	MOVIESCENEANIMMIXER_API virtual void RemoveSection(UMovieSceneSection& SectionToRemove) override;

	MOVIESCENEANIMMIXER_API virtual bool SupportsMultipleSections() override { return true; }

	MOVIESCENEANIMMIXER_API virtual FMovieSceneAnimMixerBlendProvider* GetBlendProvider() override { return &BlendProvider; }

	UPROPERTY()
	TArray<TObjectPtr<UMovieSceneSection>> MaskSections;

#if WITH_EDITOR
	virtual void PostEditUndo() override;
#endif


private:
	UPROPERTY()
	FMovieSceneMaskBlendProvider BlendProvider;
};

