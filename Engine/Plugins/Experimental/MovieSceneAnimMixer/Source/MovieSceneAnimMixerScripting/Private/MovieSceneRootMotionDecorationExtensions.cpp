// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneRootMotionDecorationExtensions.h"

#include "AnimMixerBakeEvaluation.h"
#include "AnimMixerBoneMatching.h"
#include "BoneIndices.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneSequenceInstanceHandle.h"
#include "Evaluation/MovieSceneEvaluationTemplateInstance.h"
#include "ISequencer.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/QualifiedFrameTime.h"
#include "MovieScene.h"
#include "MovieSceneAnimMixerScriptingErrors.h"
#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneSection.h"
#include "MovieSceneSequence.h"
#include "ScopedTransaction.h"
#include "Systems/MovieSceneRootMotionSystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneRootMotionDecorationExtensions)

#define LOCTEXT_NAMESPACE "MovieSceneRootMotionDecorationExtensions"

namespace UE::MovieScene::Private
{
	// Everything the bake/match operations need from the editor sequencer, resolved
	// together so the pieces cannot drift apart.
	//
	// The sequence comparison, the instance handle and the time must all refer to the
	// SAME sequence. Sequencer's playhead (GetLocalTime) is expressed in the FOCUSED
	// sequence's local space, so validating against the ROOT sequence and evaluating
	// the ROOT instance handle would bake at a time expressed in a different space
	// whenever the user has drilled into a subsequence - and would reject every
	// section living inside that subsequence outright. So focused is the correct
	// frame of reference throughout.
	struct FRootMotionEditorContext
	{
		TSharedPtr<ISequencer> Sequencer;
		AnimMixerBakeEvaluation::FBakeSequenceRef SequenceRef;
		UMovieSceneEntitySystemLinker* Linker = nullptr;
		FFrameTime Time;

		bool IsValid() const { return Sequencer.IsValid() && Linker && SequenceRef.IsValid(); }
	};

	// Resolve the active sequencer, verify the section (or any other object outered into a
	// sequence, such as its track) belongs to its focused sequence, and pair it with that
	// sequence's instance handle and playhead time.
	// Returns an invalid context (with a logged error) if any condition fails.
	static FRootMotionEditorContext ResolveEditorContextForSection(UObject* Section, const TCHAR* CallerName)
	{
		FRootMotionEditorContext Context;

		TSharedPtr<ISequencer> SequencerPtr = ULevelSequenceEditorBlueprintLibrary::GetCurrentSequencer();
		if (!SequencerPtr)
		{
			FFrame::KismetExecutionMessage(
				*FString::Printf(TEXT("%s: no active sequencer; open the level sequence first"), CallerName),
				ELogVerbosity::Error);
			return Context;
		}

		// Both sequences must resolve before the match can be verified. Treating an
		// unresolvable sequence as "no mismatch" would let the bake below run against
		// whatever sequence the active sequencer happens to hold, writing a result
		// derived from unrelated evaluation state.
		UMovieSceneSequence* SectionSequence = Section ? Section->GetTypedOuter<UMovieSceneSequence>() : nullptr;
		if (!SectionSequence)
		{
			FFrame::KismetExecutionMessage(
				*FString::Printf(TEXT("%s: section is not outered into a sequence; cannot verify it belongs to the active sequencer"), CallerName),
				ELogVerbosity::Error);
			return Context;
		}

		UMovieSceneSequence* FocusedSequence = SequencerPtr->GetFocusedMovieSceneSequence();
		if (SectionSequence != FocusedSequence)
		{
			FFrame::KismetExecutionMessage(
				*FString::Printf(TEXT("%s: section's sequence is not the sequence currently focused in Sequencer; focus that sequence (drill into its shot/subsequence) first"), CallerName),
				ELogVerbosity::Error);
			return Context;
		}

		UMovieSceneEntitySystemLinker* Linker = SequencerPtr->GetEvaluationTemplate().GetEntitySystemLinker();
		if (!Linker)
		{
			FFrame::KismetExecutionMessage(
				*FString::Printf(TEXT("%s: sequencer evaluation linker is null"), CallerName),
				ELogVerbosity::Error);
			return Context;
		}

		// Names the focused sequence rather than the root - see the note above on why the times
		// these entry points take are not root-space times.
		AnimMixerBakeEvaluation::FBakeSequenceRef FocusedSequenceRef;
		FocusedSequenceRef.RootInstanceHandle = SequencerPtr->GetEvaluationTemplate().GetRootInstanceHandle();
		FocusedSequenceRef.SequenceID = SequencerPtr->GetFocusedTemplateID();

		// Validated explicitly: IsValid() below requires this, so without the check the caller would
		// return false with nothing in the log - breaking the "returns false and logs the reason"
		// contract these entry points advertise.
		if (!FocusedSequenceRef.IsValid())
		{
			FFrame::KismetExecutionMessage(
				*FString::Printf(TEXT("%s: could not resolve an evaluation instance for the focused sequence"), CallerName),
				ELogVerbosity::Error);
			return Context;
		}

		Context.Sequencer = SequencerPtr;
		Context.Linker = Linker;
		Context.SequenceRef = FocusedSequenceRef;
		Context.Time = SequencerPtr->GetLocalTime().Time;
		return Context;
	}

