// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "AnimMixerBakeHelper.h"
#include "AnimMixerFocusedInstance.h"
#include "AnimMixerBoneMatching.h"
#include "AnimMixerTrailHierarchy.h"
#include "AnimationMixerTrackEditMode.h"
#include "MixerRootMotionTrail.h"
#include "Animation/AnimData/AnimDataModel.h"
#include "Exporters/AnimSeqExportOption.h"
#include "ISequencer.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "ISequencerModule.h"
#include "Modules/ModuleManager.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Animation/Skeleton.h"
#include "Channels/MovieSceneByteChannel.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneTimeWarpChannel.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "EntitySystem/MovieSceneEntitySystemLinker.h"
#include "EntitySystem/MovieSceneEntitySystemRunner.h"
#include "Evaluation/MovieSceneEvaluationTemplateInstance.h"
#include "Features/IModularFeatures.h"
#include "LevelSequence.h"
#include "LevelSequencePlayer.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneRootMotionSection.h"
#include "MovieSceneRootMotionTargetDecoration.h"
#include "PreviewScene.h"
#include "Sections/MovieSceneSubSection.h"
#include "Sections/MovieSceneSkeletalAnimationSection.h"
#include "Tests/AnimMixerSequenceParityFixture.h"
#include "Tracks/MovieSceneSubTrack.h"
#include "Variants/MovieScenePlayRateCurve.h"

/**
 * The accumulated offset cache is keyed and valued in the mixer track's own sequence space, so
 * playing that sequence nested inside another one must not change it. Every case here builds one
 * inner sequence, evaluates it twice - once as the root, once through a sub-section - and requires
 * the two caches to agree.
 *
 * Comparing the two runs makes the expected values fall out of the same code rather than being
 * hand-computed, and keeps each case readable as the one thing that varies: how the sub-section
 * maps time.
 */
namespace UE::MovieScene::Tests
{

static constexpr EAutomationTestFlags GRootMotionSubSequenceTestFlags =
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

/**
 * Builds an animation whose root bone travels a fixed distance along X and ends where it started
 * in every other respect, so that looping it accumulates a predictable amount of displacement and
 * a mis-timed bake shows up as a wrong per-loop delta rather than as noise.
 *
 * FirstBoneRotation turns bone 1 in component space throughout, which points that bone somewhere the
 * root does not. Bone 1's parent must be the root.
 */
static UAnimSequence* MakeRootMotionAnimSequence(USkeleton* Skeleton, float DurationSeconds, float TravelDistance, const FQuat& FirstBoneRotation = FQuat::Identity)
{
	constexpr int32 Fps = 30;

	const FScopedLegacyAnimDataModel ScopedLegacyModel;

	UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient);
	Sequence->SetSkeleton(Skeleton);
	Sequence->bEnableRootMotion = true;

	const FFrameRate FrameRate(Fps, 1);
	const int32 NumFrames = FMath::Max(1, FMath::CeilToInt(DurationSeconds * Fps));
	const FReferenceSkeleton& RefSkeleton = Skeleton->GetReferenceSkeleton();

	IAnimationDataController& Controller = Sequence->GetController();
	Controller.OpenBracket(NSLOCTEXT("RootMotionSubSequence", "InitSequence", "InitSequence"), false);
	Controller.InitializeModel();
	Controller.SetFrameRate(FrameRate, false);
	Controller.SetNumberOfFrames(NumFrames, false);

	for (int32 BoneIndex = 0; BoneIndex < RefSkeleton.GetNum(); ++BoneIndex)
	{
		const FName BoneName = RefSkeleton.GetBoneName(BoneIndex);
		const FTransform RefTransform = RefSkeleton.GetRefBonePose()[BoneIndex];

		TArray<FVector3f> PosKeys;
		TArray<FQuat4f> RotKeys;
		TArray<FVector3f> ScaleKeys;
		PosKeys.Reserve(NumFrames + 1);
		RotKeys.Reserve(NumFrames + 1);
		ScaleKeys.Reserve(NumFrames + 1);

		for (int32 Key = 0; Key <= NumFrames; ++Key)
		{
			const float Alpha = static_cast<float>(Key) / static_cast<float>(NumFrames);

			FVector Offset = FVector::ZeroVector;
			if (BoneIndex == 0)
			{
				Offset.X = TravelDistance * Alpha;
			}
			else
			{
				// Enough motion on the other bones that a pose difference is visible, but nothing
				// that feeds back into the root.
				Offset.Z = 2.0f * FMath::Sin(Alpha * 2.0f * PI + 0.11f * BoneIndex);
			}

			FQuat BoneRotation = RefTransform.GetRotation();
			if (BoneIndex == 1)
			{
				// Expressed in the parent's frame so the turn is about component up, whatever way the
				// root's reference pose is oriented.
				const FQuat ParentRotation = RefSkeleton.GetRefBonePose()[RefSkeleton.GetParentIndex(BoneIndex)].GetRotation();
				BoneRotation = ParentRotation.Inverse() * FirstBoneRotation * ParentRotation * BoneRotation;
			}

			PosKeys.Add(FVector3f(RefTransform.GetTranslation() + Offset));
			RotKeys.Add(FQuat4f(BoneRotation));
			ScaleKeys.Add(FVector3f(RefTransform.GetScale3D()));
		}

		Controller.AddBoneCurve(BoneName, false);
		Controller.SetBoneTrackKeys(BoneName, PosKeys, RotKeys, ScaleKeys, false);
	}

	// Imports mark the model populated before closing, and without it the authored tracks never
	// reach the samplers.
	Controller.NotifyPopulated();
	Controller.CloseBracket(false);

	// Samplers read the compressed side, which is still empty until this runs.
	Sequence->CacheDerivedDataForCurrentPlatform();
	Sequence->WaitOnExistingCompression();

	return Sequence;
}

/** How a case nests the inner sequence. Defaults describe a plain sub-section at the origin. */
struct FSubSequenceLayout
{
	/** Root tick at which the sub-section starts. */
	int32 StartTick = 0;

	/** Display-rate frames trimmed off the front of the inner sequence. */
	int32 StartFrameOffsetFrames = 0;

	/** Constant playback rate. Ignored when PlayRateCurve is set. */
	double TimeScale = 1.0;

	/** When set, replaces TimeScale with a non-linear warp. */
	UMovieScenePlayRateCurve* PlayRateCurve = nullptr;

	/** Plays the inner range repeatedly for the length of the sub-section. */
	bool bCanLoop = false;

	/** Wraps the sub-section in a second sub-sequence level. */
	bool bNestTwice = false;

	/** Tick resolution for the sequences that wrap the inner one. */
	int32 OuterTickResolution = 24000;

	/** Tick resolution for the inner sequence. Differs from the outer one only where that is the
	 *  thing under test, since the baseline run always uses the default. */
	int32 InnerTickResolution = 24000;

	/** Multiplies the sub-section's length. bCanLoop replays the inner range within whatever length
	 *  the section has, so more than one outer pass needs the section to be longer than the range. */
	int32 DurationMultiplier = 1;
};

/**
 * Builds an inner sequence carrying the mixer track, optionally nests it, and exposes the pieces
 * the cases assert on.
 */
struct FRootMotionSubSequenceFixture
{
	FPreviewScene PreviewScene;
	UWorld* World = nullptr;
	ASkeletalMeshActor* Actor = nullptr;

	ULevelSequence* InnerSequence = nullptr;
	UMovieScene* InnerMovieScene = nullptr;
	UMovieSceneAnimationMixerTrack* MixerTrack = nullptr;
	UMovieSceneSkeletalAnimationSection* AnimSection = nullptr;
	UMovieSceneRootMotionSection* RootMotionSection = nullptr;

	/** The sequence handed to the player: the inner one, or the outermost wrapper. */
	ULevelSequence* TopLevelSequence = nullptr;
	ULevelSequencePlayer* Player = nullptr;

	/** The sub-section wrapping the inner sequence, when nested. */
	UMovieSceneSubSection* SubSection = nullptr;

	/**
	 * A root tick at which the inner sequence is playing. The rebuild only runs for tracks the
	 * mixer currently holds entries for, so evaluating outside the sub-section's range would leave
	 * the cache untouched and every comparison trivially equal.
	 */
	int32 RootTickInsideInner = 0;

	FString FailureReason;

	static constexpr int32 InnerTickResolution = 24000;
	static constexpr int32 DisplayRate = 30;

	/** Three loops, so the cache holds two loop boundaries rather than an easy single one. */
	static constexpr int32 NumLoops = 3;

	static constexpr float TravelDistance = 100.0f;

	/** One second of animation expressed in whatever tick resolution the inner sequence uses. */
	int32 TicksPerLoop = InnerTickResolution;

	bool SetupInner(int32 InnerTickRes = InnerTickResolution)
	{
		USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
		if (!Mesh || !Mesh->GetSkeleton())
		{
			FailureReason = TEXT("No engine skeletal mesh with a skeleton was available.");
			return false;
		}

		World = PreviewScene.GetWorld();
		if (!World)
		{
			FailureReason = TEXT("The preview scene produced no world.");
			return false;
		}

		Actor = World->SpawnActor<ASkeletalMeshActor>(ASkeletalMeshActor::StaticClass(), FTransform::Identity);
		if (!Actor)
		{
			FailureReason = TEXT("A skeletal mesh actor could not be spawned.");
			return false;
		}
		Actor->GetSkeletalMeshComponent()->SetSkeletalMeshAsset(Mesh);
		Actor->RegisterAllComponents();

		InnerSequence = NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transient);
		InnerSequence->Initialize();

		InnerMovieScene = InnerSequence->GetMovieScene();
		InnerMovieScene->SetDisplayRate(FFrameRate(DisplayRate, 1));
		InnerMovieScene->SetTickResolutionDirectly(FFrameRate(InnerTickRes, 1));

