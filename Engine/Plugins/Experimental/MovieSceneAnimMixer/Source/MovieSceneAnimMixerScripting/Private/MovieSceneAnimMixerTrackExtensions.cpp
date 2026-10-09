// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneAnimMixerTrackExtensions.h"
#include "MovieSceneAnimMixerScriptingPermissions.h"
#include "Animation/AnimSequenceBase.h"
#include "AssetRegistry/AssetData.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "Editor/EditorEngine.h"
#include "IAssetTools.h"
#include "MovieScene.h"
#include "Misc/FrameNumber.h"
#include "Misc/FrameRate.h"
#include "Misc/FrameTime.h"
#include "MovieSceneBinding.h"
#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneAnimationMixerLayer.h"
#include "MovieSceneAnimTransitionSectionBase.h"
#include "MovieSceneAnimMixerScriptingErrors.h"
#include "MovieSceneSection.h"
#include "MovieSceneSequence.h"
#include "MovieSceneTrack.h"
#include "ScopedTransaction.h"
#include "Templates/SubclassOf.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneAnimMixerTrackExtensions)

namespace
{
	bool CheckOwnedSection(const UMovieSceneAnimationMixerTrack* Track, UMovieSceneSection* Section, const TCHAR* ArgumentName)
	{
		if (!Section)
		{
			UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(FString::Printf(TEXT("Cannot access a null animation mixer section (%s)"), ArgumentName));
			return false;
		}
		if (!IsValid(Section))
		{
			UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("Invalid animation mixer section"));
			return false;
		}
		if (Section->GetOuter() != Track || !Track->GetAllSections().Contains(Section))
		{
			UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("The section does not belong to the animation mixer track"));
			return false;
		}
		return true;
	}

	bool CheckOwnedTransition(const UMovieSceneAnimationMixerTrack* Track, UMovieSceneAnimTransitionSectionBase* Transition)
	{
		return CheckOwnedSection(Track, Transition, TEXT("Transition"))
			&& CheckOwnedSection(Track, Transition->FromSection, TEXT("Transition.FromSection"))
			&& CheckOwnedSection(Track, Transition->ToSection, TEXT("Transition.ToSection"));
	}
}

TArray<UMovieSceneAnimationMixerLayer*> UMovieSceneAnimMixerTrackExtensions::GetLayers(UMovieSceneAnimationMixerTrack* Track)
{
	if (!UE::MovieSceneAnimMixerScripting::Private::CheckTrackAccess(Track, false) || !Track)
	{
		return TArray<UMovieSceneAnimationMixerLayer*>();
	}

	TArray<UMovieSceneAnimationMixerLayer*> Result;
	for (const TObjectPtr<UMovieSceneAnimationMixerLayer>& Layer : Track->GetLayers())
	{
		Result.Add(Layer);
	}
	return Result;
}

int32 UMovieSceneAnimMixerTrackExtensions::GetLayerCount(UMovieSceneAnimationMixerTrack* Track)
{
	if (!UE::MovieSceneAnimMixerScripting::Private::CheckTrackAccess(Track, false) || !Track)
	{
		return 0;
	}

	return Track->GetLayers().Num();
}

UMovieSceneAnimationMixerLayer* UMovieSceneAnimMixerTrackExtensions::AddLayer(UMovieSceneAnimationMixerTrack* Track)
{
	if (!UE::MovieSceneAnimMixerScripting::Private::CheckTrackAccess(Track, true) || !Track)
	{
		return nullptr;
	}

	Track->Modify();
	return Track->InsertLayer(Track->GetLayers().Num());
}

UMovieSceneAnimationMixerLayer* UMovieSceneAnimMixerTrackExtensions::InsertLayer(UMovieSceneAnimationMixerTrack* Track, int32 Index)
{
	if (!UE::MovieSceneAnimMixerScripting::Private::CheckTrackAccess(Track, true) || !Track)
	{
		return nullptr;
	}
	if (Index < 0)
	{
		UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("Layer insertion index must be nonnegative"));
		return nullptr;
	}

	Track->Modify();
	return Track->InsertLayer(Index);
}

void UMovieSceneAnimMixerTrackExtensions::RemoveLayer(UMovieSceneAnimationMixerTrack* Track, int32 LayerIndex)
{
	if (!UE::MovieSceneAnimMixerScripting::Private::CheckTrackAccess(Track, true) || !Track)
	{
		return;
	}
	if (!Track->GetLayers().IsValidIndex(LayerIndex))
	{
		UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("Layer index must be between zero and the layer count minus one"));
		return;
	}

	FScopedTransaction Transaction(NSLOCTEXT("MovieSceneAnimMixerTrackExtensions", "RemoveLayer", "Remove Animation Mixer Layer"));
	Track->RemoveLayer(LayerIndex);
}