	// Settings must be the decoration hosted by Section; a mismatched pair would write one
	// section's match data into another section's decoration.
	static bool CheckSettingsBelongToSection(const UMovieSceneRootMotionSettingsDecoration* Settings, const UMovieSceneSection* Section, const TCHAR* CallerName)
	{
		if (Settings->GetTypedOuter<UMovieSceneSection>() != Section)
		{
			UE::MovieSceneAnimMixerScripting::Private::RaiseScriptError(
				FString::Printf(TEXT("%s: Settings must be the root motion settings decoration of the given section"), CallerName));
			return false;
		}
		return true;
	}

	// Scripting takes and reports frames in the sequence's display rate; the bake and the bone match
	// data work in tick resolution.
	static FFrameTime DisplayFrameToTickTime(const UMovieScene* MovieScene, double DisplayFrame)
	{
		return FFrameRate::TransformTime(FFrameTime::FromDecimal(DisplayFrame), MovieScene->GetDisplayRate(), MovieScene->GetTickResolution());
	}

	static double TickTimeToDisplayFrame(const UMovieScene* MovieScene, FFrameTime TickTime)
	{
		return FFrameRate::TransformTime(TickTime, MovieScene->GetTickResolution(), MovieScene->GetDisplayRate()).AsDecimal();
	}
}