		// The animation is one second long whatever the resolution, so a loop is one second of ticks.
		TicksPerLoop = InnerTickRes;
		const int32 SectionTicks = TicksPerLoop * NumLoops;
		InnerMovieScene->SetPlaybackRange(FFrameNumber(0), SectionTicks);

		const FGuid Binding = InnerMovieScene->AddPossessable(TEXT("MixerTestActor"), Actor->GetClass());
		InnerSequence->BindPossessableObject(Binding, *Actor, World);

		MixerTrack = InnerMovieScene->AddTrack<UMovieSceneAnimationMixerTrack>(Binding);
		if (!MixerTrack)
		{
			FailureReason = TEXT("The mixer track could not be added to the inner sequence.");
			return false;
		}

		UAnimSequence* Anim = MakeRootMotionAnimSequence(
			Actor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset()->GetSkeleton(),
			1.0f,
			TravelDistance);

		AnimSection = Cast<UMovieSceneSkeletalAnimationSection>(
			MixerTrack->AddNewAnimationOnRow(FFrameNumber(0), Anim, 0));
		if (!AnimSection)
		{
			FailureReason = TEXT("The animation section could not be added to the mixer track.");
			return false;
		}

		// Extending past the animation's own length is what makes it loop, which is the thing the
		// accumulated offset cache exists to describe.
		AnimSection->SetRange(TRange<FFrameNumber>(FFrameNumber(0), FFrameNumber(SectionTicks)));

		// Accumulated is the default loop mode, so creating the decoration is enough to opt in.
		// It also brings the target decoration onto the track.
		AnimSection->GetOrCreateDecoration<UMovieSceneRootMotionSettingsDecoration>();

		// The target decoration owns the root motion section the cache lives on; a separately
		// constructed one would never be the section the rebuild writes to.
		UMovieSceneRootMotionTargetDecoration* Target =
			MixerTrack->GetOrCreateDecoration<UMovieSceneRootMotionTargetDecoration>();
		RootMotionSection = Target ? Target->GetRootMotionSection() : nullptr;
		if (!RootMotionSection)
		{
			FailureReason = TEXT("The mixer track produced no root motion section.");
			return false;
		}

		TArrayView<FMovieSceneByteChannel*> Channels =
			RootMotionSection->GetChannelProxy().GetChannels<FMovieSceneByteChannel>();
		if (Channels.Num() == 0)
		{
			FailureReason = TEXT("The root motion section exposed no destination channel.");
			return false;
		}
		Channels[0]->SetDefault(static_cast<uint8>(EMovieSceneRootMotionDestination::Actor));

		TopLevelSequence = InnerSequence;
		return true;
	}

	/** Wraps the inner sequence per Layout. Call after SetupInner and before StartPlayer. */
	bool Nest(const FSubSequenceLayout& Layout)
	{
		const int32 InnerDurationTicks =
			InnerMovieScene->GetPlaybackRange().Size<FFrameNumber>().Value;

		// Length in outer ticks that covers the whole inner range at the requested rate.
		const double RateForDuration = Layout.PlayRateCurve ? 1.0 : Layout.TimeScale;
		const double InnerSeconds =
			static_cast<double>(InnerDurationTicks) / static_cast<double>(InnerMovieScene->GetTickResolution().Numerator);
		const int32 OuterDurationTicks = FMath::CeilToInt32(
			InnerSeconds * static_cast<double>(Layout.OuterTickResolution) / FMath::Max(RateForDuration, UE_KINDA_SMALL_NUMBER))
			* FMath::Max(1, Layout.DurationMultiplier);

		ULevelSequence* Wrapper = MakeWrapper(
			InnerSequence, Layout.StartTick, OuterDurationTicks, Layout.OuterTickResolution, &Layout);
		if (!Wrapper)
		{
			return false;
		}

		if (Layout.bNestTwice)
		{
			FSubSequenceLayout OuterLayout;
			OuterLayout.OuterTickResolution = Layout.OuterTickResolution;
			Wrapper = MakeWrapper(
				Wrapper,
				Layout.StartTick,
				OuterDurationTicks + Layout.StartTick,
				Layout.OuterTickResolution,
				nullptr);
			if (!Wrapper)
			{
				return false;
			}
		}

		TopLevelSequence = Wrapper;
		RootTickInsideInner = Layout.StartTick + OuterDurationTicks / 2;
		return true;
	}

	bool StartPlayer()
	{
		Player = NewObject<ULevelSequencePlayer>(GetTransientPackage());
		Player->InitializeForTick(World);
		Player->Initialize(TopLevelSequence, World->PersistentLevel, FLevelSequenceCameraSettings());

		FMovieSceneRootEvaluationTemplateInstance& Template = Player->GetEvaluationTemplate();
		if (!Template.GetRunner().IsValid() || !Template.GetEntitySystemLinker())
		{
			FailureReason = TEXT("The player produced no evaluation linker.");
			return false;
		}

		EvaluateAt(0);
		return true;
	}

	/** Evaluates the top-level sequence at a root tick and lets the mesh apply the result. */
	void EvaluateAt(int32 RootTick)
	{
		FMovieSceneRootEvaluationTemplateInstance& Template = Player->GetEvaluationTemplate();
		TSharedPtr<FMovieSceneEntitySystemRunner> Runner = Template.GetRunner();

		const FFrameRate Rate = TopLevelSequence->GetMovieScene()->GetTickResolution();
		FMovieSceneContext Context(
			FMovieSceneEvaluationRange(FFrameTime(FFrameNumber(RootTick)), Rate),
			EMovieScenePlayerStatus::Playing);

		Runner->QueueUpdate(Context, Template.GetRootInstanceHandle());
		Runner->Flush();

		USkeletalMeshComponent* Component = Actor->GetSkeletalMeshComponent();
		Component->TickAnimation(1.0f / DisplayRate, false);
		Component->RefreshBoneTransforms();
	}

	/**
	 * Marks the cache dirty and evaluates, which is what an edit does. The rebuild runs from the
	 * mixer system's pre-flush hook, so it needs a flush rather than a direct call.
	 */
	void RebuildCache()
	{
		RebuildCacheAt(RootTickInsideInner);
	}

	/**
	 * Rebuilds with the playhead at a chosen root tick. The rebuild harvests its breadcrumb trail
	 * from the previous flush's context, so which tick that is decides which loop iteration the
	 * trail describes - the thing these cases vary.
	 */
	void RebuildCacheAt(int32 RootTick)
	{
		// Get the inner sequence playing before marking the cache dirty, so the mixer has entries
		// for the track by the time the pre-flush hook looks for dirty ones.
		EvaluateAt(RootTick);
		MixerTrack->InvalidateAccumulatedOffsetCache();
		EvaluateAt(RootTick);
	}

	/** Root ticks spanning the played span of the inner sequence, one per display-rate frame. */
	TArray<int32> PlayedRootTicks() const
	{
		const FFrameRate OuterRate = TopLevelSequence->GetMovieScene()->GetTickResolution();
		const int32 TicksPerFrame = FMath::Max(1, OuterRate.Numerator / DisplayRate);

		// Half a loop either side of the midpoint is enough to cross two boundaries without
		// depending on exactly where the sub-section was placed.
		const int32 SpanTicks = OuterRate.Numerator * NumLoops;
		const int32 Start = FMath::Max(0, RootTickInsideInner - SpanTicks / 2);

		TArray<int32> Ticks;
		for (int32 Tick = Start; Tick < Start + SpanTicks; Tick += TicksPerFrame)
		{
			Ticks.Add(Tick);
		}
		return Ticks;
	}

	/**
	 * Walks the playhead and reads where the actor ended up at each step. Root motion bound for the
	 * actor leaves the pose entirely, so this is the only observable that covers the whole path from
	 * cache to applied transform.
	 */
	TArray<FVector> SampleActorPath(bool bReverse)
	{
		TArray<int32> Ticks = PlayedRootTicks();
		if (bReverse)
		{
			Algo::Reverse(Ticks);
		}

		TArray<FVector> Path;
		Path.Reserve(Ticks.Num());
		for (int32 Tick : Ticks)
		{
			EvaluateAt(Tick);
			Path.Add(Actor->GetActorLocation());
		}
		return Path;
	}

	/**
	 * Adds a second animation section for the chaining, keep-state and bone-match cases.
	 *
	 * Bone matching needs the target to overlap something on a row at or below it, because the
	 * match is computed against the pose underneath; the chaining cases want it adjacent instead.
	 */
	UMovieSceneSkeletalAnimationSection* AddFollowingSection(
		EMovieSceneRootMotionTransformMode Mode,
		int32 RowIndex = 0,
		bool bOverlapFirstSection = false,
		const FQuat& FirstBoneRotation = FQuat::Identity)
	{
		UAnimSequence* Anim = MakeRootMotionAnimSequence(
			Actor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset()->GetSkeleton(), 1.0f, TravelDistance, FirstBoneRotation);

		const int32 FirstEnd = TicksPerLoop * NumLoops;
		const int32 Start = bOverlapFirstSection ? FirstEnd - TicksPerLoop * 2 : FirstEnd;

		UMovieSceneSkeletalAnimationSection* Section = Cast<UMovieSceneSkeletalAnimationSection>(
			MixerTrack->AddNewAnimationOnRow(FFrameNumber(Start), Anim, RowIndex));
		if (!Section)
		{
			return nullptr;
		}
		Section->SetRange(TRange<FFrameNumber>(FFrameNumber(Start), FFrameNumber(Start + TicksPerLoop)));

		UMovieSceneRootMotionSettingsDecoration* Settings =
			Section->GetOrCreateDecoration<UMovieSceneRootMotionSettingsDecoration>();
		Settings->TransformMode.SetDefault(static_cast<uint8>(Mode));
		return Section;
	}

	/** Settings decoration on the first animation section. */
	UMovieSceneRootMotionSettingsDecoration* GetAnimSectionSettings() const
	{
		return AnimSection->FindDecoration<UMovieSceneRootMotionSettingsDecoration>();
	}

	/**
	 * Creates a real Sequencer over the top-level sequence and, when nested, drills into the
	 * sub-section so the focused sequence is the one carrying the mixer track. The editor bake
	 * entry points take an ISequencer and read the focused instance from it, so this is what lets
	 * those paths be exercised rather than approximated.
	 */
	TSharedPtr<ISequencer> CreateSequencer(bool bFocusSubSection)
	{
		FSequencerInitParams InitParams;
		InitParams.RootSequence = TopLevelSequence;
		InitParams.bEditWithinLevelEditor = false;
		InitParams.PlaybackContext = TAttribute<UObject*>::CreateLambda([this]() -> UObject* { return World; });

		ISequencerModule& SequencerModule = FModuleManager::LoadModuleChecked<ISequencerModule>("Sequencer");
		TSharedPtr<ISequencer> Sequencer = SequencerModule.CreateSequencer(InitParams);
		if (!Sequencer)
		{
			FailureReason = TEXT("Sequencer could not be created for the test sequence.");
			return nullptr;
		}

		if (bFocusSubSection)
		{
			if (!SubSection)
			{
				FailureReason = TEXT("No sub-section to focus.");
				return nullptr;
			}
			Sequencer->FocusSequenceInstance(*SubSection);
		}

		if (Sequencer->GetFocusedMovieSceneSequence() != InnerSequence)
		{
			FailureReason = TEXT("Sequencer did not end up focused on the sequence holding the mixer track.");
			return nullptr;
		}

		// A freshly created Sequencer has no evaluation instance until it evaluates once, and a
		// sub-sequence only gets one while the playhead is inside the section that plays it, so
		// park the playhead there before evaluating.
		Sequencer->SetGlobalTime(FFrameTime(FFrameNumber(RootTickInsideInner)));
		Sequencer->ForceEvaluate();

		if (!UE::Sequencer::GetFocusedBakeSequence(Sequencer).IsValid())
		{
			FailureReason = TEXT("Sequencer produced no evaluation instance for the focused sequence.");
			return nullptr;
		}

		return Sequencer;
	}

	/** The instance the mixer track lives in, which is what the bake entry points take. */
	UE::MovieScene::FInstanceHandle GetMixerInstanceHandle() const
	{
		using namespace UE::MovieScene;

		FMovieSceneRootEvaluationTemplateInstance& Template = Player->GetEvaluationTemplate();
		const FInstanceHandle RootHandle = Template.GetRootInstanceHandle();
		if (TopLevelSequence == InnerSequence)
		{
			return RootHandle;
		}

		// Find the instance playing the inner sequence, whatever depth it ended up at.
		const FInstanceRegistry* Registry = Template.GetEntitySystemLinker()->GetInstanceRegistry();
		for (const FSequenceInstance& Instance : Registry->GetSparseInstances())
		{
			const TSharedRef<const FSharedPlaybackState> State = Instance.GetSharedPlaybackState();
			if (State->GetSequence(Instance.GetSequenceID()) == InnerSequence)
			{
				return Instance.GetInstanceHandle();
			}
		}
		return RootHandle;
	}

	/**
	 * Names the inner sequence for the bake entry points. Resolved from the compiled hierarchy rather
	 * than a live instance, so it stays usable with the playhead outside the sub-section.
	 */
	UE::MovieScene::AnimMixerBakeEvaluation::FBakeSequenceRef GetMixerSequenceRef() const
	{
		using namespace UE::MovieScene;

		FMovieSceneRootEvaluationTemplateInstance& Template = Player->GetEvaluationTemplate();

		AnimMixerBakeEvaluation::FBakeSequenceRef SequenceRef;
		SequenceRef.RootInstanceHandle = Template.GetRootInstanceHandle();

		if (TopLevelSequence == InnerSequence)
		{
			return SequenceRef;
		}

		if (const FMovieSceneSequenceHierarchy* Hierarchy = Template.GetHierarchy())
		{
			for (const TPair<FMovieSceneSequenceID, FMovieSceneSubSequenceData>& Pair : Hierarchy->AllSubSequenceData())
			{
				if (Pair.Value.GetSequence() == InnerSequence)
				{
					SequenceRef.SequenceID = Pair.Key;
					break;
				}
			}
		}
		return SequenceRef;
	}

	/** Accumulated offsets sampled at every loop boundary plus the section start, in inner ticks. */
	TArray<FTransform> SampleCache() const
	{
		TArray<FTransform> Samples;
		for (int32 Loop = 0; Loop <= NumLoops; ++Loop)
		{
			// One tick past the boundary, so the sample sees the entry the boundary produced.
			const FFrameTime SampleTime(FFrameNumber(Loop * TicksPerLoop + 1));
			Samples.Add(RootMotionSection->GetAnimSpaceAccumulatedOffsetAt(SampleTime));
		}
		return Samples;
	}

	void Teardown()
	{
		if (Player)
		{
			Player->Stop();
			Player->GetEvaluationTemplate().TearDown();
			Player = nullptr;
		}
	}