UMovieSceneSection* UMovieSceneAnimMixerTrackExtensions::AddAnimation(UMovieSceneAnimationMixerTrack* Track, int32 LayerIndex, FFrameNumber StartFrame, UAnimSequenceBase* AnimSequence)
{
	using namespace UE::MovieSceneAnimMixerScripting::Private;
	if (!CheckTrackAccess(Track, true) || !Track)
	{
		return nullptr;
	}
	if (!IsValid(AnimSequence))
	{
		RaiseScriptError(TEXT("Cannot add a null or invalid animation sequence"));
		return nullptr;
	}
	const UMovieSceneSequence* Sequence = Track->GetTypedOuter<UMovieSceneSequence>();
	UMovieScene* MovieScene = Track->GetTypedOuter<UMovieScene>();
	if (!Sequence || !MovieScene || Sequence->GetMovieScene() != MovieScene)
	{
		RaiseScriptError(TEXT("The animation mixer track has no owning sequence"));
		return nullptr;
	}
	if (LayerIndex != INDEX_NONE && (LayerIndex < 0 || LayerIndex > Track->GetLayers().Num()))
	{
		RaiseScriptError(TEXT("Animation layer index must be -1 (next free row) or between zero and the layer count"));
		return nullptr;
	}
	const bool bBindingOwnsTrack = static_cast<const UMovieScene*>(MovieScene)->GetBindings().ContainsByPredicate([Track](const FMovieSceneBinding& Binding)
	{
		return Binding.GetTracks().Contains(Track);
	});
	if (!bBindingOwnsTrack)
	{
		RaiseScriptError(TEXT("No object binding owns the animation mixer track"));
		return nullptr;
	}
	if (const UMovieSceneAnimationMixerLayer* Layer = Track->GetLayer(LayerIndex); Layer && Layer->GetChildTrack())
	{
		RaiseScriptError(TEXT("The animation mixer layer is occupied by a child track"));
		return nullptr;
	}

	if (AnimSequence->GetOutermost() != GetTransientPackage())
	{
		if (!AnimSequence->IsAsset())
		{
			RaiseScriptError(TEXT("The animation must be an asset"));
			return nullptr;
		}
		const FAssetData AnimationData(AnimSequence);
		IAssetTools& AssetTools = IAssetTools::Get();
		if (!AssetTools.IsAssetVisible(AnimationData))
		{
			RaiseScriptError(TEXT("The animation asset is not visible in this editor"));
			return nullptr;
		}
		if (GEditor)
		{
			FAssetReferenceFilterContext Context;
			Context.AddReferencingAsset(Sequence);
			const TSharedPtr<IAssetReferenceFilter> Filter = GEditor->MakeAssetReferenceFilter(Context);
			FText FailureReason;
			if (Filter.IsValid() && !Filter->PassesFilter(AnimationData, &FailureReason))
			{
				RaiseScriptError(FString::Printf(TEXT("The animation asset cannot be referenced by this sequence: %s"), *FailureReason.ToString()));
				return nullptr;
			}
		}
	}

	Track->Modify();
	UMovieSceneSection* Section = Track->AddNewAnimationOnRow(StartFrame, AnimSequence, LayerIndex);
	if (!IsValid(Section))
	{
		RaiseScriptError(TEXT("Unable to add an animation section to the mixer track"));
		return nullptr;
	}
	return Section;
}

UMovieSceneSection* UMovieSceneAnimMixerTrackExtensions::AddAnimationAtDisplayFrame(
	UMovieSceneAnimationMixerTrack* Track,
	int32 LayerIndex,
	int32 StartFrame,
	UAnimSequenceBase* AnimSequence)
{
	using namespace UE::MovieSceneAnimMixerScripting::Private;
	if (!CheckTrackAccess(Track, true) || !Track)
	{
		return nullptr;
	}
	if (LayerIndex < 0)
	{
		RaiseScriptError(TEXT("Animation layer index must be between zero and the layer count"));
		return nullptr;
	}
	const UMovieScene* MovieScene = Track->GetTypedOuter<UMovieScene>();
	if (!MovieScene)
	{
		RaiseScriptError(TEXT("The animation mixer track has no owning sequence"));
		return nullptr;
	}

	// The section is placed at its final tick position in one step so the track computes its
	// transitions against the sections it actually overlaps there.
	const FFrameRate DisplayRate = MovieScene->GetDisplayRate();
	const FFrameRate TickResolution = MovieScene->GetTickResolution();
	const double TickStart = DisplayRate.AsSeconds(FFrameTime(StartFrame)) * TickResolution.AsDecimal();
	double TickEnd = TickStart;
	if (IsValid(AnimSequence))
	{
		TickEnd += AnimSequence->GetPlayLength() * TickResolution.AsDecimal() + 1.0;
	}
	if (TickStart < static_cast<double>(MIN_int32) || TickEnd > static_cast<double>(MAX_int32))
	{
		RaiseScriptError(TEXT("The animation range is outside the supported frame range"));
		return nullptr;
	}

	const FFrameNumber TickStartFrame = FFrameRate::TransformTime(FFrameTime(StartFrame), DisplayRate, TickResolution).FloorToFrame();
	return AddAnimation(Track, LayerIndex, TickStartFrame, AnimSequence);
}