bool UMovieSceneRootMotionDecorationExtensions::SetBoneMatch(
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
	using namespace UE::MovieScene;

	if (!Settings)
	{
		FFrame::KismetExecutionMessage(TEXT("SetBoneMatch: Settings is null"), ELogVerbosity::Error);
		return false;
	}
	if (!TargetSection)
	{
		FFrame::KismetExecutionMessage(TEXT("SetBoneMatch: TargetSection is null"), ELogVerbosity::Error);
		return false;
	}
	if (BoneName.IsNone())
	{
		FFrame::KismetExecutionMessage(TEXT("SetBoneMatch: BoneName is empty"), ELogVerbosity::Error);
		return false;
	}
	if (!Private::CheckSettingsBelongToSection(Settings, TargetSection, TEXT("SetBoneMatch")))
	{
		return false;
	}

	UMovieSceneAnimationMixerTrack* MixerTrack = Cast<UMovieSceneAnimationMixerTrack>(TargetSection->GetTypedOuter<UMovieSceneTrack>());
	if (!MixerTrack)
	{
		FFrame::KismetExecutionMessage(
			TEXT("SetBoneMatch: TargetSection is not on a UMovieSceneAnimationMixerTrack"),
			ELogVerbosity::Error);
		return false;
	}

	const Private::FRootMotionEditorContext EditorContext =
		Private::ResolveEditorContextForSection(TargetSection, TEXT("SetBoneMatch"));
	if (!EditorContext.IsValid())
	{
		return false;
	}
	TSharedPtr<ISequencer> SequencerPtr = EditorContext.Sequencer;

	AnimMixerBoneMatching::FBoneMatchingContext Context;
	Context.Linker = EditorContext.Linker;
	Context.SequenceRef = EditorContext.SequenceRef;
	Context.MixerTrack = MixerTrack;
	Context.CurrentTime = EditorContext.Time;

	FMovieSceneBoneMatchData MatchSettings;
	MatchSettings.BoneName = BoneName;
	MatchSettings.ReferenceSection = ReferenceSection;
	MatchSettings.MatchTimeMode = TimeMode;
	MatchSettings.bMatchLocationX = bMatchLocationX;
	MatchSettings.bMatchLocationY = bMatchLocationY;
	MatchSettings.bMatchLocationZ = bMatchLocationZ;
	MatchSettings.bMatchRotationX = bMatchRotationX;
	MatchSettings.bMatchRotationY = bMatchRotationY;
	MatchSettings.bMatchRotationZ = bMatchRotationZ;
	MatchSettings.RotationReference = RotationReference;
	MatchSettings.bIsValid = true;

	const EMovieSceneRootMotionTransformMode PreviousMode = Settings->GetRootTransformMode();

	FScopedTransaction Transaction(LOCTEXT("ScriptBoneMatch", "Bone Match"));

	// Modify() snapshots the decoration's pre-change state into the transaction, so it
	// must come before the mutations below for them to be undoable. The channel proxy is
	// transient derived state, not transacted data; dropping it here means nothing holds
	// a proxy built for the old mode while we mutate. It is dropped again after
	// TransformMode is assigned, so the next read rebuilds against the new mode.
	Settings->InvalidateDecorationChannelProxy();
	Settings->Modify();

	FMovieSceneBoneMatchData Result = AnimMixerBoneMatching::ComputeBoneMatch(
		TargetSection, MatchSettings, Context);

	// Validity is checked BEFORE touching the channel. Transaction.Cancel() only
	// discards the undo record - UTransBuffer::Cancel performs no rollback - so
	// resetting first would erase the caller's existing bone match and then report
	// failure, losing data the call claims to have left alone.
	if (!Result.bIsValid)
	{
		FFrame::KismetExecutionMessage(
			TEXT("SetBoneMatch: ComputeBoneMatch returned an invalid result (check bone name and reference section)"),
			ELogVerbosity::Error);
		Transaction.Cancel();
		return false;
	}

	Settings->BoneMatchChannel.Reset();
	Settings->BoneMatchChannel.GetData().AddKey(Result.MatchTime, Result);
	Settings->TransformMode.SetDefault((uint8)EMovieSceneRootMotionTransformMode::BoneMatch);

	// Drop the proxy again now the mode is BoneMatch, so the next read rebuilds it
	// against the BoneMatch channel set rather than the previous mode's.
	Settings->InvalidateDecorationChannelProxy();

	TSet<UMovieSceneSection*> Visited;
	Visited.Add(TargetSection);
	AnimMixerBoneMatching::PropagateRematch(TargetSection, Context, Visited);

	TargetSection->InvalidateChannelProxy();

	const bool bModeChanged = PreviousMode != EMovieSceneRootMotionTransformMode::BoneMatch;
	SequencerPtr->NotifyMovieSceneDataChanged(bModeChanged
		? EMovieSceneDataChangeType::MovieSceneStructureItemsChanged
		: EMovieSceneDataChangeType::TrackValueChangedRefreshImmediately);

	return true;
}