private:
	ULevelSequence* MakeWrapper(
		UMovieSceneSequence* Inner,
		int32 StartTick,
		int32 DurationTicks,
		int32 TickResolution,
		const FSubSequenceLayout* Layout)
	{
		ULevelSequence* Wrapper = NewObject<ULevelSequence>(GetTransientPackage(), NAME_None, RF_Transient);
		Wrapper->Initialize();

		UMovieScene* WrapperMovieScene = Wrapper->GetMovieScene();
		WrapperMovieScene->SetDisplayRate(FFrameRate(DisplayRate, 1));
		WrapperMovieScene->SetTickResolutionDirectly(FFrameRate(TickResolution, 1));
		WrapperMovieScene->SetPlaybackRange(FFrameNumber(0), StartTick + DurationTicks);

		UMovieSceneSubTrack* SubTrack = WrapperMovieScene->AddTrack<UMovieSceneSubTrack>();
		UMovieSceneSubSection* NewSubSection = SubTrack->AddSequence(Inner, FFrameNumber(StartTick), DurationTicks);
		if (!NewSubSection)
		{
			FailureReason = TEXT("The sub-section could not be added to the wrapper sequence.");
			return nullptr;
		}

		// Remember the one wrapping the mixer's own sequence; that is what a Sequencer focuses into.
		if (Inner == InnerSequence)
		{
			SubSection = NewSubSection;
		}

		if (Layout)
		{
			NewSubSection->Parameters.StartFrameOffset = FFrameNumber(Layout->StartFrameOffsetFrames);
			NewSubSection->Parameters.bCanLoop = Layout->bCanLoop;

			if (Layout->PlayRateCurve)
			{
				NewSubSection->Parameters.TimeScale.Set(Layout->PlayRateCurve);
			}
			else
			{
				NewSubSection->Parameters.TimeScale.Set(Layout->TimeScale);
			}
		}

		return Wrapper;
	}
};

/** Cache samples must agree entry for entry, since both runs describe the same inner timeline. */
static void CompareCaches(
	FAutomationTestBase& Test,
	const TArray<FTransform>& RootRun,
	const TArray<FTransform>& SubRun,
	const TCHAR* CaseName)
{
	constexpr double PositionTolerance = 0.05;

	if (!Test.TestEqual(
		FString::Printf(TEXT("%s: cache sample count"), CaseName),
		SubRun.Num(), RootRun.Num()))
	{
		return;
	}

	// A cache of nothing but identity would compare equal while proving nothing, so require the
	// root run to have actually accumulated something first.
	bool bRootRunAccumulated = false;
	for (const FTransform& Sample : RootRun)
	{
		if (!Sample.GetTranslation().IsNearlyZero())
		{
			bRootRunAccumulated = true;
			break;
		}
	}
	Test.TestTrue(
		FString::Printf(TEXT("%s: the root-sequence run accumulated a non-zero offset"), CaseName),
		bRootRunAccumulated);

	for (int32 Index = 0; Index < RootRun.Num(); ++Index)
	{
		const FVector RootTranslation = RootRun[Index].GetTranslation();
		const FVector SubTranslation = SubRun[Index].GetTranslation();

		// Rotation is not asserted on directly, but a wrong anchor shows up there first, so log it
		// alongside a mismatch rather than leaving only the translation to diagnose from.
		if (!SubTranslation.Equals(RootTranslation, PositionTolerance))
		{
			Test.AddInfo(FString::Printf(
				TEXT("%s: sample %d root rotation=(%s) sub rotation=(%s)"),
				CaseName, Index,
				*RootRun[Index].GetRotation().Rotator().ToString(),
				*SubRun[Index].GetRotation().Rotator().ToString()));
		}

		Test.TestTrue(
			FString::Printf(
				TEXT("%s: accumulated offset at loop %d matches the root-sequence run (root %s, sub %s)"),
				CaseName, Index, *RootTranslation.ToString(), *SubTranslation.ToString()),
			SubTranslation.Equals(RootTranslation, PositionTolerance));
	}
}

/**
 * Per-case variation. ConfigureInner runs against both the baseline and the nested run, so the two
 * describe the same inner sequence; Rebuild lets a case choose where the playhead sits when the
 * cache is built.
 */
struct FCaseHooks
{
	TFunction<void(FRootMotionSubSequenceFixture&)> ConfigureInner;
	TFunction<void(FRootMotionSubSequenceFixture&)> Rebuild;
};