TArray<UMovieSceneAnimTransitionSectionBase*> UMovieSceneAnimMixerTrackExtensions::GetTransitionsForSection(UMovieSceneAnimationMixerTrack* Track, UMovieSceneSection* Section)
{
	if (!UE::MovieSceneAnimMixerScripting::Private::CheckTrackAccess(Track, false) || !Track
		|| !CheckOwnedSection(Track, Section, TEXT("Section")))
	{
		return {};
	}

	TArray<UMovieSceneAnimTransitionSectionBase*> Transitions = Track->FindTransitionsForSection(Section);
	for (UMovieSceneAnimTransitionSectionBase* Transition : Transitions)
	{
		if (!CheckOwnedTransition(Track, Transition))
		{
			return {};
		}
	}
	return Transitions;
}

UMovieSceneAnimTransitionSectionBase* UMovieSceneAnimMixerTrackExtensions::GetTransitionBetween(UMovieSceneAnimationMixerTrack* Track, UMovieSceneSection* FromSection, UMovieSceneSection* ToSection)
{
	if (!UE::MovieSceneAnimMixerScripting::Private::CheckTrackAccess(Track, false) || !Track
		|| !CheckOwnedSection(Track, FromSection, TEXT("FromSection"))
		|| !CheckOwnedSection(Track, ToSection, TEXT("ToSection")))
	{
		return nullptr;
	}

	UMovieSceneAnimTransitionSectionBase* Transition = Track->FindTransitionForPair(FromSection, ToSection);
	if (Transition && !CheckOwnedTransition(Track, Transition))
	{
		return nullptr;
	}
	return Transition;
}

UMovieSceneTrack* UMovieSceneAnimMixerTrackExtensions::AddChildTrackToLayer(UMovieSceneAnimationMixerTrack* Track, FGuid ObjectBinding, TSubclassOf<UMovieSceneTrack> TrackClass, int32 LayerIndex)
{
	if (!UE::MovieSceneAnimMixerScripting::Private::CheckTrackAccess(Track, true) || !Track)
	{
		return nullptr;
	}
	const UMovieSceneSequence* Sequence = Track->GetTypedOuter<UMovieSceneSequence>();
	UMovieScene* MovieScene = Track->GetTypedOuter<UMovieScene>();
	if (!Sequence || !MovieScene || Sequence->GetMovieScene() != MovieScene)
	{
		UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("The animation mixer track has no owning sequence"));
		return nullptr;
	}
	const FMovieSceneBinding* Binding = ObjectBinding.IsValid() ? MovieScene->FindBinding(ObjectBinding) : nullptr;
	if (!Binding || !Binding->GetTracks().Contains(Track))
	{
		UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("The object binding does not own the animation mixer track"));
		return nullptr;
	}
	UClass* ChildClass = TrackClass.Get();
	if (!IsValid(ChildClass) || ChildClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
	{
		UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("The child track class must be valid and nonabstract"));
		return nullptr;
	}
#if WITH_EDITOR
	if (!UMovieScene::IsTrackClassAllowed(ChildClass))
	{
		UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("The child track class is not permitted in this movie scene"));
		return nullptr;
	}
#endif
	if (LayerIndex < 0 || LayerIndex > Track->GetLayers().Num())
	{
		UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("Child track layer index must be between zero and the layer count"));
		return nullptr;
	}
	if (UMovieSceneAnimationMixerLayer* Layer = Track->GetLayer(LayerIndex); Layer && !Layer->IsEmpty())
	{
		UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("The animation mixer layer is already occupied"));
		return nullptr;
	}

	const int32 LayerCountBefore = Track->GetLayers().Num();
	UMovieSceneTrack* ChildTrack = Track->AddChildTrack(ObjectBinding, TrackClass, LayerIndex);
	const FMovieSceneBinding* UpdatedBinding = MovieScene->FindBinding(ObjectBinding);
	if (!IsValid(ChildTrack) || ChildTrack->GetTypedOuter<UMovieScene>() != MovieScene
		|| !UpdatedBinding || !UpdatedBinding->GetTracks().Contains(ChildTrack)
		|| Track->GetLayerForChildTrack(ChildTrack) != Track->GetLayer(LayerIndex)
		|| !Track->GetLayer(LayerIndex) || Track->GetLayer(LayerIndex)->GetChildTrack() != ChildTrack)
	{
		if (IsValid(ChildTrack))
		{
			Track->RemoveChildTrack(ChildTrack);
		}
		// A layer the call appended goes with the child track, so a rejected call leaves the track unchanged.
		if (Track->GetLayers().Num() > LayerCountBefore)
		{
			Track->RemoveLayer(LayerCountBefore);
		}
		UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(TEXT("Unable to add an owned child track to the animation mixer layer"));
		return nullptr;
	}
	return ChildTrack;
}