bool UMovieSceneRootMotionDecorationExtensions::ClearBoneMatch(
	UMovieSceneRootMotionSettingsDecoration* Settings,
	UMovieSceneSection* Section)
{
	using namespace UE::MovieScene;

	if (!Settings)
	{
		FFrame::KismetExecutionMessage(TEXT("ClearBoneMatch: Settings is null"), ELogVerbosity::Error);
		return false;
	}
	if (!Section)
	{
		FFrame::KismetExecutionMessage(TEXT("ClearBoneMatch: Section is null"), ELogVerbosity::Error);
		return false;
	}
	if (!Private::CheckSettingsBelongToSection(Settings, Section, TEXT("ClearBoneMatch")))
	{
		return false;
	}

	const Private::FRootMotionEditorContext EditorContext =
		Private::ResolveEditorContextForSection(Section, TEXT("ClearBoneMatch"));
	if (!EditorContext.IsValid())
	{
		return false;
	}
	TSharedPtr<ISequencer> SequencerPtr = EditorContext.Sequencer;

	// Required because the rematch below walks this mixer track's hierarchy. Accepting a
	// non-mixer section would silently skip propagation while still reporting success.
	UMovieSceneAnimationMixerTrack* MixerTrack =
		Cast<UMovieSceneAnimationMixerTrack>(Section->GetTypedOuter<UMovieSceneTrack>());
	if (!MixerTrack)
	{
		FFrame::KismetExecutionMessage(
			TEXT("ClearBoneMatch: Section is not on a UMovieSceneAnimationMixerTrack"),
			ELogVerbosity::Error);
		return false;
	}

	const EMovieSceneRootMotionTransformMode PreviousMode = Settings->GetRootTransformMode();

	FScopedTransaction Transaction(LOCTEXT("ScriptClearBoneMatch", "Clear Bone Match"));
	Settings->InvalidateDecorationChannelProxy();
	Settings->Modify();
	Settings->BoneMatchChannel.Reset();

	if (PreviousMode == EMovieSceneRootMotionTransformMode::BoneMatch)
	{
		Settings->TransformMode.SetDefault((uint8)EMovieSceneRootMotionTransformMode::Asset);
	}
	Settings->InvalidateDecorationChannelProxy();
	Section->InvalidateChannelProxy();

	// Sections whose own match was computed relative to this one are now derived from a
	// match that no longer exists, so they must be recomputed - the same propagation
	// SetBoneMatch performs. Without this a script-driven clear leaves dependent
	// sections holding stale transforms.
	{
		AnimMixerBoneMatching::FBoneMatchingContext Context;
		Context.Linker = EditorContext.Linker;
		Context.SequenceRef = EditorContext.SequenceRef;
		Context.MixerTrack = MixerTrack;
		Context.CurrentTime = EditorContext.Time;

		TSet<UMovieSceneSection*> Visited;
		Visited.Add(Section);
		AnimMixerBoneMatching::PropagateRematch(Section, Context, Visited);
	}

	// A mode change alters the decoration's channel set, so the outliner needs a
	// structure refresh. Otherwise request an immediate re-evaluation, because the
	// channel reset above may have changed evaluated data and a deferred refresh
	// would leave the viewport showing the pre-clear pose. (Clearing a decoration
	// that had no prior match changes nothing, so the refresh is redundant there -
	// harmless, and not worth branching on.)
	const bool bModeChanged = PreviousMode == EMovieSceneRootMotionTransformMode::BoneMatch;
	SequencerPtr->NotifyMovieSceneDataChanged(bModeChanged
		? EMovieSceneDataChangeType::MovieSceneStructureItemsChanged
		: EMovieSceneDataChangeType::TrackValueChangedRefreshImmediately);
	return true;
}