/** Builds and rebuilds one run, returning false and reporting on setup failure. */
static bool PrepareRun(
	FAutomationTestBase& Test,
	FRootMotionSubSequenceFixture& Fixture,
	const FSubSequenceLayout* Layout,
	const FCaseHooks& Hooks,
	const TCHAR* CaseName,
	const TCHAR* RunName)
{
	const int32 InnerTickRes = Layout ? Layout->InnerTickResolution : FRootMotionSubSequenceFixture::InnerTickResolution;
	if (!Fixture.SetupInner(InnerTickRes))
	{
		Test.AddError(FString::Printf(TEXT("%s: %s setup failed: %s"), CaseName, RunName, *Fixture.FailureReason));
		return false;
	}
	if (Hooks.ConfigureInner)
	{
		Hooks.ConfigureInner(Fixture);
	}
	if (Layout && !Fixture.Nest(*Layout))
	{
		Test.AddError(FString::Printf(TEXT("%s: %s nesting failed: %s"), CaseName, RunName, *Fixture.FailureReason));
		return false;
	}
	if (!Fixture.StartPlayer())
	{
		Test.AddError(FString::Printf(TEXT("%s: %s player failed: %s"), CaseName, RunName, *Fixture.FailureReason));
		return false;
	}

	if (Hooks.Rebuild)
	{
		Hooks.Rebuild(Fixture);
	}
	else
	{
		Fixture.RebuildCache();
	}
	return true;
}

/** Runs one layout against a root-sequence baseline. */
static void RunCacheComparison(
	FAutomationTestBase& Test,
	const FSubSequenceLayout& Layout,
	const TCHAR* CaseName,
	const FCaseHooks& Hooks = {})
{
	TArray<FTransform> RootRun;
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!PrepareRun(Test, Fixture, nullptr, Hooks, CaseName, TEXT("root baseline")))
		{
			return;
		}
		RootRun = Fixture.SampleCache();
		Fixture.Teardown();
	}

	TArray<FTransform> SubRun;
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!PrepareRun(Test, Fixture, &Layout, Hooks, CaseName, TEXT("sub-sequence")))
		{
			return;
		}
		SubRun = Fixture.SampleCache();
		Fixture.Teardown();
	}

	CompareCaches(Test, RootRun, SubRun, CaseName);
}

/**
 * Asserts the actor advances smoothly. A mis-timed loop delta shows up as one step far larger than
 * the rest, which is exactly what "it teleports at the loop points" looks like.
 */
