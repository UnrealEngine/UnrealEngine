// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Misc/FrameNumber.h"
#include "MovieSceneNameableTrack.h"
#include "MovieSceneCommonAnimationTrack.generated.h"

class UAnimSequenceBase;
class UMovieSceneSection;
class UMovieSceneSkeletalAnimationSection;

/**Struct to hold the cached root motion positions based upon how we calculated them.
* Also provides way to get the root motion at a particular time.
*/

USTRUCT()
struct FMovieSceneSkeletalAnimRootMotionTrackParams
{
	GENERATED_BODY()

	FFrameTime FrameTick; 
	FFrameTime StartFrame;
	FFrameTime EndFrame;
	bool bRootMotionsDirty;
	bool bHaveRootMotion;
	FTransform RootMotionStartOffset; // root motion may not be in Mesh Space if we are putting values on a bone that is a child of a root with an offset
	/** Get the Root Motion transform at the specified time.*/
	FMovieSceneSkeletalAnimRootMotionTrackParams() : bRootMotionsDirty(true),bHaveRootMotion(false) {}

#if WITH_EDITORONLY_DATA
	bool bCacheRootTransforms = false;
	TArray<FTransform> RootTransforms;
#endif
};

UCLASS()
class MOVIESCENETRACKS_API UMovieSceneCommonAnimationTrack
	: public UMovieSceneNameableTrack
{
	GENERATED_BODY()

public:

	UMovieSceneCommonAnimationTrack(const FObjectInitializer& ObjInit);

	/** Adds a new animation to this track */
	virtual UMovieSceneSection* AddNewAnimationOnRow(FFrameNumber KeyTime, UAnimSequenceBase* AnimSequence, int32 RowIndex);

	/** Adds a new animation to this track on the next available/non-overlapping row */
	 virtual UMovieSceneSection* AddNewAnimation(FFrameNumber KeyTime, UAnimSequenceBase* AnimSequence) { return AddNewAnimationOnRow(KeyTime, AnimSequence, INDEX_NONE); }

	virtual const TArray<UMovieSceneSection*>& GetAllSections() const override;
	virtual UMovieSceneSection* CreateNewSection() override;
	virtual bool SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const override;
	virtual bool SupportsMultipleRows() const override;
	virtual void RemoveAllAnimationData() override;
	virtual bool HasSection(const UMovieSceneSection& Section) const override;
	virtual void AddSection(UMovieSceneSection& Section) override;
	virtual void RemoveSection(UMovieSceneSection& Section) override;
	virtual void RemoveSectionAt(int32 SectionIndex) override;
	virtual bool IsEmpty() const override;
	virtual void UpdateEasing() override;

#if WITH_EDITOR
	virtual void PostEditImport() override;
	virtual void PostEditUndo() override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	virtual bool ShouldUseRootMotions() const
	{
		return false;
	}

public:

	void SetRootMotionsDirty();
	void SetUpRootMotions(bool bForce);
	TOptional<FTransform>  GetRootMotion(FFrameTime CurrentTime);
	void MatchSectionByBoneTransform(bool bMatchWithPrevious, USkeletalMeshComponent* SkelMeshComp, UMovieSceneSkeletalAnimationSection* CurrentSection, FFrameTime CurrentFrame, FFrameRate FrameRate,
		const FName& BoneName, FTransform& SecondSectionRootDiff, FVector& TranslationDiff, FQuat& RotationDiff); //add options for z and for rotation.
#if WITH_EDITORONLY_DATA
	void ToggleShowRootMotionTrail();
#endif

#if WITH_EDITOR
	virtual EMovieSceneSectionMovedResult OnSectionMoved(UMovieSceneSection& Section, const FMovieSceneSectionMovedParams& Params) override;
#endif

private:
	//Not called yet, will be used to automatch a section when it's added to another
	void AutoMatchSectionRoot(UMovieSceneSkeletalAnimationSection* AnimSection);

	void SortSections();

public:

	/** List of all animation sections */
	UPROPERTY()
	TArray<TObjectPtr<UMovieSceneSection>> AnimationSections;

	UPROPERTY()
	FMovieSceneSkeletalAnimRootMotionTrackParams RootMotionParams;

	/** Whether to blend and adjust the first child node with animation instead of the root, this should be true for blending when the root is static, false if the animations have proper root motion*/
	UPROPERTY(EditAnywhere, Category = "Root Motions")
	bool bBlendFirstChildOfRoot;

#if WITH_EDITORONLY_DATA

	/** Whether to show the position of the root for this sections */
	UPROPERTY(EditAnywhere, Category = "Root Motions")
	bool bShowRootMotionTrail;

#endif
};