bool UMovieSceneRootMotionDecorationExtensions::RecenterRootTransform(
	UMovieSceneRootMotionSettingsDecoration* Settings,
	UMovieSceneSection* Section)
{
	using namespace UE::MovieScene;

	if (!Settings)
	{
		FFrame::KismetExecutionMessage(TEXT("RecenterRootTransform: Settings is null"), ELogVerbosity::Error);
		return false;
	}
	if (!Section)
	{
		FFrame::KismetExecutionMessage(TEXT("RecenterRootTransform: Section is null"), ELogVerbosity::Error);
		return false;
	}
	if (!Private::CheckSettingsBelongToSection(Settings, Section, TEXT("RecenterRootTransform")))
	{
		return false;
	}

	UMovieSceneAnimationMixerTrack* MixerTrack = Cast<UMovieSceneAnimationMixerTrack>(Section->GetTypedOuter<UMovieSceneTrack>());
	if (!MixerTrack)
	{
		FFrame::KismetExecutionMessage(
			TEXT("RecenterRootTransform: Section is not on a UMovieSceneAnimationMixerTrack"),
			ELogVerbosity::Error);
		return false;
	}

	const Private::FRootMotionEditorContext EditorContext =
		Private::ResolveEditorContextForSection(Section, TEXT("RecenterRootTransform"));
	if (!EditorContext.IsValid())
	{
		return false;
	}
	TSharedPtr<ISequencer> SequencerPtr = EditorContext.Sequencer;

	AnimMixerBakeEvaluation::FBakeFilter Filter;
	Filter.IncludeOnlySections.Add(FObjectKey(Section));
	Filter.bSkipRootMotionConversion = true;

	AnimMixerBakeEvaluation::FBakeResult Result = AnimMixerBakeEvaluation::EvaluateAtTime(
		EditorContext.Linker, EditorContext.SequenceRef, MixerTrack, EditorContext.Time, Filter);

	FScopedTransaction Transaction(LOCTEXT("ScriptRecenterRoot", "Re-center Root Transform"));
	Settings->Modify();

	// Mirrors SetBoneMatch: an unusable bake must not overwrite the existing origin
	// with a default-constructed transform and then report success.
	if (!Result.IsValid())
	{
		FFrame::KismetExecutionMessage(
			TEXT("RecenterRootTransform: bake evaluation produced no usable pose; RootOriginLocation left unchanged"),
			ELogVerbosity::Error);
		Transaction.Cancel();
		return false;
	}

	Settings->RootOriginLocation = Result.RootMotionTransform.GetTranslation();

	// RootOriginLocation feeds evaluation, so the change has to be pushed to Sequencer
	// for the viewport and the outliner to reflect it - the equivalent editor menu
	// operation does this too. Without it a scripted re-center appears to do nothing
	// until some other action forces a refresh.
	Section->InvalidateChannelProxy();
	SequencerPtr->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::TrackValueChangedRefreshImmediately);
	return true;
}

FMovieSceneBoneMatchScriptingData UMovieSceneRootMotionDecorationExtensions::GetBoneMatch(UMovieSceneRootMotionSettingsDecoration* Settings)
{
	using namespace UE::MovieScene;

	FMovieSceneBoneMatchScriptingData Out;
	if (!Settings)
	{
		FFrame::KismetExecutionMessage(TEXT("GetBoneMatch: Settings is null"), ELogVerbosity::Error);
		return Out;
	}
	if (!Settings->HasBoneMatch())
	{
		return Out;
	}

	const FMovieSceneBoneMatchData Data = Settings->GetBoneMatchData();
	Out.bHasBoneMatch = true;
	Out.BoneName = Data.BoneName;
	Out.ReferenceSection = Data.ReferenceSection.Get();
	Out.MatchTimeMode = Data.MatchTimeMode;
	Out.bMatchLocationX = Data.bMatchLocationX;
	Out.bMatchLocationY = Data.bMatchLocationY;
	Out.bMatchLocationZ = Data.bMatchLocationZ;
	Out.bMatchRotationX = Data.bMatchRotationX;
	Out.bMatchRotationY = Data.bMatchRotationY;
	Out.bMatchRotationZ = Data.bMatchRotationZ;
	Out.RotationReference = Data.RotationReference;
	Out.MatchTransform = Data.MatchTransform;
	Out.bIsValid = Data.bIsValid;
	Out.bIsDirty = Data.bIsDirty;

	if (const UMovieScene* MovieScene = Settings->GetTypedOuter<UMovieScene>())
	{
		Out.MatchFrame = Private::TickTimeToDisplayFrame(MovieScene, FFrameTime(Data.MatchTime));
	}
	return Out;
}