static void CheckActorPathIsSmooth(FAutomationTestBase& Test, const TArray<FVector>& Path, const TCHAR* CaseName)
{
	if (!Test.TestTrue(
		FString::Printf(TEXT("%s: the actor path has enough samples to judge"), CaseName),
		Path.Num() >= 8))
	{
		return;
	}

	TArray<double> Steps;
	Steps.Reserve(Path.Num() - 1);
	for (int32 Index = 1; Index < Path.Num(); ++Index)
	{
		Steps.Add((Path[Index] - Path[Index - 1]).Size());
	}

	TArray<double> Sorted = Steps;
	Sorted.Sort();
	const double MedianStep = Sorted[Sorted.Num() / 2];

	// A still actor would make every step zero and pass trivially.
	if (!Test.TestTrue(
		FString::Printf(TEXT("%s: the actor actually moved (median step %.3f)"), CaseName, MedianStep),
		MedianStep > 0.1))
	{
		return;
	}

	double LargestStep = 0.0;
	int32 LargestIndex = INDEX_NONE;
	for (int32 Index = 0; Index < Steps.Num(); ++Index)
	{
		if (Steps[Index] > LargestStep)
		{
			LargestStep = Steps[Index];
			LargestIndex = Index;
		}
	}

	// Generous, because a loop boundary lands mid-frame and one step legitimately covers a little
	// more ground than its neighbours. A dropped or mis-timed loop delta is a whole loop of travel,
	// which is far outside this.
	Test.TestTrue(
		FString::Printf(
			TEXT("%s: no step is an outlier (largest %.3f at sample %d, median %.3f)"),
			CaseName, LargestStep, LargestIndex, MedianStep),
		LargestStep < MedianStep * 4.0);
}

} // namespace UE::MovieScene::Tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceBasicTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.Basic",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceBasicTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	FSubSequenceLayout Layout;
	Layout.StartTick = 24000 * 2;

	RunCacheComparison(*this, Layout, TEXT("Basic"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceAtOriginTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.AtOrigin",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceAtOriginTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// Nested but with the two time spaces coinciding, which separates "nesting is handled" from
	// "the offset is handled" when a case above it fails.
	FSubSequenceLayout Layout;
	Layout.StartTick = 0;

	RunCacheComparison(*this, Layout, TEXT("AtOrigin"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceStartOffsetTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.StartOffset",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceStartOffsetTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// Trimming the front of the inner sequence makes the two spaces differ by something other than
	// the sub-section's start, so an implementation that only subtracts the start still fails.
	FSubSequenceLayout Layout;
	Layout.StartTick = 24000;
	Layout.StartFrameOffsetFrames = 7;

	RunCacheComparison(*this, Layout, TEXT("StartOffset"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceTimeScaleTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.TimeScale",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceTimeScaleTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// A fractional rate is deliberate: halves and doubles can pass while a scale factor is being
	// applied in the wrong direction or dropped on a rounding path.
	const double Rates[] = { 0.5, 2.0, 0.37 };
	for (double Rate : Rates)
	{
		FSubSequenceLayout Layout;
		Layout.StartTick = 24000;
		Layout.TimeScale = Rate;

		RunCacheComparison(*this, Layout, *FString::Printf(TEXT("TimeScale %.2f"), Rate));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceTickResolutionTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.TickResolutionMismatch",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceTickResolutionTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// The bake builds its context at the root's frame rate, so a differing inner resolution scales
	// every converted time. That shows up as drift growing per loop rather than a constant shift.
	FSubSequenceLayout Layout;
	Layout.StartTick = 60000;
	Layout.OuterTickResolution = 60000;
	Layout.InnerTickResolution = 12000;

	RunCacheComparison(*this, Layout, TEXT("TickResolutionMismatch"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceNestedTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.NestedTwoLevels",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceNestedTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// The inverse walks the whole stack, so one level working does not show the recursion does.
	FSubSequenceLayout Layout;
	Layout.StartTick = 24000;
	Layout.bNestTwice = true;

	RunCacheComparison(*this, Layout, TEXT("NestedTwoLevels"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceLoopingTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.LoopingSubSection",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceLoopingTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// A looping sub-section is the case where one inner time has several root solutions. The cache
	// describes the inner timeline, which restarts on each outer loop, so it must still match the
	// root-sequence run.
	FSubSequenceLayout Layout;
	Layout.StartTick = 24000;
	Layout.bCanLoop = true;

	// bCanLoop replays the inner range within the section's length, so the section has to be longer
	// than that range for a second pass to exist at all.
	Layout.DurationMultiplier = 2;

	RunCacheComparison(*this, Layout, TEXT("LoopingSubSection"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequencePlayRateCurveTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.PlayRateCurveWarp",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequencePlayRateCurveTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// A non-linear warp routes the inverse through the curve's integral rather than a scale factor.
	UMovieScenePlayRateCurve* Curve = NewObject<UMovieScenePlayRateCurve>(GetTransientPackage(), NAME_None, RF_Transient);
	Curve->PlayRate.Domain = UE::MovieScene::ETimeWarpChannelDomain::PlayRate;

	// Ramps from slow to fast, so no constant rate reproduces it.
	TArray<FFrameNumber> Times = { FFrameNumber(0), FFrameNumber(24000 * 3) };
	TArray<FMovieSceneDoubleValue> Values = { FMovieSceneDoubleValue(0.5), FMovieSceneDoubleValue(1.5) };
	Values[0].InterpMode = RCIM_Linear;
	Values[1].InterpMode = RCIM_Linear;
	Curve->PlayRate.Set(Times, Values);

	FSubSequenceLayout Layout;
	Layout.StartTick = 24000;
	Layout.PlayRateCurve = Curve;

	RunCacheComparison(*this, Layout, TEXT("PlayRateCurveWarp"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceRebuildPlayheadTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.RebuildPlayheadPosition",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceRebuildPlayheadTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// The breadcrumb trail comes from the previous flush's context, one frame stale at worst. These
	// place the playhead where staleness would matter most: exactly on a loop boundary, and right
	// after a jump. The cache describes the whole timeline either way, so it must not move.
	FSubSequenceLayout Layout;
	Layout.StartTick = 24000 * 2;

	{
		FCaseHooks Hooks;
		Hooks.Rebuild = [](FRootMotionSubSequenceFixture& Fixture)
		{
			Fixture.RebuildCacheAt(Fixture.RootTickInsideInner);
		};
		RunCacheComparison(*this, Layout, TEXT("RebuildMidRange"), Hooks);
	}

	{
		FCaseHooks Hooks;
		Hooks.Rebuild = [](FRootMotionSubSequenceFixture& Fixture)
		{
			// The nested run's sub-section starts two loops in, so this is a boundary in both runs.
			Fixture.RebuildCacheAt(FRootMotionSubSequenceFixture::InnerTickResolution * 2);
		};
		RunCacheComparison(*this, Layout, TEXT("RebuildOnLoopBoundary"), Hooks);
	}

	{
		FCaseHooks Hooks;
		Hooks.Rebuild = [](FRootMotionSubSequenceFixture& Fixture)
		{
			// Jump the playhead a long way, then rebuild without settling first.
			Fixture.EvaluateAt(0);
			Fixture.EvaluateAt(Fixture.RootTickInsideInner + FRootMotionSubSequenceFixture::InnerTickResolution);
			Fixture.RebuildCacheAt(Fixture.RootTickInsideInner);
		};
		RunCacheComparison(*this, Layout, TEXT("RebuildAfterJump"), Hooks);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceLoopingRebuildTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.RebuildOnSecondOuterLoop",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceLoopingRebuildTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// A looping sub-section is where one inner time has several root solutions, so rebuilding while
	// on a later outer iteration is the case where the breadcrumb trail decides which one is picked.
	FSubSequenceLayout Layout;
	Layout.StartTick = 24000;
	Layout.bCanLoop = true;

	// Twice the inner range, so there genuinely is a second pass to rebuild during. With the
	// multiplier applied, RootTickInsideInner lands at the start of that second pass.
	Layout.DurationMultiplier = 2;

	FCaseHooks Hooks;
	Hooks.Rebuild = [](FRootMotionSubSequenceFixture& Fixture)
	{
		Fixture.RebuildCacheAt(Fixture.RootTickInsideInner + Fixture.TicksPerLoop / 2);
	};

	RunCacheComparison(*this, Layout, TEXT("RebuildOnSecondOuterLoop"), Hooks);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceReverseTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.ReversePlayback",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceReverseTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// Solving backwards relies on the inverse's direction flags, which forward playback never
	// exercises. Walking the playhead down before the rebuild leaves a trail taken in reverse.
	FSubSequenceLayout Layout;
	Layout.StartTick = 24000 * 2;

	FCaseHooks Hooks;
	Hooks.Rebuild = [](FRootMotionSubSequenceFixture& Fixture)
	{
		Fixture.SampleActorPath(true);
		Fixture.RebuildCacheAt(Fixture.RootTickInsideInner);
	};

	RunCacheComparison(*this, Layout, TEXT("ReversePlayback"), Hooks);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceKeepStateTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.KeepState",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceKeepStateTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// Keep-state adds an end-of-section entry, which is baked at a different time from the loop
	// boundaries and so converts separately.
	FSubSequenceLayout Layout;
	Layout.StartTick = 24000;

	FCaseHooks Hooks;
	Hooks.ConfigureInner = [](FRootMotionSubSequenceFixture& Fixture)
	{
		if (UMovieSceneRootMotionSettingsDecoration* Settings = Fixture.GetAnimSectionSettings())
		{
			Settings->KeepStateChannel.SetDefault(static_cast<uint8>(EMovieSceneRootMotionKeepState::KeepState));
		}
	};

	RunCacheComparison(*this, Layout, TEXT("KeepState"), Hooks);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceChainedSectionsTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.ChainedSections",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceChainedSectionsTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// A following AccumulatedOffset section chains off the first one's end, which adds a
	// cross-section anchor entry to the cache on top of the loop boundaries.
	FSubSequenceLayout Layout;
	Layout.StartTick = 24000;

	FCaseHooks Hooks;
	Hooks.ConfigureInner = [](FRootMotionSubSequenceFixture& Fixture)
	{
		if (UMovieSceneRootMotionSettingsDecoration* Settings = Fixture.GetAnimSectionSettings())
		{
			Settings->KeepStateChannel.SetDefault(static_cast<uint8>(EMovieSceneRootMotionKeepState::KeepState));
		}
		Fixture.AddFollowingSection(EMovieSceneRootMotionTransformMode::AccumulatedOffset);
	};

	RunCacheComparison(*this, Layout, TEXT("ChainedSections"), Hooks);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceOverrideModeTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.OverrideModeSkipsCache",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceOverrideModeTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// Override opts out of accumulation entirely. Both runs should agree that there is nothing
	// cached, which guards against the conversion inventing entries where the feature is off.
	FRootMotionSubSequenceFixture Fixture;
	FSubSequenceLayout Layout;
	Layout.StartTick = 24000;

	if (!Fixture.SetupInner())
	{
		AddError(FString::Printf(TEXT("OverrideModeSkipsCache: setup failed: %s"), *Fixture.FailureReason));
		return true;
	}
	if (UMovieSceneRootMotionSettingsDecoration* Settings = Fixture.GetAnimSectionSettings())
	{
		Settings->TransformMode.SetDefault(static_cast<uint8>(EMovieSceneRootMotionTransformMode::Override));
	}
	if (!Fixture.Nest(Layout) || !Fixture.StartPlayer())
	{
		AddError(FString::Printf(TEXT("OverrideModeSkipsCache: setup failed: %s"), *Fixture.FailureReason));
		return true;
	}
	Fixture.RebuildCache();

	for (const FTransform& Sample : Fixture.SampleCache())
	{
		TestTrue(
			TEXT("OverrideModeSkipsCache: Override mode leaves no accumulated offset"),
			Sample.Equals(FTransform::Identity));
	}

	Fixture.Teardown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceActorPathTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.ActorPathIsSmooth",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceActorPathTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// The cache comparisons stop at the cache. This walks the playhead and reads the actor, which is
	// the observable behind the original report: smooth walking, then a jump at each loop point.
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("ActorPathIsSmooth root: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		CheckActorPathIsSmooth(*this, Fixture.SampleActorPath(false), TEXT("ActorPath root sequence"));
		Fixture.Teardown();
	}

	{
		FSubSequenceLayout Layout;
		Layout.StartTick = 24000 * 2;

		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.Nest(Layout) || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("ActorPathIsSmooth sub: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		CheckActorPathIsSmooth(*this, Fixture.SampleActorPath(false), TEXT("ActorPath sub-sequence"));
		Fixture.Teardown();
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceBakeRangeTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.EvaluateRange",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceBakeRangeTest::RunTest(const FString&)
{
	using namespace UE::MovieScene;
	using namespace UE::MovieScene::Tests;
	using namespace UE::MovieScene::AnimMixerBakeEvaluation;

	// EvaluateRange converts every sample individually and keeps one entry per sample. This is the
	// path bake-to-anim-sequence and the trails use, so it is covered directly rather than through
	// the editor widgets that call it.
	constexpr int32 NumSamples = 16;

	auto SampleRange = [](FRootMotionSubSequenceFixture& Fixture, TArray<FTransform>& OutRoots, TArray<FFrameTime>& OutTimes)
	{
		UMovieSceneEntitySystemLinker* Linker = Fixture.Player->GetEvaluationTemplate().GetEntitySystemLinker();

		const FFrameTime Step(FFrameNumber(Fixture.TicksPerLoop * FRootMotionSubSequenceFixture::NumLoops / NumSamples));
		TArray<FBakeResult> Results = EvaluateRange(
			Linker, Fixture.GetMixerSequenceRef(), Fixture.MixerTrack, FFrameTime(FFrameNumber(0)), Step, NumSamples);

		for (const FBakeResult& Result : Results)
		{
			OutRoots.Add(Result.RootMotionTransform);
			OutTimes.Add(Result.Time);
		}
	};

	TArray<FTransform> RootRoots;
	TArray<FFrameTime> RootTimes;
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("EvaluateRange root: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		SampleRange(Fixture, RootRoots, RootTimes);
		Fixture.Teardown();
	}

	TArray<FTransform> SubRoots;
	TArray<FFrameTime> SubTimes;
	{
		FSubSequenceLayout Layout;
		Layout.StartTick = 24000 * 2;

		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.Nest(Layout) || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("EvaluateRange sub: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		SampleRange(Fixture, SubRoots, SubTimes);
		Fixture.Teardown();
	}

	if (!TestEqual(TEXT("EvaluateRange: one result per requested sample"), SubRoots.Num(), NumSamples))
	{
		return true;
	}
	TestEqual(TEXT("EvaluateRange: the baseline produced the same number of samples"), RootRoots.Num(), SubRoots.Num());

	for (int32 Index = 0; Index < SubRoots.Num() && Index < RootRoots.Num(); ++Index)
	{
		TestEqual(
			FString::Printf(TEXT("EvaluateRange: sample %d is reported in the caller's time space"), Index),
			SubTimes[Index].FrameNumber.Value, RootTimes[Index].FrameNumber.Value);

		TestTrue(
			FString::Printf(
				TEXT("EvaluateRange: sample %d root motion matches the baseline (root %s, sub %s)"),
				Index,
				*RootRoots[Index].GetTranslation().ToString(),
				*SubRoots[Index].GetTranslation().ToString()),
			SubRoots[Index].GetTranslation().Equals(RootRoots[Index].GetTranslation(), 0.05));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceEditorBakeTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.EditorBakeToAnimSequence",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceEditorBakeTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// Drives the real editor entry point through a real Sequencer, once with the mixer's sequence
	// as the root and once drilled into it as a sub-section. The exported animation is the user
	// visible artifact, so comparing the two covers the whole path rather than its pieces.
	auto Export = [](FRootMotionSubSequenceFixture& Fixture, bool bFocusSubSection, TArray<FVector>& OutRootTrack) -> bool
	{
		TSharedPtr<ISequencer> Sequencer = Fixture.CreateSequencer(bFocusSubSection);
		if (!Sequencer)
		{
			return false;
		}

		UAnimSequence* Baked = NewObject<UAnimSequence>(GetTransientPackage(), NAME_None, RF_Transient);
		Baked->SetSkeleton(Fixture.Actor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset()->GetSkeleton());

		UAnimSeqExportOption* Options = NewObject<UAnimSeqExportOption>(GetTransientPackage(), NAME_None, RF_Transient);
		Options->bTransactRecording = false;

		const bool bExported = UE::Sequencer::AnimMixerBake::ExportMixerToAnimSequence(
			Sequencer, Baked, Options, Fixture.Actor->GetSkeletalMeshComponent(), Fixture.MixerTrack);

		Sequencer->Close();
		if (!bExported)
		{
			Fixture.FailureReason = TEXT("ExportMixerToAnimSequence reported failure.");
			return false;
		}

		const IAnimationDataModel* Model = Baked->GetDataModel();
		if (!Model)
		{
			Fixture.FailureReason = TEXT("The exported animation has no data model.");
			return false;
		}

		TArray<FName> TrackNames;
		Model->GetBoneTrackNames(TrackNames);
		if (TrackNames.Num() == 0)
		{
			Fixture.FailureReason = TEXT("The exported animation has no bone tracks.");
			return false;
		}

		TArray<FTransform> RootTransforms;
		Model->GetBoneTrackTransforms(TrackNames[0], RootTransforms);
		for (const FTransform& Key : RootTransforms)
		{
			OutRootTrack.Add(Key.GetTranslation());
		}
		return true;
	};

	TArray<FVector> RootRun;
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("EditorBake root: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!Export(Fixture, false, RootRun))
		{
			AddError(FString::Printf(TEXT("EditorBake root: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.Teardown();
	}

	TArray<FVector> SubRun;
	{
		FSubSequenceLayout Layout;
		Layout.StartTick = 24000 * 2;

		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.Nest(Layout) || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("EditorBake sub: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!Export(Fixture, true, SubRun))
		{
			AddError(FString::Printf(TEXT("EditorBake sub: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.Teardown();
	}

	if (!TestEqual(TEXT("EditorBake: both exports have the same key count"), SubRun.Num(), RootRun.Num()))
	{
		return true;
	}

	// An export of nothing but the origin would compare equal while proving nothing.
	bool bMoved = false;
	for (const FVector& Key : RootRun)
	{
		if (!Key.IsNearlyZero())
		{
			bMoved = true;
			break;
		}
	}
	TestTrue(TEXT("EditorBake: the baseline export contains root motion"), bMoved);

	double LargestDelta = 0.0;
	int32 WorstKey = INDEX_NONE;
	for (int32 Index = 0; Index < RootRun.Num(); ++Index)
	{
		const double Delta = (SubRun[Index] - RootRun[Index]).Size();
		if (Delta > LargestDelta)
		{
			LargestDelta = Delta;
			WorstKey = Index;
		}
	}

	if (RootRun.Num() >= 3)
	{
		// A dropped final sample shows up as the key snapping back towards the reference pose,
		// which is a far bigger jump than the per-frame step either run is taking.
		const int32 Last = RootRun.Num() - 1;
		const double StepBefore = (RootRun[Last - 1] - RootRun[Last - 2]).Size();
		const double Tolerance = FMath::Max(StepBefore * 2.0, 1.0);

		TestTrue(
			FString::Printf(
				TEXT("EditorBake: the sub-sequence's final key stays continuous (%s after %s, per-frame step %.3f)"),
				*SubRun[Last].ToString(), *SubRun[Last - 1].ToString(), StepBefore),
			(SubRun[Last] - SubRun[Last - 1]).Size() <= Tolerance);
	}

	if (LargestDelta >= 0.05)
	{
		for (int32 Index = FMath::Max(0, RootRun.Num() - 4); Index < RootRun.Num(); ++Index)
		{
			AddInfo(FString::Printf(
				TEXT("EditorBake: key %3d root=(%s) sub=(%s)"),
				Index, *RootRun[Index].ToString(), *SubRun[Index].ToString()));
		}
	}

	TestTrue(
		FString::Printf(
			TEXT("EditorBake: the sub-sequence export matches the baseline (largest delta %.3f at key %d of %d)"),
			LargestDelta, WorstKey, RootRun.Num()),
		LargestDelta < 0.05);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceScriptingRecenterTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.ScriptingRecenterRootTransform",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceScriptingRecenterTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// Re-center is the entry point an animator drives by hand, and the only one that resolves its
	// sequencer from the global current-sequencer rather than taking one. Registering the test's
	// sequencer there lets the real function run. It is invoked by reflection, which is also how
	// Blueprint and Python reach it, so no module dependency on the scripting layer is needed.
	UClass* ExtensionClass = FindObject<UClass>(
		nullptr, TEXT("/Script/MovieSceneAnimMixerScripting.MovieSceneRootMotionDecorationExtensions"));
	if (!ExtensionClass)
	{
		AddError(TEXT("ScriptingRecenter: the scripting extension class is not loaded."));
		return true;
	}
	UFunction* Function = ExtensionClass->FindFunctionByName(TEXT("RecenterRootTransform"));
	if (!Function)
	{
		AddError(TEXT("ScriptingRecenter: RecenterRootTransform was not found on the extension class."));
		return true;
	}

	struct FRecenterParams
	{
		UMovieSceneRootMotionSettingsDecoration* Settings = nullptr;
		UMovieSceneSection* Section = nullptr;
		bool bReturnValue = false;
	};

	// The same instant inside the animation in both runs, expressed in each one's root space.
	const int32 InnerTick = 24000 + 24000 / 3;
	const int32 SubStartTick = 24000 * 2;

	auto Recenter = [ExtensionClass, Function](
		FRootMotionSubSequenceFixture& Fixture, bool bFocusSubSection, int32 RootTick, FVector& OutOrigin) -> bool
	{
		TSharedPtr<ISequencer> Sequencer = Fixture.CreateSequencer(bFocusSubSection);
		if (!Sequencer)
		{
			return false;
		}

		ULevelSequenceEditorBlueprintLibrary::SetSequencer(Sequencer.ToSharedRef());
		Sequencer->SetGlobalTime(FFrameTime(FFrameNumber(RootTick)));
		Sequencer->ForceEvaluate();

		UMovieSceneRootMotionSettingsDecoration* Settings =
			Fixture.AnimSection->FindDecoration<UMovieSceneRootMotionSettingsDecoration>();
		Settings->RootOriginLocation = FVector::ZeroVector;

		FRecenterParams Params;
		Params.Settings = Settings;
		Params.Section = Fixture.AnimSection;
		ExtensionClass->GetDefaultObject()->ProcessEvent(Function, &Params);

		OutOrigin = Settings->RootOriginLocation;

		ULevelSequenceEditorBlueprintLibrary::SetSequencer(Sequencer.ToSharedRef());
		Sequencer->Close();

		if (!Params.bReturnValue)
		{
			Fixture.FailureReason = TEXT("RecenterRootTransform reported failure.");
			return false;
		}
		return true;
	};

	FVector RootOrigin;
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("ScriptingRecenter root: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!Recenter(Fixture, false, InnerTick, RootOrigin))
		{
			AddError(FString::Printf(TEXT("ScriptingRecenter root: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.Teardown();
	}

	FVector SubOrigin;
	{
		FSubSequenceLayout Layout;
		Layout.StartTick = SubStartTick;

		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.Nest(Layout) || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("ScriptingRecenter sub: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!Recenter(Fixture, true, SubStartTick + InnerTick, SubOrigin))
		{
			AddError(FString::Printf(TEXT("ScriptingRecenter sub: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.Teardown();
	}

	TestTrue(
		FString::Printf(TEXT("ScriptingRecenter: the baseline origin is non-zero (%s)"), *RootOrigin.ToString()),
		!RootOrigin.IsNearlyZero());

	TestTrue(
		FString::Printf(
			TEXT("ScriptingRecenter: the sub-sequence origin matches the baseline (root %s, sub %s)"),
			*RootOrigin.ToString(), *SubOrigin.ToString()),
		SubOrigin.Equals(RootOrigin, 0.05));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceEditModePoseTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.EditorEditModePose",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceEditModePoseTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// The edit mode's pose cache is what positions the gizmo and draws the section's skeleton, and
	// it bakes through the same entry point. Render is its only production caller and needs a live
	// scene view, so the evaluation is driven directly.
	auto EvaluatePose = [](FRootMotionSubSequenceFixture& Fixture, bool bFocusSubSection, FTransform& OutRootMotion) -> bool
	{
		TSharedPtr<ISequencer> Sequencer = Fixture.CreateSequencer(bFocusSubSection);
		if (!Sequencer)
		{
			return false;
		}

		UAnimationMixerTrackEditMode* EditMode =
			NewObject<UAnimationMixerTrackEditMode>(GetTransientPackage(), NAME_None, RF_Transient);
		EditMode->SetSequencer(Sequencer);

		// A frame well inside the second loop, so a mistimed bake lands on a different pose.
		const FFrameNumber Frame(Fixture.TicksPerLoop + Fixture.TicksPerLoop / 3);

		UAnimationMixerTrackEditMode::FCachedSectionPose& Pose = EditMode->GetOrEvaluateSectionPose(
			Fixture.AnimSection, Fixture.MixerTrack, Fixture.Actor->GetSkeletalMeshComponent(), Frame);

		OutRootMotion = Pose.RootMotionTransform;
		const bool bValid = Pose.RefPoseHandle.IsValid();

		Sequencer->Close();
		if (!bValid)
		{
			Fixture.FailureReason = TEXT("The edit mode produced no usable pose.");
			return false;
		}
		return true;
	};

	FTransform RootPose;
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("EditModePose root: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!EvaluatePose(Fixture, false, RootPose))
		{
			AddError(FString::Printf(TEXT("EditModePose root: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.Teardown();
	}

	FTransform SubPose;
	{
		FSubSequenceLayout Layout;
		Layout.StartTick = 24000 * 2;

		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.Nest(Layout) || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("EditModePose sub: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!EvaluatePose(Fixture, true, SubPose))
		{
			AddError(FString::Printf(TEXT("EditModePose sub: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.Teardown();
	}

	TestTrue(
		FString::Printf(TEXT("EditModePose: the baseline pose has root motion (%s)"), *RootPose.GetTranslation().ToString()),
		!RootPose.GetTranslation().IsNearlyZero());

	TestTrue(
		FString::Printf(
			TEXT("EditModePose: the sub-sequence pose matches the baseline (root %s, sub %s)"),
			*RootPose.GetTranslation().ToString(), *SubPose.GetTranslation().ToString()),
		SubPose.GetTranslation().Equals(RootPose.GetTranslation(), 0.05));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceEditorTrailTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.EditorRootMotionTrail",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceEditorTrailTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;

	// The root motion trail is what the animator sees drawn in the viewport, and it bakes through
	// the same entry points. Driving the real hierarchy over a real Sequencer covers both of its
	// bake sites - the per-frame one and the batched re-bake.
	auto SampleTrail = [](FRootMotionSubSequenceFixture& Fixture, bool bFocusSubSection, TArray<FVector>& OutPath) -> bool
	{
		TSharedPtr<ISequencer> Sequencer = Fixture.CreateSequencer(bFocusSubSection);
		if (!Sequencer)
		{
			return false;
		}

		UE::Sequencer::FAnimMixerTrailHierarchy Hierarchy(Sequencer);
		Hierarchy.Initialize();
		Hierarchy.RequestRebakeAll();
		Hierarchy.Update();

		bool bFoundTrail = false;
		for (const TPair<FGuid, TUniquePtr<UE::SequencerAnimTools::FTrail>>& Pair : Hierarchy.GetAllTrails())
		{
			UE::Sequencer::FMixerRootMotionTrail* Trail =
				static_cast<UE::Sequencer::FMixerRootMotionTrail*>(Pair.Value.Get());
			if (!Trail)
			{
				continue;
			}
			TSharedPtr<UE::AIE::FArrayOfTransforms>& Transforms = Trail->GetCalculatedTransforms();
			if (!Transforms.IsValid())
			{
				continue;
			}
			for (const FTransform& Transform : Transforms->Transforms)
			{
				OutPath.Add(Transform.GetTranslation());
			}
			bFoundTrail = true;
			break;
		}

		Hierarchy.Destroy();
		Sequencer->Close();

		if (!bFoundTrail)
		{
			Fixture.FailureReason = TEXT("The trail hierarchy produced no mixer root motion trail.");
			return false;
		}
		return true;
	};

	TArray<FVector> RootRun;
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("EditorTrail root: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!SampleTrail(Fixture, false, RootRun))
		{
			AddError(FString::Printf(TEXT("EditorTrail root: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.Teardown();
	}

	TArray<FVector> SubRun;
	{
		FSubSequenceLayout Layout;
		Layout.StartTick = 24000 * 2;

		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.Nest(Layout) || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("EditorTrail sub: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!SampleTrail(Fixture, true, SubRun))
		{
			AddError(FString::Printf(TEXT("EditorTrail sub: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.Teardown();
	}

	if (!TestEqual(TEXT("EditorTrail: both trails have the same sample count"), SubRun.Num(), RootRun.Num()))
	{
		return true;
	}

	bool bMoved = false;
	for (const FVector& Point : RootRun)
	{
		if (!Point.IsNearlyZero())
		{
			bMoved = true;
			break;
		}
	}
	TestTrue(TEXT("EditorTrail: the baseline trail contains motion"), bMoved);

	double LargestDelta = 0.0;
	int32 WorstSample = INDEX_NONE;
	for (int32 Index = 0; Index < RootRun.Num(); ++Index)
	{
		const double Delta = (SubRun[Index] - RootRun[Index]).Size();
		if (Delta > LargestDelta)
		{
			LargestDelta = Delta;
			WorstSample = Index;
		}
	}

	TestTrue(
		FString::Printf(
			TEXT("EditorTrail: the sub-sequence trail matches the baseline (largest delta %.3f at sample %d of %d)"),
			LargestDelta, WorstSample, RootRun.Num()),
		LargestDelta < 0.05);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceSequenceChoiceTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.SequenceChoice",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceSequenceChoiceTest::RunTest(const FString&)
{
	using namespace UE::MovieScene;
	using namespace UE::MovieScene::Tests;
	using namespace UE::MovieScene::AnimMixerBakeEvaluation;

	// Every editor entry point that bakes - bake to anim sequence, the root motion trails, the
	// track edit mode's pose cache, the scripting re-center - reduces to one choice: which instance
	// handle it builds its time space from. They all used to pass the root instance, which is what
	// made them wrong inside a sub-sequence. This pins the consequence of that choice so the call
	// sites cannot quietly regress to it.
	FFrameTime BaselineTime;
	FTransform BaselineRoot;
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("SequenceChoice baseline: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();

		UMovieSceneEntitySystemLinker* Linker = Fixture.Player->GetEvaluationTemplate().GetEntitySystemLinker();

		FBakeFilter Filter;
		Filter.IncludeOnlySections.Add(FObjectKey(Fixture.AnimSection));
		Filter.bSkipRootMotionConversion = true;

		BaselineTime = FFrameTime(FFrameNumber(Fixture.TicksPerLoop + Fixture.TicksPerLoop / 3));
		BaselineRoot = EvaluateAtTime(Linker, Fixture.GetMixerSequenceRef(), Fixture.MixerTrack, BaselineTime, Filter).RootMotionTransform;
		Fixture.Teardown();
	}

	FSubSequenceLayout Layout;
	Layout.StartTick = 24000 * 2;

	FRootMotionSubSequenceFixture Fixture;
	if (!Fixture.SetupInner() || !Fixture.Nest(Layout) || !Fixture.StartPlayer())
	{
		AddError(FString::Printf(TEXT("SequenceChoice: setup failed: %s"), *Fixture.FailureReason));
		return true;
	}
	Fixture.RebuildCache();

	UMovieSceneEntitySystemLinker* Linker = Fixture.Player->GetEvaluationTemplate().GetEntitySystemLinker();
	const FBakeSequenceRef MixerSequence = Fixture.GetMixerSequenceRef();

	FBakeSequenceRef RootSequence;
	RootSequence.RootInstanceHandle = Fixture.Player->GetEvaluationTemplate().GetRootInstanceHandle();

	if (!TestTrue(
			TEXT("SequenceChoice: the mixer's sequence is not the root sequence"),
			MixerSequence.SequenceID != MovieSceneSequenceID::Root))
	{
		return true;
	}

	FBakeFilter Filter;
	Filter.IncludeOnlySections.Add(FObjectKey(Fixture.AnimSection));
	Filter.bSkipRootMotionConversion = true;

	const FTransform ViaMixer = EvaluateAtTime(Linker, MixerSequence, Fixture.MixerTrack, BaselineTime, Filter).RootMotionTransform;
	const FTransform ViaRoot = EvaluateAtTime(Linker, RootSequence, Fixture.MixerTrack, BaselineTime, Filter).RootMotionTransform;

	TestTrue(
		FString::Printf(
			TEXT("SequenceChoice: the mixer's instance reproduces the baseline (%s vs %s)"),
			*ViaMixer.GetTranslation().ToString(), *BaselineRoot.GetTranslation().ToString()),
		ViaMixer.GetTranslation().Equals(BaselineRoot.GetTranslation(), 0.05));

	TestFalse(
		FString::Printf(
			TEXT("SequenceChoice: the root instance does not (%s vs %s)"),
			*ViaRoot.GetTranslation().ToString(), *BaselineRoot.GetTranslation().ToString()),
		ViaRoot.GetTranslation().Equals(BaselineRoot.GetTranslation(), 0.05));

	Fixture.Teardown();
	return true;
}

/**
 * A bake has to give the same pose wherever the playhead is parked, including outside the section
 * that plays the sequence being baked - which is where that sequence has no instance.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequencePlayheadOutsideTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.PlayheadOutsideSection",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequencePlayheadOutsideTest::RunTest(const FString&)
{
	using namespace UE::MovieScene;
	using namespace UE::MovieScene::Tests;
	using namespace UE::MovieScene::AnimMixerBakeEvaluation;

	FSubSequenceLayout Layout;
	Layout.StartTick = 24000 * 2;

	FRootMotionSubSequenceFixture Fixture;
	if (!Fixture.SetupInner() || !Fixture.Nest(Layout) || !Fixture.StartPlayer())
	{
		AddError(FString::Printf(TEXT("PlayheadOutsideSection: setup failed: %s"), *Fixture.FailureReason));
		return true;
	}
	Fixture.RebuildCache();

	UMovieSceneEntitySystemLinker* Linker = Fixture.Player->GetEvaluationTemplate().GetEntitySystemLinker();
	const FBakeSequenceRef SequenceRef = Fixture.GetMixerSequenceRef();

	FBakeFilter Filter;
	Filter.IncludeOnlySections.Add(FObjectKey(Fixture.AnimSection));
	Filter.bSkipRootMotionConversion = true;

	const FFrameTime SampleTime(FFrameNumber(FRootMotionSubSequenceFixture::InnerTickResolution / 2));

	Fixture.EvaluateAt(Fixture.RootTickInsideInner);
	const FTransform Inside =
		EvaluateAtTime(Linker, SequenceRef, Fixture.MixerTrack, SampleTime, Filter).RootMotionTransform;

	// Park the playhead before the sub-section, which tears the inner instance down.
	Fixture.EvaluateAt(0);

	if (!TestFalse(
			TEXT("PlayheadOutsideSection: the inner sequence has no live instance out here"),
			Fixture.GetMixerInstanceHandle() != Fixture.Player->GetEvaluationTemplate().GetRootInstanceHandle()))
	{
		return true;
	}

	const FBakeResult Outside = EvaluateAtTime(Linker, SequenceRef, Fixture.MixerTrack, SampleTime, Filter);

	TestTrue(TEXT("PlayheadOutsideSection: the bake still produces a pose"), Outside.IsValid());

	TestTrue(
		FString::Printf(
			TEXT("PlayheadOutsideSection: same pose as with the playhead inside (%s vs %s)"),
			*Outside.RootMotionTransform.GetTranslation().ToString(), *Inside.GetTranslation().ToString()),
		Outside.RootMotionTransform.GetTranslation().Equals(Inside.GetTranslation(), 0.05));

	Fixture.Teardown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceBoneMatchTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.BoneMatch",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceBoneMatchTest::RunTest(const FString&)
{
	using namespace UE::MovieScene;
	using namespace UE::MovieScene::Tests;

	// Bone matching bakes at section times through the same entry points, so it was wrong in a
	// sub-sequence for the same reason. It takes a plain instance handle rather than a sequencer,
	// so it can be driven directly.
	auto ComputeMatch = [](FRootMotionSubSequenceFixture& Fixture, FMovieSceneBoneMatchData& OutMatch) -> bool
	{
		// Row 1 so the first section sits underneath it, overlapping so there is a pose there to
		// match against at the target's start.
		UMovieSceneSkeletalAnimationSection* Target =
			Fixture.AddFollowingSection(EMovieSceneRootMotionTransformMode::BoneMatch, 1, true);
		if (!Target)
		{
			return false;
		}

		const FReferenceSkeleton& RefSkeleton =
			Fixture.Actor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset()->GetSkeleton()->GetReferenceSkeleton();
		if (RefSkeleton.GetNum() == 0)
		{
			return false;
		}

		FMovieSceneBoneMatchData Settings;
		Settings.BoneName = RefSkeleton.GetBoneName(0);
		Settings.MatchTimeMode = EBoneMatchTimeMode::AtStartOfSelectedSection;
		Settings.bMatchLocationX = true;
		Settings.bMatchLocationY = true;
		Settings.bMatchLocationZ = true;

		AnimMixerBoneMatching::FBoneMatchingContext Context;
		Context.Linker = Fixture.Player->GetEvaluationTemplate().GetEntitySystemLinker();
		Context.SequenceRef = Fixture.GetMixerSequenceRef();
		Context.MixerTrack = Fixture.MixerTrack;
		Context.CurrentTime = FFrameTime(FFrameNumber(Fixture.TicksPerLoop));

		OutMatch = AnimMixerBoneMatching::ComputeBoneMatch(Target, Settings, Context);
		return true;
	};

	FMovieSceneBoneMatchData RootMatch;
	{
		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("BoneMatch root: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!ComputeMatch(Fixture, RootMatch))
		{
			AddError(TEXT("BoneMatch root: the target section could not be built."));
			return true;
		}
		Fixture.Teardown();
	}

	FMovieSceneBoneMatchData SubMatch;
	{
		FSubSequenceLayout Layout;
		Layout.StartTick = 24000 * 2;

		FRootMotionSubSequenceFixture Fixture;
		if (!Fixture.SetupInner() || !Fixture.Nest(Layout) || !Fixture.StartPlayer())
		{
			AddError(FString::Printf(TEXT("BoneMatch sub: setup failed: %s"), *Fixture.FailureReason));
			return true;
		}
		Fixture.RebuildCache();
		if (!ComputeMatch(Fixture, SubMatch))
		{
			AddError(TEXT("BoneMatch sub: the target section could not be built."));
			return true;
		}
		Fixture.Teardown();
	}

	// A match that failed to resolve would compare equal as two identities, so require the baseline
	// to have produced a usable one.
	if (!TestTrue(TEXT("BoneMatch: the baseline produced a valid match"), RootMatch.bIsValid))
	{
		return true;
	}
	TestTrue(TEXT("BoneMatch: the sub-sequence produced a valid match"), SubMatch.bIsValid);

	TestTrue(
		FString::Printf(
			TEXT("BoneMatch: match transform matches the baseline (root %s, sub %s)"),
			*RootMatch.MatchTransform.GetTranslation().ToString(),
			*SubMatch.MatchTransform.GetTranslation().ToString()),
		SubMatch.MatchTransform.GetTranslation().Equals(RootMatch.MatchTransform.GetTranslation(), 0.05));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceBoneMatchRotationReferenceTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.BoneMatchRotationReference",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceBoneMatchRotationReferenceTest::RunTest(const FString&)
{
	using namespace UE::MovieScene;
	using namespace UE::MovieScene::Tests;

	// The target's matched bone points 40 degrees away from where the underlying pose's does while
	// both roots face the same way, like a foot that is turned out differently in two clips. Matching
	// yaw on the bone turns the section by that difference; matching yaw on the root motion keeps the
	// underlying heading. Either way the bone's location still lands on the underlying bone.
	constexpr double BoneYawDegrees = 40.0;
	constexpr double YawToleranceDegrees = 0.5;
	constexpr double LocationTolerance = 0.05;

	FRootMotionSubSequenceFixture Fixture;
	if (!Fixture.SetupInner() || !Fixture.StartPlayer())
	{
		AddError(FString::Printf(TEXT("Setup failed: %s"), *Fixture.FailureReason));
		return true;
	}
	Fixture.RebuildCache();

	const FReferenceSkeleton& RefSkeleton =
		Fixture.Actor->GetSkeletalMeshComponent()->GetSkeletalMeshAsset()->GetSkeleton()->GetReferenceSkeleton();
	if (RefSkeleton.GetNum() < 2)
	{
		AddError(TEXT("The test mesh needs a bone below the root."));
		return true;
	}

	UMovieSceneSkeletalAnimationSection* Target = Fixture.AddFollowingSection(
		EMovieSceneRootMotionTransformMode::BoneMatch, 1, true,
		FQuat(FVector::UpVector, FMath::DegreesToRadians(BoneYawDegrees)));
	if (!Target)
	{
		AddError(TEXT("The target section could not be built."));
		return true;
	}

	AnimMixerBoneMatching::FBoneMatchingContext Context;
	Context.Linker = Fixture.Player->GetEvaluationTemplate().GetEntitySystemLinker();
	Context.SequenceRef = Fixture.GetMixerSequenceRef();
	Context.MixerTrack = Fixture.MixerTrack;

	auto ComputeMatch = [&](EBoneMatchRotationReference RotationReference, AnimMixerBoneMatching::FBoneMatchDiagnostics& OutDiagnostics)
	{
		FMovieSceneBoneMatchData Settings;
		Settings.BoneName = RefSkeleton.GetBoneName(1);
		Settings.MatchTimeMode = EBoneMatchTimeMode::AtStartOfSelectedSection;
		Settings.bMatchLocationX = true;
		Settings.bMatchLocationY = true;
		Settings.bMatchRotationZ = true;
		Settings.RotationReference = RotationReference;
		return AnimMixerBoneMatching::ComputeBoneMatch(Target, Settings, Context, &OutDiagnostics);
	};

	auto TestBoneLocationMatched = [&](const TCHAR* What, const FMovieSceneBoneMatchData& Match, const AnimMixerBoneMatching::FBoneMatchDiagnostics& Diagnostics)
	{
		// At runtime the section's root becomes raw root * MatchTransform.
		const FTransform MatchedBone = Diagnostics.SectionBoneRelativeToRoot * (Diagnostics.SectionRootCS * Match.MatchTransform);
		const FVector Delta = MatchedBone.GetTranslation() - Diagnostics.UnderlyingBoneCS.GetTranslation();
		TestTrue(
			FString::Printf(TEXT("%s: the matched bone lands on the underlying bone in X and Y (off by %s)"), What, *Delta.ToString()),
			FMath::Abs(Delta.X) <= LocationTolerance && FMath::Abs(Delta.Y) <= LocationTolerance);
	};

	AnimMixerBoneMatching::FBoneMatchDiagnostics BoneDiagnostics;
	const FMovieSceneBoneMatchData BoneMatch = ComputeMatch(EBoneMatchRotationReference::MatchedBone, BoneDiagnostics);
	AnimMixerBoneMatching::FBoneMatchDiagnostics RootDiagnostics;
	const FMovieSceneBoneMatchData RootMatch = ComputeMatch(EBoneMatchRotationReference::RootMotion, RootDiagnostics);

	if (!TestTrue(TEXT("Both matches are valid"), BoneMatch.bIsValid && RootMatch.bIsValid))
	{
		Fixture.Teardown();
		return true;
	}

	TestNearlyEqual(TEXT("Matched Bone turns the section by the bone's heading difference"),
		BoneMatch.MatchTransform.Rotator().Yaw, -BoneYawDegrees, YawToleranceDegrees);
	TestNearlyEqual(TEXT("Root Motion keeps the underlying heading"),
		RootMatch.MatchTransform.Rotator().Yaw, 0.0, YawToleranceDegrees);
	TestBoneLocationMatched(TEXT("Matched Bone"), BoneMatch, BoneDiagnostics);
	TestBoneLocationMatched(TEXT("Root Motion"), RootMatch, RootDiagnostics);

	Fixture.Teardown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRootMotionSubSequenceSingleBakeSessionTest,
	"MovieScene.AnimMixer.RootMotionSubSequence.SingleBakeSession",
	UE::MovieScene::Tests::GRootMotionSubSequenceTestFlags)

bool FRootMotionSubSequenceSingleBakeSessionTest::RunTest(const FString&)
{
	using namespace UE::MovieScene::Tests;
	using namespace UE::MovieScene::AnimMixerBakeEvaluation;

	// The fixture's section loops three times in accumulated mode, so a rebuild takes several samples.
	FRootMotionSubSequenceFixture Fixture;
	if (!Fixture.SetupInner() || !Fixture.StartPlayer())
	{
		AddError(FString::Printf(TEXT("Setup failed: %s"), *Fixture.FailureReason));
		return true;
	}
	Fixture.RebuildCache();

	Fixture.MixerTrack->InvalidateAccumulatedOffsetCache();
	const int32 CounterBeforeRebuild = GetBakeScopeCounterForTesting();
	Fixture.EvaluateAt(Fixture.RootTickInsideInner);
	const int32 CounterAfterRebuild = GetBakeScopeCounterForTesting();

	TestEqual(
		TEXT("Rebuilding the accumulated offset cache opens exactly one bake session"),
		CounterAfterRebuild - CounterBeforeRebuild, 1);

	const TArray<FRootMotionAccumulatedOffset>& Cache = Fixture.RootMotionSection->AccumulatedOffsetCache;
	// A seed entry at the section start, then one per loop boundary.
	TestTrue(TEXT("The rebuilt cache has the section start and every loop boundary"), Cache.Num() >= FRootMotionSubSequenceFixture::NumLoops);

	UMovieSceneRootMotionSettingsDecoration* Settings =
		Fixture.AnimSection->FindDecoration<UMovieSceneRootMotionSettingsDecoration>();
	if (TestNotNull(TEXT("The animation section has root motion settings"), Settings))
	{
		TestTrue(TEXT("The initial root transform was baked"), Settings->bInitialRootTransformValid);
		TestFalse(
			TEXT("The initial root transform is not left at identity"),
			Settings->InitialRootTransform.Equals(FTransform::Identity));
		TestFalse(
			TEXT("The loop-start root transform is not left at identity"),
			Settings->LoopStartRootTransform.Equals(FTransform::Identity));
	}

	Fixture.Teardown();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
