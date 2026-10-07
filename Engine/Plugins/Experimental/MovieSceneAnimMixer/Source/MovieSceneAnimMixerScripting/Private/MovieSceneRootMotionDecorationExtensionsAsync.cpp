// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneRootMotionDecorationExtensions.h"

#include "AsyncFunctionResult/AsyncFunctionResultVoid.h"
#include "Containers/UnrealString.h"
#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneSection.h"
#include "MovieSceneAnimMixerScriptingPermissions.h"
#include "MovieSceneRootMotionDecorationEvaluation.h"
#include "SequencerAsyncEvaluation.h"

UAsyncFunctionResultVoid* UMovieSceneRootMotionDecorationExtensions::SetBoneMatchAsync(
	UMovieSceneRootMotionSettingsDecoration* Settings,
	UMovieSceneSection* TargetSection,
	FName BoneName,
	UMovieSceneSection* ReferenceSection,
	EBoneMatchTimeMode TimeMode,
	bool bMatchLocationX,
	bool bMatchLocationY,
	bool bMatchLocationZ,
	bool bMatchRotationX,
	bool bMatchRotationY,
	bool bMatchRotationZ,
	EBoneMatchRotationReference RotationReference)
{
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (!Settings || !TargetSection || BoneName.IsNone())
	{
		Result->SetError(TEXT("SetBoneMatch requires settings, a target section, and a non-empty bone name."));
		return Result;
	}
	if (FString AccessError; !UE::MovieSceneAnimMixerScripting::Private::IsDecorationObjectAccessible(Settings, true, AccessError)
		|| !UE::MovieSceneAnimMixerScripting::Private::IsDecorationObjectAccessible(TargetSection, true, AccessError)
		|| (ReferenceSection && !UE::MovieSceneAnimMixerScripting::Private::IsDecorationObjectAccessible(ReferenceSection, false, AccessError)))
	{
		Result->SetError(AccessError);
		return Result;
	}
	if (Settings->GetTypedOuter<UMovieSceneSection>() != TargetSection)
	{
		Result->SetError(TEXT("SetBoneMatch: Settings must be the Root Motion Settings decoration of TargetSection"));
		return Result;
	}
	if (FString MatchError; !UE::MovieSceneAnimMixerScripting::Private::TrySetBoneMatch(Settings, TargetSection, BoneName, ReferenceSection,
		TimeMode, bMatchLocationX, bMatchLocationY, bMatchLocationZ, bMatchRotationX, bMatchRotationY, bMatchRotationZ, RotationReference, MatchError))
	{
		Result->SetError(MatchError);
		return Result;
	}
	UE::Sequencer::CompleteAfterWorldTick(Result);
	return Result;
}

UAsyncFunctionResultVoid* UMovieSceneRootMotionDecorationExtensions::ClearBoneMatchAsync(
	UMovieSceneRootMotionSettingsDecoration* Settings,
	UMovieSceneSection* Section)
{
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (!Settings || !Section)
	{
		Result->SetError(TEXT("ClearBoneMatch requires settings and a section."));
		return Result;
	}
	if (FString AccessError; !UE::MovieSceneAnimMixerScripting::Private::IsDecorationObjectAccessible(Settings, true, AccessError)
		|| !UE::MovieSceneAnimMixerScripting::Private::IsDecorationObjectAccessible(Section, true, AccessError))
	{
		Result->SetError(AccessError);
		return Result;
	}
	if (Settings->GetTypedOuter<UMovieSceneSection>() != Section)
	{
		Result->SetError(TEXT("ClearBoneMatch: Settings must be the Root Motion Settings decoration of Section"));
		return Result;
	}
	if (FString ClearError; !UE::MovieSceneAnimMixerScripting::Private::TryClearBoneMatch(Settings, Section, ClearError))
	{
		Result->SetError(ClearError);
		return Result;
	}
	UE::Sequencer::CompleteAfterWorldTick(Result);
	return Result;
}