FMovieSceneBoneMatchDiagnostics UMovieSceneRootMotionDecorationExtensions::ComputeBoneMatchDiagnostics(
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
	using namespace UE::MovieScene;

	FMovieSceneBoneMatchDiagnostics Out;
	if (!TargetSection)
	{
		FFrame::KismetExecutionMessage(TEXT("ComputeBoneMatchDiagnostics: TargetSection is null"), ELogVerbosity::Error);
		return Out;
	}
	if (BoneName.IsNone())
	{
		FFrame::KismetExecutionMessage(TEXT("ComputeBoneMatchDiagnostics: BoneName is empty"), ELogVerbosity::Error);
		return Out;
	}

	UMovieSceneAnimationMixerTrack* MixerTrack = Cast<UMovieSceneAnimationMixerTrack>(TargetSection->GetTypedOuter<UMovieSceneTrack>());
	const UMovieScene* MovieScene = TargetSection->GetTypedOuter<UMovieScene>();
	if (!MixerTrack || !MovieScene)
	{
		FFrame::KismetExecutionMessage(
			TEXT("ComputeBoneMatchDiagnostics: TargetSection is not on a UMovieSceneAnimationMixerTrack"),
			ELogVerbosity::Error);
		return Out;
	}

	const Private::FRootMotionEditorContext EditorContext =
		Private::ResolveEditorContextForSection(TargetSection, TEXT("ComputeBoneMatchDiagnostics"));
	if (!EditorContext.IsValid())
	{
		return Out;
	}

	AnimMixerBoneMatching::FBoneMatchingContext Context;
	Context.Linker = EditorContext.Linker;
	Context.SequenceRef = EditorContext.SequenceRef;
	Context.MixerTrack = MixerTrack;
	Context.CurrentTime = EditorContext.Time;

	FMovieSceneBoneMatchData MatchSettings;
	MatchSettings.BoneName = BoneName;
	MatchSettings.ReferenceSection = ReferenceSection;
	MatchSettings.MatchTimeMode = TimeMode;
	MatchSettings.bMatchLocationX = bMatchLocationX;
	MatchSettings.bMatchLocationY = bMatchLocationY;
	MatchSettings.bMatchLocationZ = bMatchLocationZ;
	MatchSettings.bMatchRotationX = bMatchRotationX;
	MatchSettings.bMatchRotationY = bMatchRotationY;
	MatchSettings.bMatchRotationZ = bMatchRotationZ;
	MatchSettings.RotationReference = RotationReference;

	AnimMixerBoneMatching::FBoneMatchDiagnostics Diagnostics;
	const FMovieSceneBoneMatchData Result = AnimMixerBoneMatching::ComputeBoneMatch(TargetSection, MatchSettings, Context, &Diagnostics);

	Out.bIsValid = Result.bIsValid && Diagnostics.bUnderlyingValid && Diagnostics.bSectionValid;
	Out.MatchFrame = Private::TickTimeToDisplayFrame(MovieScene, Diagnostics.MatchTime);
	Out.MatchTransform = Out.bIsValid ? Result.MatchTransform : FTransform::Identity;
	Out.bUnderlyingValid = Diagnostics.bUnderlyingValid;
	Out.UnderlyingRootMotionTransform = Diagnostics.UnderlyingRootMotionTransform;
	Out.UnderlyingAnimSpaceRoot = Diagnostics.UnderlyingAnimSpaceRoot;
	Out.UnderlyingAnimSpaceAccumulated = Diagnostics.UnderlyingAnimSpaceAccumulated;
	Out.UnderlyingBoneRelativeToRoot = Diagnostics.UnderlyingBoneRelativeToRoot;
	Out.UnderlyingBoneCS = Diagnostics.UnderlyingBoneCS;
	Out.bSectionValid = Diagnostics.bSectionValid;
	Out.SectionRootCS = Diagnostics.SectionRootCS;
	Out.SectionBoneRelativeToRoot = Diagnostics.SectionBoneRelativeToRoot;
	Out.SectionBoneCS = Diagnostics.SectionBoneCS;

	if (!Out.bIsValid)
	{
		FFrame::KismetExecutionMessage(
			*FString::Printf(TEXT("ComputeBoneMatchDiagnostics: no match computed (underlying pose %s, section pose %s)"),
				Diagnostics.bUnderlyingValid ? TEXT("valid") : TEXT("empty"),
				Diagnostics.bSectionValid ? TEXT("valid") : TEXT("empty")),
			ELogVerbosity::Warning);
	}
	return Out;
}

FMovieSceneMixerPoseScriptingResult UMovieSceneRootMotionDecorationExtensions::EvaluateMixerPose(
	UMovieSceneAnimationMixerTrack* Track,
	double Frame,
	const TArray<FName>& BoneNames,
	const TArray<UMovieSceneSection*>& IncludeOnlySections,
	const TArray<UMovieSceneSection*>& ExcludeSections,
	int32 MaxRow,
	bool bSkipRootMotionConversion)
{
	using namespace UE::MovieScene;

	FMovieSceneMixerPoseScriptingResult Out;
	Out.Frame = Frame;

	const UMovieScene* MovieScene = Track ? Track->GetTypedOuter<UMovieScene>() : nullptr;
	if (!MovieScene)
	{
		FFrame::KismetExecutionMessage(TEXT("EvaluateMixerPose: Track is null or not in a sequence"), ELogVerbosity::Error);
		return Out;
	}

	const Private::FRootMotionEditorContext EditorContext =
		Private::ResolveEditorContextForSection(Track, TEXT("EvaluateMixerPose"));
	if (!EditorContext.IsValid())
	{
		return Out;
	}

	AnimMixerBakeEvaluation::FBakeFilter Filter;
	for (UMovieSceneSection* Section : IncludeOnlySections)
	{
		if (Section)
		{
			Filter.IncludeOnlySections.Add(FObjectKey(Section));
		}
	}
	for (UMovieSceneSection* Section : ExcludeSections)
	{
		if (Section)
		{
			Filter.ExcludeSections.Add(FObjectKey(Section));
		}
	}
	Filter.MaxPriority = MaxRow;
	Filter.bSkipRootMotionConversion = bSkipRootMotionConversion;

	const AnimMixerBakeEvaluation::FBakeResult Result = AnimMixerBakeEvaluation::EvaluateAtTime(
		EditorContext.Linker, EditorContext.SequenceRef, Track, Private::DisplayFrameToTickTime(MovieScene, Frame), Filter);

	Out.bIsValid = Result.IsValid();
	if (!Out.bIsValid)
	{
		return Out;
	}

	Out.RootMotionTransform = Result.RootMotionTransform;
	Out.AnimationSpaceRootMotion = Result.AnimationSpaceRootMotion;
	Out.AnimSpaceAccumulatedTransform = Result.AnimSpaceAccumulatedTransform;

	for (const FName BoneName : BoneNames)
	{
		if (BoneName.IsNone() || Result.Pose.FindLODBoneIndexFromBoneName(BoneName) == INVALID_BONE_INDEX)
		{
			Out.MissingBoneNames.Add(BoneName);
			continue;
		}

		FTransform RelativeToRoot = AnimMixerBoneMatching::ExtractBoneComponentSpaceTransform(Result.Pose, BoneName);
		RelativeToRoot.NormalizeRotation();
		FTransform AnimSpaceRoot = Result.AnimationSpaceRootMotion;
		AnimSpaceRoot.NormalizeRotation();

		Out.BoneNames.Add(BoneName);
		Out.BoneTransformsRelativeToRoot.Add(RelativeToRoot);
		Out.BoneTransformsAnimSpace.Add(RelativeToRoot * AnimSpaceRoot);
	}
	return Out;
}

#undef LOCTEXT_NAMESPACE