UAsyncFunctionResultVoid* UMovieSceneRootMotionDecorationExtensions::RecenterRootTransformAsync(
	UMovieSceneRootMotionSettingsDecoration* Settings,
	UMovieSceneSection* Section)
{
	UAsyncFunctionResultVoid* Result = NewObject<UAsyncFunctionResultVoid>();
	if (!Settings || !Section)
	{
		Result->SetError(TEXT("RecenterRootTransform requires settings and a section."));
		return Result;
	}
	if (FString AccessError; !UE::MovieSceneAnimMixerScripting::Private::IsDecorationObjectAccessible(Settings, true, AccessError)
		|| !UE::MovieSceneAnimMixerScripting::Private::IsDecorationObjectAccessible(Section, true, AccessError))
	{
		Result->SetError(AccessError);
		return Result;
	}
	if (Settings->GetTypedOuter<UMovieSceneSection>() != Section)
	{
		Result->SetError(TEXT("RecenterRootTransform: Settings must be the Root Motion Settings decoration of Section"));
		return Result;
	}
	if (FString RecenterError; !UE::MovieSceneAnimMixerScripting::Private::TryRecenterRootTransform(Settings, Section, RecenterError))
	{
		Result->SetError(RecenterError);
		return Result;
	}
	UE::Sequencer::CompleteAfterWorldTick(Result);
	return Result;
}

UMovieSceneBoneMatchDiagnosticsAsyncResult* UMovieSceneRootMotionDecorationExtensions::ComputeBoneMatchDiagnosticsAsync(
	UMovieSceneSection* TargetSection,
	FName BoneName,
	UMovieSceneSection* ReferenceSection,
	EBoneMatchTimeMode TimeMode,
	bool bMatchLocationX,
	bool bMatchLocationY,
	bool bMatchLocationZ,
	bool bMatchRotationX,
	bool bMatchRotationY,
	bool bMatchRotationZ,
	EBoneMatchRotationReference RotationReference)
{
	UMovieSceneBoneMatchDiagnosticsAsyncResult* Result = NewObject<UMovieSceneBoneMatchDiagnosticsAsyncResult>();
	if (!TargetSection || BoneName.IsNone())
	{
		Result->SetError(TEXT("ComputeBoneMatchDiagnostics requires a target section and a non-empty bone name."));
		return Result;
	}
	if (FString AccessError; !UE::MovieSceneAnimMixerScripting::Private::IsDecorationObjectAccessible(TargetSection, false, AccessError)
		|| (ReferenceSection && !UE::MovieSceneAnimMixerScripting::Private::IsDecorationObjectAccessible(ReferenceSection, false, AccessError)))
	{
		Result->SetError(AccessError);
		return Result;
	}
	// Validates now so an unusable request fails immediately; the value itself is computed after the world tick,
	// once edits made before this call have reached the evaluated state.
	FMovieSceneBoneMatchDiagnostics Validation;
	if (FString EvaluationError; !UE::MovieSceneAnimMixerScripting::Private::TryComputeBoneMatchDiagnostics(TargetSection, BoneName,
		ReferenceSection, TimeMode, bMatchLocationX, bMatchLocationY, bMatchLocationZ, bMatchRotationX, bMatchRotationY, bMatchRotationZ,
		RotationReference, Validation, EvaluationError))
	{
		Result->SetError(EvaluationError);
		return Result;
	}
	// An invalid match is a completed diagnostic: its validity flags and partial transforms describe why.
	const TWeakObjectPtr<UMovieSceneSection> WeakTargetSection(TargetSection);
	const TWeakObjectPtr<UMovieSceneSection> WeakReferenceSection(ReferenceSection);
	const bool bHasReferenceSection = ReferenceSection != nullptr;
	UE::Sequencer::AfterWorldTick(Result,
		[Result, WeakTargetSection, WeakReferenceSection, bHasReferenceSection, BoneName, TimeMode, bMatchLocationX, bMatchLocationY, bMatchLocationZ,
			bMatchRotationX, bMatchRotationY, bMatchRotationZ, RotationReference]() -> UE::Sequencer::FAsyncCompletion
	{
		FMovieSceneBoneMatchDiagnostics Value;
		FString Error;
		UMovieSceneSection* Section = WeakTargetSection.Get();
		if (!Section)
		{
			Error = TEXT("ComputeBoneMatchDiagnostics: the target section was destroyed before evaluation");
		}
		else if (bHasReferenceSection && !WeakReferenceSection.IsValid())
		{
			Error = TEXT("ComputeBoneMatchDiagnostics: the reference section was destroyed before evaluation");
		}
		else
		{
			UE::MovieSceneAnimMixerScripting::Private::TryComputeBoneMatchDiagnostics(Section, BoneName, WeakReferenceSection.Get(),
				TimeMode, bMatchLocationX, bMatchLocationY, bMatchLocationZ, bMatchRotationX, bMatchRotationY, bMatchRotationZ,
				RotationReference, Value, Error);
		}
		return [Result, Value = MoveTemp(Value), Error = MoveTemp(Error)]() mutable
		{
			if (Error.IsEmpty())
			{
				Result->SetValue(MoveTemp(Value));
			}
			else
			{
				Result->SetError(Error);
			}
		};
	});
	return Result;
}

UMovieSceneMixerPoseAsyncResult* UMovieSceneRootMotionDecorationExtensions::EvaluateMixerPoseAsync(
	UMovieSceneAnimationMixerTrack* Track,
	double Frame,
	const TArray<FName>& BoneNames,
	const TArray<UMovieSceneSection*>& IncludeOnlySections,
	const TArray<UMovieSceneSection*>& ExcludeSections,
	int32 MaxRow,
	bool bSkipRootMotionConversion)
{
	UMovieSceneMixerPoseAsyncResult* Result = NewObject<UMovieSceneMixerPoseAsyncResult>();
	if (!Track)
	{
		Result->SetError(TEXT("EvaluateMixerPose requires a mixer track."));
		return Result;
	}
	if (FString AccessError; !UE::MovieSceneAnimMixerScripting::Private::IsTrackAccessible(Track, false, AccessError))
	{
		Result->SetError(AccessError);
		return Result;
	}
	if (IncludeOnlySections.Contains(nullptr))
	{
		Result->SetError(TEXT("EvaluateMixerPose: IncludeOnlySections contains a null section"));
		return Result;
	}
	// Validates now so an unusable request fails immediately; the pose itself is evaluated after the world tick,
	// once edits made before this call have reached the evaluated state.
	FMovieSceneMixerPoseScriptingResult Validation;
	if (FString EvaluationError; !UE::MovieSceneAnimMixerScripting::Private::TryEvaluateMixerPose(Track, Frame, BoneNames,
		IncludeOnlySections, ExcludeSections, MaxRow, bSkipRootMotionConversion, Validation, EvaluationError))
	{
		Result->SetError(EvaluationError);
		return Result;
	}
	// An empty evaluation is a completed result with bIsValid false.
	const TWeakObjectPtr<UMovieSceneAnimationMixerTrack> WeakTrack(Track);
	TArray<TWeakObjectPtr<UMovieSceneSection>> WeakIncludeOnlySections;
	for (UMovieSceneSection* Section : IncludeOnlySections)
	{
		if (Section)
		{
			WeakIncludeOnlySections.Add(Section);
		}
	}
	TArray<TWeakObjectPtr<UMovieSceneSection>> WeakExcludeSections;
	for (UMovieSceneSection* Section : ExcludeSections)
	{
		if (Section)
		{
			WeakExcludeSections.Add(Section);
		}
	}
	UE::Sequencer::AfterWorldTick(Result,
		[Result, WeakTrack, Frame, BoneNames, WeakIncludeOnlySections = MoveTemp(WeakIncludeOnlySections),
			WeakExcludeSections = MoveTemp(WeakExcludeSections), MaxRow, bSkipRootMotionConversion]() -> UE::Sequencer::FAsyncCompletion
	{
		FMovieSceneMixerPoseScriptingResult Value;
		FString Error;
		UMovieSceneAnimationMixerTrack* LiveTrack = WeakTrack.Get();
		if (!LiveTrack)
		{
			Error = TEXT("EvaluateMixerPose: the track was destroyed before evaluation");
		}
		else
		{
			// A destroyed include-only section must not shrink the filter: an empty filter evaluates every section.
			TArray<UMovieSceneSection*> IncludeOnly;
			for (const TWeakObjectPtr<UMovieSceneSection>& Section : WeakIncludeOnlySections)
			{
				if (!Section.IsValid())
				{
					Error = TEXT("EvaluateMixerPose: an include-only section was destroyed before evaluation");
					break;
				}
				IncludeOnly.Add(Section.Get());
			}
			if (Error.IsEmpty())
			{
				TArray<UMovieSceneSection*> Exclude;
				for (const TWeakObjectPtr<UMovieSceneSection>& Section : WeakExcludeSections)
				{
					if (UMovieSceneSection* LiveSection = Section.Get())
					{
						Exclude.Add(LiveSection);
					}
				}
				UE::MovieSceneAnimMixerScripting::Private::TryEvaluateMixerPose(LiveTrack, Frame, BoneNames, IncludeOnly, Exclude,
					MaxRow, bSkipRootMotionConversion, Value, Error);
			}
		}
		return [Result, Value = MoveTemp(Value), Error = MoveTemp(Error)]() mutable
		{
			if (Error.IsEmpty())
			{
				Result->SetValue(MoveTemp(Value));
			}
			else
			{
				Result->SetError(Error);
			}
		};
	});
	return Result;
}

