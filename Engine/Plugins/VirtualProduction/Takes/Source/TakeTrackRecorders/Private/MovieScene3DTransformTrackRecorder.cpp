// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TrackRecorders/MovieScene3DTransformTrackRecorder.h"
#include "Animation/Skeleton.h"
#include "TrackRecorders/MovieSceneAnimationTrackRecorder.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Misc/ScopedSlowTask.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Character.h"
#include "KeyParams.h"
#include "Algo/Transform.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Evaluation/MovieSceneEvaluationState.h"
#include "Features/RecordingFeatures.h"
#include "GameFramework/Actor.h"
#include "TakeTrackRecordersUtils.h"
#include "ActorSequenceInformation.h"
#include "TakesUtils.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkinnedAsset.h"
#include "Sections/MovieSceneSkeletalAnimationSection.h"
#include "UObject/StrongObjectPtr.h"
#include "Trace/TakeTrackRecordersTracing.h"
#include "UObject/UObjectGlobals.h"
#include "ComponentInstanceDataCache.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieScene3DTransformTrackRecorder)

DEFINE_LOG_CATEGORY(TransformSerialization);

namespace UE::MovieScene3DTransformTrackRecorder::Private
{

/**
 * Utility function to handle platform differences of fetching an available recorder feature.
 * Recorder features are currently only supported at runtime, so this returns nullptr in editor builds.
 */
static const UE::RecordFeatures::IRecorderFeature* TryGetRecorderFeature()
{
#if WITH_EDITOR
	return nullptr;
#else // WITH_EDITOR
	return UE::RecordFeatures::FRecordingFeatures::GetRecorderFeature();
#endif // WITH_EDITOR
}

/** Create a new section on InTrack to record into, disabled so that Sequencer can't evaluate it while recording. */
static UMovieScene3DTransformSection* CreateNewSection(UMovieScene3DTransformTrack& InTrack)
{
	UMovieScene3DTransformSection* NewSection = Cast<UMovieScene3DTransformSection>(InTrack.CreateNewSection());
	NewSection->SetIsActive(false);

	InTrack.UMovieSceneTrack::AddSection(*NewSection);

	return NewSection;
}

/** Set the defaults of a transform section's nine channels from InTransform. */
static void SetChannelDefaults(TArrayView<FMovieSceneDoubleChannel*> InChannels, const FTransform& InTransform)
{
	const FVector Translation = InTransform.GetTranslation();
	const FVector EulerRotation = InTransform.GetRotation().Euler();
	const FVector Scale = InTransform.GetScale3D();

	InChannels[0]->SetDefault(Translation.X);
	InChannels[1]->SetDefault(Translation.Y);
	InChannels[2]->SetDefault(Translation.Z);
	InChannels[3]->SetDefault(EulerRotation.X);
	InChannels[4]->SetDefault(EulerRotation.Y);
	InChannels[5]->SetDefault(EulerRotation.Z);
	InChannels[6]->SetDefault(Scale.X);
	InChannels[7]->SetDefault(Scale.Y);
	InChannels[8]->SetDefault(Scale.Z);
}

#if WITH_EDITOR

/** Returns the name of the sequence's root bone, being the one the skinned asset gives no parent, or NAME_None. */
static FName FindRootBoneName(const UAnimSequence& InAnimSequence, const USkinnedAsset& InSkinnedAsset)
{
	USkeleton* const AnimSkeleton = InAnimSequence.GetSkeleton();

	TArray<FName> TrackNames;
	// Need to revisit this when implementing the runtime implementation.
	InAnimSequence.GetDataModelInterface()->GetBoneTrackNames(TrackNames);

	for (const FName& TrackName : TrackNames)
	{
		// Verify if this bone exists in skeleton
		const int32 BoneTreeIndex = AnimSkeleton->GetReferenceSkeleton().FindBoneIndex(TrackName);
		if (BoneTreeIndex == INDEX_NONE)
		{
			continue;
		}

		// A bone the skinned asset has no linkup for resolves to INDEX_NONE, and GetParentIndex reports INDEX_NONE for
		// that too, so without this the first unmatched bone would be mistaken for the root.
		const int32 BoneIndex = AnimSkeleton->GetMeshBoneIndexFromSkeletonBoneIndex(&InSkinnedAsset, BoneTreeIndex);
		if (BoneIndex == INDEX_NONE)
		{
			continue;
		}

		if (InSkinnedAsset.GetRefSkeleton().GetParentIndex(BoneIndex) == INDEX_NONE)
		{
			// We've found the root (root bones do not have a valid parent)
			return TrackName;
		}
	}

	return NAME_None;
}

/**
 * Returns the recorded keys that come before InFrame, unchanged, so that the movement they describe is held up to InFrame.
 * Recorded keys are de-duplicated, so a key is also added on the frame before InFrame to hold the last of them, as it would
 * otherwise interpolate towards whatever key is added at InFrame. Empty when no recorded key comes before InFrame.
 */
static UE::TrackRecorders::FBufferedTransformKeys HoldRecordedKeysUntilFrame(const UE::TrackRecorders::FBufferedTransformKeys& InRecordedKeys, FFrameNumber InFrame)
{
	UE::TrackRecorders::FBufferedTransformKeys HeldKeys;
	for (int32 KeyIndex = 0; KeyIndex < InRecordedKeys.Num() && InRecordedKeys.Times[KeyIndex] < InFrame; ++KeyIndex)
	{
		HeldKeys.Times.Add(InRecordedKeys.Times[KeyIndex]);
		HeldKeys.LocationX.Add(InRecordedKeys.LocationX[KeyIndex]);
		HeldKeys.LocationY.Add(InRecordedKeys.LocationY[KeyIndex]);
		HeldKeys.LocationZ.Add(InRecordedKeys.LocationZ[KeyIndex]);
		HeldKeys.RotationX.Add(InRecordedKeys.RotationX[KeyIndex]);
		HeldKeys.RotationY.Add(InRecordedKeys.RotationY[KeyIndex]);
		HeldKeys.RotationZ.Add(InRecordedKeys.RotationZ[KeyIndex]);
		HeldKeys.ScaleX.Add(InRecordedKeys.ScaleX[KeyIndex]);
		HeldKeys.ScaleY.Add(InRecordedKeys.ScaleY[KeyIndex]);
		HeldKeys.ScaleZ.Add(InRecordedKeys.ScaleZ[KeyIndex]);
	}

	const FFrameNumber HoldFrame = InFrame - 1;
	if (HeldKeys.Num() > 0 && HeldKeys.Times.Last() < HoldFrame)
	{
		// Copied out first, as adding an element of an array to that same array is not allowed.
		const int32 LastHeldIndex = HeldKeys.Num() - 1;
		const double HeldLocationX = HeldKeys.LocationX[LastHeldIndex];
		const double HeldLocationY = HeldKeys.LocationY[LastHeldIndex];
		const double HeldLocationZ = HeldKeys.LocationZ[LastHeldIndex];
		const double HeldRotationX = HeldKeys.RotationX[LastHeldIndex];
		const double HeldRotationY = HeldKeys.RotationY[LastHeldIndex];
		const double HeldRotationZ = HeldKeys.RotationZ[LastHeldIndex];
		const double HeldScaleX = HeldKeys.ScaleX[LastHeldIndex];
		const double HeldScaleY = HeldKeys.ScaleY[LastHeldIndex];
		const double HeldScaleZ = HeldKeys.ScaleZ[LastHeldIndex];

		HeldKeys.Times.Add(HoldFrame);
		HeldKeys.LocationX.Add(HeldLocationX);
		HeldKeys.LocationY.Add(HeldLocationY);
		HeldKeys.LocationZ.Add(HeldLocationZ);
		HeldKeys.RotationX.Add(HeldRotationX);
		HeldKeys.RotationY.Add(HeldRotationY);
		HeldKeys.RotationZ.Add(HeldRotationZ);
		HeldKeys.ScaleX.Add(HeldScaleX);
		HeldKeys.ScaleY.Add(HeldScaleY);
		HeldKeys.ScaleZ.Add(HeldScaleZ);
	}

	return HeldKeys;
}

#endif // WITH_EDITOR

/**
 * Returns the scene component of InOwner that the simple construction script refers to by InVariableName: the value of InOwner's reflected
 * property of that name, as USimpleConstructionScript::ExecuteScriptOnActor resolves a parent, or else the component of that name, as a construction
 * script component is created with its variable name. Returns nullptr if neither is found.
 */
static USceneComponent* FindConstructionScriptComponent(AActor& InOwner, const FName InVariableName)
{
	if (const FObjectPropertyBase* Property = FindFProperty<FObjectPropertyBase>(InOwner.GetClass(), InVariableName))
	{
		if (USceneComponent* PropertyComponent = Cast<USceneComponent>(Property->GetObjectPropertyValue_InContainer(&InOwner)))
		{
			return PropertyComponent;
		}
	}

	return FindObjectFast<USceneComponent>(&InOwner, InVariableName);
}

/**
 * Returns the component that a Blueprint's simple construction script attaches InComponent to when its actor spawns, matching
 * USimpleConstructionScript::ExecuteScriptOnActor, with the socket in OutSocketName. Returns nullptr, with OutSocketName set to NAME_None, if
 * InComponent was not created by a simple construction script or its node or parent is not found.
 */
static USceneComponent* FindConstructionScriptAttachParent(const USceneComponent& InComponent, FName& OutSocketName)
{
	OutSocketName = NAME_None;
	AActor* Owner = InComponent.GetOwner();
	if (!Owner || InComponent.CreationMethod != EComponentCreationMethod::SimpleConstructionScript)
	{
		return nullptr;
	}

	TArray<const UBlueprintGeneratedClass*> GeneratedClasses;
	UBlueprintGeneratedClass::GetGeneratedClassesHierarchy(Owner->GetClass(), GeneratedClasses);
	for (const UBlueprintGeneratedClass* GeneratedClass : GeneratedClasses)
	{
		const USimpleConstructionScript* ConstructionScript = GeneratedClass ? GeneratedClass->SimpleConstructionScript.Get() : nullptr;
		USCS_Node* Node = ConstructionScript ? ConstructionScript->FindSCSNode(InComponent.GetFName()) : nullptr;
		if (!Node)
		{
			continue;
		}

		// A child node is attached to its parent node's component, and a root node to the inherited component it names or else to the root.
		// A native parent is matched by its object name, and any other by its variable.
		const USCS_Node* ParentNode = ConstructionScript->FindParentNode(Node);
		USceneComponent* Parent = nullptr;
		if (ParentNode)
		{
			Parent = FindConstructionScriptComponent(*Owner, ParentNode->GetVariableName());
		}
		else if (Node->ParentComponentOrVariableName != NAME_None)
		{
			Parent = Node->bIsParentComponentNative
				? FindObjectFast<USceneComponent>(Owner, Node->ParentComponentOrVariableName)
				: FindConstructionScriptComponent(*Owner, Node->ParentComponentOrVariableName);
		}

		if (!Parent && !ParentNode)
		{
			Parent = Owner->GetRootComponent();
		}

		if (Parent && Parent != &InComponent)
		{
			OutSocketName = Node->AttachToName;
			return Parent;
		}
		return nullptr;
	}

	return nullptr;
}

} // namespace UE::MovieScene3DTransformTrackRecorder::Private

bool FMovieScene3DTransformTrackRecorderFactory::CanRecordObject(UObject* InObjectToRecord) const
{
	if(USceneComponent* SceneComponent = Cast<USceneComponent>(InObjectToRecord))
	{
		bool bShouldSkipComponent = false;
		const AActor* Owner = SceneComponent->GetOwner();
		// Dont record the root component transforms as this will be taken into account by the actor transform track
		const bool bIsRootComponent = Owner != nullptr && SceneComponent == Owner->GetRootComponent();

		const UE::RecordFeatures::IRecorderFeature* RecorderFeature = bIsRootComponent
			? nullptr
			: UE::MovieScene3DTransformTrackRecorder::Private::TryGetRecorderFeature();

		if (RecorderFeature != nullptr)
		{
			bShouldSkipComponent = !RecorderFeature->ShouldRecordNonRootComponentTransform(SceneComponent);
		}
		else
		{
			// Fall back to skipping the Character's mesh, which is recorded separately.
			// Filter out non skeletal mesh components first so we don't walk up the chain for all components.
			if (SceneComponent->IsA<USkeletalMeshComponent>())
			{
				if (const ACharacter* Character = Cast<ACharacter>(Owner))
				{
					bShouldSkipComponent = SceneComponent == Character->GetMesh();
				}
			}
		}

		return !bIsRootComponent && !bShouldSkipComponent;
	}
	else 
	{
		return InObjectToRecord->IsA<AActor>();
	}
}

UMovieSceneTrackRecorder* FMovieScene3DTransformTrackRecorderFactory::CreateTrackRecorderForObject() const
{
	return NewObject<UMovieScene3DTransformTrackRecorder>();
}

void UMovieScene3DTransformTrackRecorder::CreateTrackImpl()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::CreateTrackImpl);
	bWasAttached = false;
	bSetFirstKey = true;

	// The spawnable template keeps a component's attachment within its own actor and detaches it from any other actor's component, apart from
	// a component created by a simple construction script, which that script attaches to its authored parent when the spawnable spawns.
	TemplateAttachParent.Reset();
	TemplateAttachParentPath.Reset();
	TemplateAttachSocketName = NAME_None;
	bHasAttachTrackRecorder = false;
	AttachTrackRecorderQueryParent.Reset();
	bWasAttachedToAnotherActor = false;
	if (const USceneComponent* SceneComponent = Cast<USceneComponent>(ObjectToRecord.Get()))
	{
		FName SocketName = NAME_None;
		USceneComponent* Parent = UE::MovieScene3DTransformTrackRecorder::Private::FindConstructionScriptAttachParent(*SceneComponent, SocketName);
		if (!Parent && !TakesUtils::IsAttachParentOwnedByAnotherActor(*SceneComponent))
		{
			Parent = SceneComponent->GetAttachParent();
			SocketName = SceneComponent->GetAttachSocketName();
		}

		const AActor* Owner = SceneComponent->GetOwner();
		if (Parent && Owner)
		{
			TemplateAttachParent = Parent;
			TemplateAttachParentPath = Parent->GetPathName(Owner);
			TemplateAttachSocketName = SocketName;
		}
	}

	static const FName Transform("Transform");
	MovieSceneTrack = MovieScene->FindTrack<UMovieScene3DTransformTrack>(ObjectGuid, Transform);
	if (!MovieSceneTrack.IsValid())
	{
		MovieSceneTrack = MovieScene->AddTrack<UMovieScene3DTransformTrack>(ObjectGuid);
	}
	else
	{
		// If the existing track is not empty, allow it to evaluate during the recording, and we will remove it at the end.
		if (TakesUtils::DoesTrackHaveAnyKeys(*MovieSceneTrack))
		{
			// Track the existing section to remove in finalize.
			// We cannot use the new section to drive the right attachment as it is set to not active so it is does not get evaluated in sequencer while recording.
			// Therefore if we have an attachment, we need to keep any existing data around, and then remove it once we have finished recording to allow
			// the recorded section to then take control.
			for (UMovieSceneSection* Section : MovieSceneTrack->GetAllSections())
			{
				SectionsToRemoveOnFinalize.Add(Section);
			}
		}
		else
		{
			MovieSceneTrack->RemoveAllAnimationData();
		}
	}

	if (MovieSceneTrack.IsValid())
	{
		MovieSceneSection = UE::MovieScene3DTransformTrackRecorder::Private::CreateNewSection(*MovieSceneTrack);

		FFrameRate   TickResolution = MovieSceneSection->GetTypedOuter<UMovieScene>()->GetTickResolution();

		FText Error;
		const FString Name = ResolveTargetObjectName();
		FName SerializedType("Transform");
		FString FileName = FString::Printf(TEXT("%s_%s"), *(SerializedType.ToString()), *Name);

		FTransformFileHeader Header(TickResolution, SerializedType, ObjectGuid);
		if (!TransformSerializer.OpenForWrite(FileName, Header, Error))
		{
			//UE_LOGF(LogFrameTransport, Error, "Cannot open frame debugger cache %ls. Failed to create archive.", *InFilename);
			UE_LOGF(TransformSerialization, Warning, "Error Opening Transform Sequencer File: Object '%ls' Error '%ls'", *(Name), *(Error.ToString()));
		}
	}
}

bool UMovieScene3DTransformTrackRecorder::ShouldAddNewKey(const FTransform& TransformToRecord)
{
	return (bSetFirstKey || !FTransform::AreTranslationsEqual(TransformToRecord, PreviousValue) || !FTransform::AreRotationsEqual(TransformToRecord, PreviousValue) || !FTransform::AreScale3DsEqual(TransformToRecord, PreviousValue));
}


void UMovieScene3DTransformTrackRecorder::StopRecordingImpl()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::StopRecordingImpl);
	TransformSerializer.Close();

	// Close the final section here rather than at finalize so that PostProcessAnimationData sees every section's keys
	// in SectionRecordings. The actor source stops every recorder before it post processes them.
	CloseActiveSection();
}

void UMovieScene3DTransformTrackRecorder::FinalizeTrackImpl()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::FinalizeTrackImpl);
	// Normally a no-op, as StopRecordingImpl closes the final section. Covers any path that finalizes without stopping.
	CloseActiveSection();

	if (SectionRecordings.IsEmpty())
	{
		return;
	}

	// A section that never took a sample either side of a pause has no keys or default, so it would finalize as an active section at the
	// identity transform. One section is always kept, so that a take that was never paused finalizes as it always has.
	for (int32 SectionIndex = SectionRecordings.Num() - 1; SectionIndex >= 0 && SectionRecordings.Num() > 1; --SectionIndex)
	{
		const FTransformSectionRecording& SectionRecording = SectionRecordings[SectionIndex];
		if (SectionRecording.Keys.Num() > 0 || SectionRecording.DefaultTransform.IsSet())
		{
			continue;
		}

		if (UMovieScene3DTransformSection* const Section = SectionRecording.Section.Get();
			Section && MovieSceneTrack.IsValid() && MovieSceneTrack->HasSection(*Section))
		{
			MovieSceneTrack->UMovieSceneTrack::RemoveSection(*Section);
		}

		SectionRecordings.RemoveAt(SectionIndex);
	}

	const float TotalBaseWork = 2.0f;
	const float TotalWork = TotalBaseWork + SectionRecordings.Num();

	FScopedSlowTask SlowTask(TotalWork, NSLOCTEXT("TakeRecorder", "ProcessingTransforms", "Processing Transforms"));

	// Remove any sections we want to remove on finalize
	for (const TWeakObjectPtr<UMovieSceneSection>& WeakSection : SectionsToRemoveOnFinalize)
	{
		if (TStrongObjectPtr<UMovieSceneSection> StrongSection = WeakSection.Pin())
		{
			MovieSceneTrack->UMovieSceneTrack::RemoveSection(*StrongSection.Get());
		}
	}
	SectionsToRemoveOnFinalize.Reset();

	SlowTask.EnterProgressFrame();

	const FTrackRecorderSettings TrackRecorderSettings = OwningTakeRecorderSource->GetTrackRecorderSettings();

	for (FTransformSectionRecording& SectionRecording : SectionRecordings)
	{
		SlowTask.EnterProgressFrame();
		FinalizeSection(SectionRecording, TrackRecorderSettings);
	}

 	SlowTask.EnterProgressFrame();

	// If recording a spawnable, update the spawnable object template to the first keyframe
	if (MovieScene.IsValid() && ObjectGuid.IsValid())
	{
		const FTransform& FirstTransform = SectionRecordings[0].FirstTransform;
		UMovieSceneSequence* ThisSequence = MovieScene->GetTypedOuter<UMovieSceneSequence>();
		UObject* WorldContext = ObjectToRecord.Get() ? ObjectToRecord.Get() : GWorld.GetReference();
		if (WorldContext)
		{ 
			TSharedRef<UE::MovieScene::FSharedPlaybackState> TransientPlaybackState = MovieSceneHelpers::CreateTransientSharedPlaybackState(WorldContext, ThisSequence);

			if (AActor* ActorTemplatePtr = Cast<AActor>(MovieSceneHelpers::GetObjectTemplate(ThisSequence, ObjectGuid, TransientPlaybackState, 0)))
			{
				if (USceneComponent* RootComponent = ActorTemplatePtr->GetRootComponent())
				{
					RootComponent->SetRelativeTransform(FirstTransform);
				}
			}
		}
	}
}

void UMovieScene3DTransformTrackRecorder::FinalizeSection(FTransformSectionRecording& InOutSectionRecording, const FTrackRecorderSettings& InTrackRecorderSettings)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::FinalizeSection);
	TStrongObjectPtr<UMovieScene3DTransformSection> StrongSection = InOutSectionRecording.Section.Pin();
	if (!StrongSection.IsValid())
	{
		return;
	}

	UE::TrackRecorders::FBufferedTransformKeys& SectionKeys = InOutSectionRecording.Keys;
	TOptional<FTransform>& SectionDefaultTransform = InOutSectionRecording.DefaultTransform;

	check(SectionKeys.Times.Num() == SectionKeys.LocationX.Num());
	check(SectionKeys.Times.Num() == SectionKeys.LocationY.Num());
	check(SectionKeys.Times.Num() == SectionKeys.LocationZ.Num());
	check(SectionKeys.Times.Num() == SectionKeys.RotationX.Num());
	check(SectionKeys.Times.Num() == SectionKeys.RotationY.Num());
	check(SectionKeys.Times.Num() == SectionKeys.RotationZ.Num());
	check(SectionKeys.Times.Num() == SectionKeys.ScaleX.Num());
	check(SectionKeys.Times.Num() == SectionKeys.ScaleY.Num());
	check(SectionKeys.Times.Num() == SectionKeys.ScaleZ.Num());

	TArrayView<FMovieSceneDoubleChannel*> DoubleChannels = StrongSection->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();

	FTransform InvParentAnimationRootTransform = FTransform::Identity;
	FName SocketName;
	FName ComponentName;
	AActor* ActorToRecord = Cast<AActor>(ObjectToRecord.Get());
	if (ActorToRecord)
	{
		AActor* AttachedToActor = UE::TakeTrackRecordersUtils::Private::GetAttachment(ActorToRecord, SocketName, ComponentName);
		//If attached to an actor that has an initial root transform(skeletal mesh) that we negated out when moving over the anim keys to the transform
		//track we need to reapply that inverse here. But if it's attached to a socket we don't since we are in not in actor space but sill in component space.
		if (AttachedToActor && SocketName == NAME_None)
		{
			InvParentAnimationRootTransform = OwningTakeRecorderSource->GetRecordedActorAnimationInitialRootTransform(AttachedToActor).Inverse();
			if (!InvParentAnimationRootTransform.Equals(FTransform::Identity))
			{
				if (SectionDefaultTransform.IsSet())
				{
					FTransform DT = SectionDefaultTransform.GetValue();
					DT = DT * InvParentAnimationRootTransform;
					SectionDefaultTransform = DT;
					UE::MovieScene3DTransformTrackRecorder::Private::SetChannelDefaults(DoubleChannels, DT);
				}
				if (SectionKeys.Times.Num() > 0)
				{
					SectionKeys.PostMultTransform(InvParentAnimationRootTransform);
				}
			}
		}
		else if (SectionKeys.Times.Num() > 0)
		{
			SectionKeys.PostMultTransform(OwningTakeRecorderSource->GetTrackRecorderSettings().TransformOrigin.Inverse());
		}
	}

	// Try to 're-wind' rotations that look like axis flips
	// We need to do this as a post-process because the recorder cant reliably access 'wound' rotations:
	// - Net quantize may use quaternions.
	// - Scene components cache transforms as quaternions.
	// - Gameplay is free to clamp/fmod rotations as it sees fit.
	int32 TransformCount = SectionKeys.Times.Num();
	for (int32 TransformIndex = 0; TransformIndex < TransformCount - 1; TransformIndex++)
	{
		FMath::WindRelativeAnglesDegrees(SectionKeys.RotationZ[TransformIndex], SectionKeys.RotationZ[TransformIndex + 1]);
		FMath::WindRelativeAnglesDegrees(SectionKeys.RotationY[TransformIndex], SectionKeys.RotationY[TransformIndex + 1]);
		FMath::WindRelativeAnglesDegrees(SectionKeys.RotationX[TransformIndex], SectionKeys.RotationX[TransformIndex + 1]);
	}

	// add buffered transforms
	ERichCurveInterpMode LocalInterpMode = InterpolationMode;
	auto Transformation = [LocalInterpMode](double In)
		{
			FMovieSceneDoubleValue NewValue(In);
			NewValue.InterpMode = LocalInterpMode;
			return NewValue;
		};
	TArray<FMovieSceneDoubleValue> DoubleValues;

	DoubleValues.Reset(SectionKeys.LocationX.Num());
	Algo::Transform(SectionKeys.LocationX, DoubleValues, Transformation);
	DoubleChannels[0]->Set(SectionKeys.Times, MoveTemp(DoubleValues));

	DoubleValues.Reset(SectionKeys.LocationY.Num());
	Algo::Transform(SectionKeys.LocationY, DoubleValues, Transformation);
	DoubleChannels[1]->Set(SectionKeys.Times, MoveTemp(DoubleValues));

	DoubleValues.Reset(SectionKeys.LocationZ.Num());
	Algo::Transform(SectionKeys.LocationZ, DoubleValues, Transformation);
	DoubleChannels[2]->Set(SectionKeys.Times, MoveTemp(DoubleValues));

	DoubleValues.Reset(SectionKeys.RotationX.Num());
	Algo::Transform(SectionKeys.RotationX, DoubleValues, Transformation);
	DoubleChannels[3]->Set(SectionKeys.Times, MoveTemp(DoubleValues));

	DoubleValues.Reset(SectionKeys.RotationY.Num());
	Algo::Transform(SectionKeys.RotationY, DoubleValues, Transformation);
	DoubleChannels[4]->Set(SectionKeys.Times, MoveTemp(DoubleValues));

	DoubleValues.Reset(SectionKeys.RotationZ.Num());
	Algo::Transform(SectionKeys.RotationZ, DoubleValues, Transformation);
	DoubleChannels[5]->Set(SectionKeys.Times, MoveTemp(DoubleValues));

	DoubleValues.Reset(SectionKeys.ScaleX.Num());
	Algo::Transform(SectionKeys.ScaleX, DoubleValues, Transformation);
	DoubleChannels[6]->Set(SectionKeys.Times, MoveTemp(DoubleValues));

	DoubleValues.Reset(SectionKeys.ScaleY.Num());
	Algo::Transform(SectionKeys.ScaleY, DoubleValues, Transformation);
	DoubleChannels[7]->Set(SectionKeys.Times, MoveTemp(DoubleValues));

	DoubleValues.Reset(SectionKeys.ScaleZ.Num());
	Algo::Transform(SectionKeys.ScaleZ, DoubleValues, Transformation);
	DoubleChannels[8]->Set(SectionKeys.Times, MoveTemp(DoubleValues));

	FTransform FirstTransform = FTransform::Identity;
	if (SectionDefaultTransform.IsSet())
	{
		FirstTransform = SectionDefaultTransform.GetValue();
	}
	else if (SectionKeys.Times.Num())
	{
		FirstTransform.SetTranslation(FVector(SectionKeys.LocationX[0], SectionKeys.LocationY[0], SectionKeys.LocationZ[0]));
		FirstTransform.SetRotation(FQuat(FRotator(SectionKeys.RotationY[0], SectionKeys.RotationZ[0], SectionKeys.RotationX[0])));
		FirstTransform.SetScale3D(FVector(SectionKeys.ScaleX[0], SectionKeys.ScaleY[0], SectionKeys.ScaleZ[0]));
	}

	InOutSectionRecording.FirstTransform = FirstTransform;

	StrongSection->SetIsActive(true);

	if (InTrackRecorderSettings.bReduceKeys)
	{
		FKeyDataOptimizationParams Params;
		Params.bAutoSetInterpolation = true;
		Params.Tolerance = InTrackRecorderSettings.ReduceKeysTolerance;
		for (FMovieSceneDoubleChannel* Channel : DoubleChannels)
		{
			Channel->Optimize(Params);
		}
	}
	else
	{
		for (FMovieSceneDoubleChannel* Channel : DoubleChannels)
		{
			Channel->AutoSetTangents();
		}
	}

	if (InTrackRecorderSettings.bRemoveRedundantTracks)
	{
		// we cant remove redundant tracks if we were attached as the playback relies on update order of
		// transform tracks. Without this track, relative transforms would accumulate.
		if (!bWasAttached)
		{
			bool bCanReset = true;
			for (FMovieSceneDoubleChannel* Channel : DoubleChannels)
			{
				if (Channel->GetNumKeys() > 1)
				{
					bCanReset = false;
					break;
				}
			}

			if (bCanReset)
			{
				for (FMovieSceneDoubleChannel* Channel : DoubleChannels)
				{
					Channel->Reset();
				}

				UE::MovieScene3DTransformTrackRecorder::Private::SetChannelDefaults(DoubleChannels, FirstTransform);

				//no longer remove spawnable transform tracks since they may not match the template
			}
		}
	}
}

void UMovieScene3DTransformTrackRecorder::RecordSampleImpl(const FQualifiedFrameTime& CurrentTime)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::RecordSampleImpl);
	// IsPaused guards against a direct call, as RecordSample already skips a paused recorder.
	if (IsPaused() || !MovieSceneTrack.IsValid())
	{
		return;
	}

	if(ObjectToRecord.IsValid() && MovieSceneSection.IsValid())
	{
		FFrameRate   TickResolution  = MovieSceneSection->GetTypedOuter<UMovieScene>()->GetTickResolution();
		FFrameNumber CurrentFrame    = CurrentTime.ConvertTo(TickResolution).FloorToFrame();
		
		MovieSceneSection->ExpandToFrame(CurrentFrame);

		if(USceneComponent* SceneComponent = Cast<USceneComponent>(ObjectToRecord.Get()))
		{
			// dont record non-registered scene components
			if(!SceneComponent->IsRegistered())
			{
				return;
			}
		}
		if (!DefaultTransform.IsSet())
		{
			SetUpDefaultTransform();
		}

		FTransform TransformThisFrame = FTransform::Identity;
		if (ResolveTransformToRecord(TransformThisFrame))
		{
			if (ShouldAddNewKey(TransformThisFrame))
			{
				if (PreviousFrame.IsSet())
				{
					BufferTransform(PreviousValue, PreviousFrame.GetValue());
				}
				BufferTransform(TransformThisFrame, CurrentFrame);

				PreviousValue = TransformThisFrame;
				PreviousFrame.Reset();
			}
			else
			{
				if (bSetFirstKey)
				{
					FSerializedTransform SerializedTransform(PreviousValue, CurrentFrame);
					TransformSerializer.WriteFrameData(TransformSerializer.FramesWritten, SerializedTransform);
				}
				PreviousFrame = CurrentFrame;
			}
			bSetFirstKey = false;

		}
 	}
}

void UMovieScene3DTransformTrackRecorder::SetUpDefaultTransform()
{
	FTransform DT = FTransform::Identity;
	ResolveTransformToRecord(DT);

	DefaultTransform = DT;
	PreviousValue = DT;
	UE::MovieScene3DTransformTrackRecorder::Private::SetChannelDefaults(MovieSceneSection->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>(), DT);
}

void UMovieScene3DTransformTrackRecorder::BufferTransform(const FTransform& InTransform, const FFrameNumber& InFrame)
{
	BufferedTransforms.Add(InTransform, InFrame);
	FSerializedTransform SerializedTransform(InTransform, InFrame);
	TransformSerializer.WriteFrameData(TransformSerializer.FramesWritten, SerializedTransform);
}

FString UMovieScene3DTransformTrackRecorder::ResolveTargetObjectName() const
{
	return ObjectToRecord.IsValid() ? ObjectToRecord->GetName() : TEXT("Unnamed_Actor");
}

bool UMovieScene3DTransformTrackRecorder::ResolveTransformToRecord(FTransform& OutTransform)
{
 	if(USceneComponent* SceneComponent = Cast<USceneComponent>(ObjectToRecord.Get()))
 	{
		if (ShouldRecordRelativeToTemplateParent(*SceneComponent))
		{
			OutTransform = GetTransformRelativeToTemplateParent(*SceneComponent);
			return true;
		}

		OutTransform = SceneComponent->GetRelativeTransform();
 		return true;
 	}
 	else if(AActor* Actor = Cast<AActor>(ObjectToRecord.Get()))
 	{
 		USceneComponent* RootComponent = Actor->GetRootComponent();
 		USceneComponent* AttachParent = RootComponent ? RootComponent->GetAttachParent() : nullptr;

		// Only track if this attachment turns true so that we can compensate on Finalize
		if (!bWasAttached)
		{
	 		bWasAttached = AttachParent != nullptr;
		}

		const bool bCaptureWorldSpaceTransform = ShouldCaptureWorldSpaceTransform(AttachParent);

 		if (!RootComponent)
 		{
 			return false;
 		}
 
	    if (bCaptureWorldSpaceTransform)
 		{
 			OutTransform = Actor->ActorToWorld();
 		}
 		else
 		{
			/*  Need to fix this for weapon mesh recording needs to be local to what it's attached.
			FName SocketName;
			FName ComponentName;
			if (bCaptureWorldSpaceTransform)
			{
				OutTransform = Actor->ActorToWorld();
				FTransform ParentTransform = AttachedToActor->ActorToWorld();
				OutTransform = ParentTransform.GetRelativeTransform(OutTransform);
			}
			else
				*/
			{
				OutTransform = RootComponent->GetRelativeTransform();
			}
 		}

 		return true;
 	}

	return false;
}

bool UMovieScene3DTransformTrackRecorder::IsAttachParentActorRecordedOrControlled(USceneComponent* InAttachParent)
{
	// if the attach parent has changed, recache its sequence information
	if (InAttachParent != ActiveAttachParent)
	{
		if (InAttachParent != nullptr && OwningTakeRecorderSource != nullptr)
		{
			ActiveAttachParent = InAttachParent;
			AttachParentSequenceInformation = MakeShared<UE::TakesCore::FActorSequenceInformation>(OwningTakeRecorderSource->GetRootLevelSequence(), InAttachParent->GetOwner());
		}
		else
		{
			ActiveAttachParent = nullptr;
			AttachParentSequenceInformation.Reset();
		}
	}

	if (!InAttachParent || !OwningTakeRecorderSource)
	{
		return false;
	}

	const bool bIsAttachParentControlledBySequence = AttachParentSequenceInformation.IsValid()
		? AttachParentSequenceInformation->IsControlledBySequence()
		: false;
	const bool bIsAttachParentBeingRecorded = OwningTakeRecorderSource->IsOtherActorBeingRecorded(InAttachParent->GetOwner());
	return bIsAttachParentBeingRecorded || bIsAttachParentControlledBySequence;
}

bool UMovieScene3DTransformTrackRecorder::ShouldCaptureWorldSpaceTransform(USceneComponent* InAttachParent)
{
	const bool bIsAttachParentActorRecordedOrControlled = IsAttachParentActorRecordedOrControlled(InAttachParent);
	if (!InAttachParent || !OwningTakeRecorderSource)
	{
		return false;
	}

	// We capture world space transforms if attached, but we're not recording the attachment parent or the parent being controlled by a sequence.
	const FTrackRecorderSettings TrackRecorderSettings = OwningTakeRecorderSource->GetTrackRecorderSettings();
	switch (TrackRecorderSettings.AttachRecordBehaviour)
	{
		case ETakeRecorderAttachRecordBehaviour::None:
		{
			return bIsAttachParentActorRecordedOrControlled
				? !TrackRecorderSettings.bRecordToPossessable
				: true;
		}
		case ETakeRecorderAttachRecordBehaviour::Attachments:
		{
			return !bIsAttachParentActorRecordedOrControlled;
		}
		default:
		{
			return false;
		}
	}
}

bool UMovieScene3DTransformTrackRecorder::ShouldRecordRelativeToTemplateParent(USceneComponent& InComponent)
{
	if (!OwningTakeRecorderSource)
	{
		return false;
	}

	// Most components are never attached to another actor's component during the track, and keep their relative transform.
	if (TakesUtils::IsAttachParentOwnedByAnotherActor(InComponent))
	{
		bWasAttachedToAnotherActor = true;
	}
	else if (!bWasAttachedToAnotherActor)
	{
		return false;
	}

	// Only a template that detaches the component from the other actor gives it a different parent on playback. A possessable keeps its live attachment.
	if (!OwningTakeRecorderSource->DoesSpawnableTemplateDetachFromOtherActors())
	{
		return false;
	}

	// Unattached, the component plays back under the template's parent, as any attach section ended when it detached.
	USceneComponent* AttachParent = InComponent.GetAttachParent();
	if (!AttachParent)
	{
		return true;
	}

	// Back under the template's parent, its relative transform is already in that space.
	if (AttachParent == TemplateAttachParent.Get() && InComponent.GetAttachSocketName() == TemplateAttachSocketName)
	{
		return false;
	}

	// Any other parent is only applied on playback by an attach section.
	return !HasComponentAttachSection(InComponent, *AttachParent);
}

bool UMovieScene3DTransformTrackRecorder::HasComponentAttachSection(const USceneComponent& InComponent, USceneComponent& InAttachParent)
{
	if (!bHasAttachTrackRecorder && AttachTrackRecorderQueryParent.Get() != &InAttachParent)
	{
		AttachTrackRecorderQueryParent = &InAttachParent;
		bHasAttachTrackRecorder = OwningTakeRecorderSource->HasComponentAttachTrackRecorder(InComponent);
	}

	return bHasAttachTrackRecorder && IsAttachParentActorRecordedOrControlled(&InAttachParent);
}

FTransform UMovieScene3DTransformTrackRecorder::GetTransformRelativeToTemplateParent(const USceneComponent& InComponent) const
{
	const FTransform& WorldTransform = InComponent.GetComponentTransform();
	const USceneComponent* TemplateParent = TemplateAttachParent.Get();
	if (!TemplateParent)
	{
		return WorldTransform;
	}

	FTransform TransformRelativeToTemplateParent = WorldTransform.GetRelativeTransform(TemplateParent->GetSocketTransform(TemplateAttachSocketName));

	// Absolute axes are applied in world space whatever the parent.
	if (InComponent.IsUsingAbsoluteLocation())
	{
		TransformRelativeToTemplateParent.SetLocation(WorldTransform.GetLocation());
	}
	if (InComponent.IsUsingAbsoluteRotation())
	{
		TransformRelativeToTemplateParent.SetRotation(WorldTransform.GetRotation());
	}
	if (InComponent.IsUsingAbsoluteScale())
	{
		TransformRelativeToTemplateParent.SetScale3D(WorldTransform.GetScale3D());
	}

	return TransformRelativeToTemplateParent;
}

//  Move root from animation from animation sequence to transform track IF we are removing root animation (which doesn't happen with dynamic spawned skelmeshes)
void UMovieScene3DTransformTrackRecorder::PostProcessAnimationData(UMovieSceneAnimationTrackRecorder* AnimTrackRecorder)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::PostProcessAnimationData);
	// Post processing of animation data is only done at editor time.
	// Runtime recording will handle this separately as it cannot use the FBufferedTransformKeys.
#if WITH_EDITOR
	ensure(AnimTrackRecorder);

	if (!AnimTrackRecorder || !AnimTrackRecorder->RootWasRemoved())
	{
		return;
	}

	const TArray<FRootMotionKey> RootMotionKeys = BuildAnimationRootMotionKeys(*AnimTrackRecorder);
	if (RootMotionKeys.IsEmpty())
	{
		return;
	}

	TArray<FTransformSectionRecording*, TInlineAllocator<4>> ValidSectionRecordings;
	for (FTransformSectionRecording& SectionRecording : SectionRecordings)
	{
		if (SectionRecording.Section.IsValid())
		{
			ValidSectionRecordings.Add(&SectionRecording);
		}
	}

	// Distribute the assembled root motion across the sections it covers, so that a section recorded either side of a
	// pause receives only its own portion rather than the whole take's motion. Each section takes the keys up to
	// the start of the next one, and the first and last sections are open ended. Keys the animation places outside the
	// recorded range, such as a final key resampled past the last sample, are therefore kept as they were before
	// recordings could be paused.
	for (int32 ValidIndex = 0; ValidIndex < ValidSectionRecordings.Num(); ++ValidIndex)
	{
		FTransformSectionRecording& SectionRecording = *ValidSectionRecordings[ValidIndex];

		const TRangeBound<FFrameNumber> LowerBound = ValidIndex == 0
			? TRangeBound<FFrameNumber>::Open()
			: TRangeBound<FFrameNumber>::Inclusive(SectionRecording.Section->GetInclusiveStartFrame());

		const TRangeBound<FFrameNumber> UpperBound = ValidIndex == ValidSectionRecordings.Num() - 1
			? TRangeBound<FFrameNumber>::Open()
			: TRangeBound<FFrameNumber>::Exclusive(ValidSectionRecordings[ValidIndex + 1]->Section->GetInclusiveStartFrame());

		ApplyRootMotionToSection(SectionRecording, RootMotionKeys, TRange<FFrameNumber>(LowerBound, UpperBound));
	}
#endif // WITH_EDITOR
}

#if WITH_EDITOR

TArray<UMovieScene3DTransformTrackRecorder::FRootMotionKey> UMovieScene3DTransformTrackRecorder::BuildAnimationRootMotionKeys(const UMovieSceneAnimationTrackRecorder& InAnimTrackRecorder) const
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::BuildAnimationRootMotionKeys);
	TArray<FRootMotionKey> RootMotionKeys;

	if (!MovieScene.IsValid())
	{
		return RootMotionKeys;
	}

	const FFrameRate TickResolution = MovieScene->GetTickResolution();

	const TArray<FSkeletalAnimationSectionRecording>& AnimSectionRecordings = InAnimTrackRecorder.GetSectionRecordings();
	for (int32 AnimSectionIndex = 0; AnimSectionIndex < AnimSectionRecordings.Num(); ++AnimSectionIndex)
	{
		const FSkeletalAnimationSectionRecording& AnimSectionRecording = AnimSectionRecordings[AnimSectionIndex];
		const UAnimSequence* const AnimSequence = AnimSectionRecording.AnimSequence.Get();
		const UMovieSceneSkeletalAnimationSection* const AnimSection = AnimSectionRecording.Section.Get();
		if (!AnimSequence || !AnimSequence->GetSkeleton() || !AnimSection || !AnimSection->HasStartFrame())
		{
			continue;
		}

		// A section that kept its root bone already plays its root motion, so moving it onto the transform track would apply it twice.
		if (!AnimSectionRecording.bRootWasRemoved)
		{
			continue;
		}

		// The recorded component can be replaced between sections, so the asset and the transform come from the
		// component this section was recorded from rather than the current one.
		const USkinnedAsset* const SkinnedAsset = AnimSectionRecording.SkinnedAsset.Get();
		if (!SkinnedAsset)
		{
			continue;
		}

		const FTransform InvComponentTransform = AnimSectionRecording.ComponentTransform.Inverse();

		const FName RootBoneName = UE::MovieScene3DTransformTrackRecorder::Private::FindRootBoneName(*AnimSequence, *SkinnedAsset);
		if (RootBoneName == NAME_None)
		{
			UE_LOGF(LogTakesCore, Log, "No Root Found for (%ls)", *ResolveTargetObjectName());
			continue;
		}

		// This section's AnimSequence starts at time zero, so its keys are offset by the frame the section begins at.
		const FFrameNumber StartTime = AnimSection->GetInclusiveStartFrame();

		// An AnimSequence shorter than one sample is padded to a whole frame, placing its last key past where the section stopped. Keys
		// are therefore capped at the start of the next section so that they stay in timeline order. The last section is not capped.
		TOptional<FFrameNumber> NextSectionStartFrame;
		for (int32 NextAnimSectionIndex = AnimSectionIndex + 1; NextAnimSectionIndex < AnimSectionRecordings.Num(); ++NextAnimSectionIndex)
		{
			const UMovieSceneSkeletalAnimationSection* const NextAnimSection = AnimSectionRecordings[NextAnimSectionIndex].Section.Get();
			if (NextAnimSection && NextAnimSection->HasStartFrame())
			{
				NextSectionStartFrame = NextAnimSection->GetInclusiveStartFrame();
				break;
			}
		}

		// Need to revisit this when implementing the runtime implementation.
		const IAnimationDataModel* const DataModel = AnimSequence->GetDataModelInterface().GetInterface();
		for (int32 KeyIndex = 0; KeyIndex < DataModel->GetNumberOfKeys(); KeyIndex++)
		{
			const FTransform Transform = DataModel->GetBoneTrackTransform(RootBoneName, FFrameNumber(KeyIndex));
			const FFrameNumber AnimationFrame = (AnimSequence->GetTimeAtFrame(KeyIndex) * TickResolution).FloorToFrame();
			const FFrameNumber KeyFrame = StartTime + AnimationFrame;

			if (NextSectionStartFrame.IsSet() && KeyFrame >= NextSectionStartFrame.GetValue())
			{
				break;
			}

			RootMotionKeys.Add(FRootMotionKey{ KeyFrame, InvComponentTransform * Transform });
		}
	}

	return RootMotionKeys;
}

void UMovieScene3DTransformTrackRecorder::ApplyRootMotionToSection(FTransformSectionRecording& InOutSectionRecording, const TArray<FRootMotionKey>& InRootMotionKeys, const TRange<FFrameNumber>& InKeyRange) const
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::ApplyRootMotionToSection);
	// @todo: Known limitation. The recorded keys are replaced, or layered on, across the whole of InKeyRange. An animation section that kept
	// its root bone provides no root motion, so if root removal changes between animation sections within one transform section, the recorded
	// keys over the span that kept its root are lost. Root motion should only be applied over the spans that removed it.

	// An attachment means the recorded transform is relative to something the animation keys know nothing about, so
	// they are layered under what was recorded rather than replacing it. With nothing recorded there is nothing to
	// layer, and the transform the section started from is folded into the animation keys instead.
	const bool bIsAttached = bWasAttached && OwningTakeRecorderSource && InOutSectionRecording.DefaultTransform.IsSet();
	const bool bLayerRecordedKeys = bIsAttached && InOutSectionRecording.Keys.Num() > 0;
	const FTransform Relative = bIsAttached && InOutSectionRecording.Keys.Num() == 0
		? InOutSectionRecording.DefaultTransform.GetValue()
		: FTransform::Identity;

	// It is possible for animation recording to begin after transform recording does. In this case, any transforms recorded before
	// animation will have no root motion to replace it, so those keys should be held in the section as-is.
	UE::TrackRecorders::FBufferedTransformKeys SectionKeys;

	// Find the first Root Motion Frame so we know how many keys before it should be held.
	TOptional<FFrameNumber> FirstRootMotionFrame;
	for (const FRootMotionKey& RootMotionKey : InRootMotionKeys)
	{
		if (InKeyRange.Contains(RootMotionKey.Frame) && (!FirstRootMotionFrame.IsSet() || RootMotionKey.Frame < FirstRootMotionFrame.GetValue()))
		{
			FirstRootMotionFrame = RootMotionKey.Frame;
		}
	}

	// Initialize SectionKeys with all of the recorded keys up to the first root motion frame
	if (!bLayerRecordedKeys && FirstRootMotionFrame.IsSet())
	{
		SectionKeys = UE::MovieScene3DTransformTrackRecorder::Private::HoldRecordedKeysUntilFrame(InOutSectionRecording.Keys, FirstRootMotionFrame.GetValue());
	}

	const int32 NumHeldKeys = SectionKeys.Num();

	TOptional<FTransform> FirstSectionTransform;
	for (const FRootMotionKey& RootMotionKey : InRootMotionKeys)
	{
		if (!InKeyRange.Contains(RootMotionKey.Frame))
		{
			continue;
		}

		const FTransform Total = RootMotionKey.Transform * Relative;
		if (!FirstSectionTransform.IsSet())
		{
			FirstSectionTransform = Total;
		}

		SectionKeys.Add(Total, RootMotionKey.Frame);
	}

	if (!FirstSectionTransform.IsSet())
	{
		return;
	}

	// The first key of this section's root motion becomes the transform its channels default to, unless earlier recorded keys come first.
	if (NumHeldKeys == 0)
	{
		InOutSectionRecording.DefaultTransform = FirstSectionTransform.GetValue();
	}

	InOutSectionRecording.Keys = bLayerRecordedKeys ? SectionKeys.Collapse(InOutSectionRecording.Keys) : MoveTemp(SectionKeys);
}

#endif // WITH_EDITOR

EMovieSceneTrackRecorderPauseResult UMovieScene3DTransformTrackRecorder::PauseRecordingImpl(const FTimecode& InPauseTimecode, const FFrameNumber& InPauseFrame)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::PauseRecordingImpl);
	// Flush the key held back by the ShouldAddNewKey de-duplication to avoid dropping the last sample before pause.
	if (MovieSceneSection.IsValid() && PreviousFrame.IsSet())
	{
		BufferTransform(PreviousValue, PreviousFrame.GetValue());
	}

	// Closed even without a section, as left by a resume that found no object to record, so that a later resume can still open one.
	return EMovieSceneTrackRecorderPauseResult::ClosedSection;
}

void UMovieScene3DTransformTrackRecorder::ResumeRecordingImpl(const FTimecode& InResumeTimecode, const FFrameNumber& InResumeFrame)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::ResumeRecordingImpl);
	if (!MovieSceneTrack.IsValid())
	{
		return;
	}

	if (TStrongObjectPtr<UMovieScene3DTransformSection> StrongSection = MovieSceneSection.Pin())
	{
		// Hold the closed section over the pause up to the resume frame, without moving its end earlier than the last recorded key.
		const FFrameNumber CurrentEndFrame = StrongSection->HasEndFrame()
			? StrongSection->GetExclusiveEndFrame()
			: StrongSection->GetInclusiveStartFrame() + 1;
		StrongSection->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(FMath::Max(InResumeFrame, CurrentEndFrame)));
	}

	// Hand the closed section its keys and clear the active section.
	CloseActiveSection();

	if (!ObjectToRecord.IsValid())
	{
		return;
	}

	// Open a new section for the resumed recording. The transform serializer is deliberately left open across the pause as its
	// frame format has no concept of a section, and reopening it would truncate everything written before the pause.
	MovieSceneSection = UE::MovieScene3DTransformTrackRecorder::Private::CreateNewSection(*MovieSceneTrack);

	// Re-seed the per-section key state. This will then allow it to be set up again next sample.
	DefaultTransform.Reset();
	PreviousFrame.Reset();
	bSetFirstKey = true;
}

bool UMovieScene3DTransformTrackRecorder::HandleTargetReplacedOnResume(UObject* InNewObject)
{
	if (!::IsValid(InNewObject))
	{
		return false;
	}

	if (const USceneComponent* NewSceneComponent = Cast<USceneComponent>(InNewObject))
	{
		// The replacement keeps the binding and so the spawnable template, whose parent is found again on the replacement's owner by its path.
		if (!TemplateAttachParentPath.IsEmpty() && !TemplateAttachParent.IsValid())
		{
			USceneComponent* NewTemplateAttachParent = nullptr;
			if (AActor* NewOwner = NewSceneComponent->GetOwner())
			{
				NewTemplateAttachParent = FindObject<USceneComponent>(NewOwner, *TemplateAttachParentPath);
			}
			TemplateAttachParent = NewTemplateAttachParent;
		}

		// The host is asked again for the replacement's attach track recorder.
		bHasAttachTrackRecorder = false;
		AttachTrackRecorderQueryParent.Reset();
		return true;
	}

	return InNewObject->IsA<AActor>();
}

void UMovieScene3DTransformTrackRecorder::CancelTrackImpl()
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::CancelTrackImpl);
	if (TStrongObjectPtr<UMovieScene3DTransformTrack> StrongTrack = MovieSceneTrack.Pin())
	{
		// Every recorded section has been closed by now, so CancelTrack() has no current section to remove. Sections that were on the track
		// before recording started are tracked separately in SectionsToRemoveOnFinalize and must be left in place here.
		for (const FTransformSectionRecording& SectionRecording : SectionRecordings)
		{
			TStrongObjectPtr<UMovieScene3DTransformSection> StrongSection = SectionRecording.Section.Pin();

			if (StrongSection.IsValid() && StrongTrack->HasSection(*StrongSection.Get()))
			{
				StrongTrack->UMovieSceneTrack::RemoveSection(*StrongSection.Get());
			}
		}
	}

	SectionRecordings.Reset();
}

void UMovieScene3DTransformTrackRecorder::CloseActiveSection()
{
	if (MovieSceneSection.IsValid())
	{
		SectionRecordings.Add(FTransformSectionRecording
			{
				.Section = MovieSceneSection,
				.Keys = MoveTemp(BufferedTransforms),
				.DefaultTransform = DefaultTransform
			});
	}

	MovieSceneSection.Reset();
	BufferedTransforms = UE::TrackRecorders::FBufferedTransformKeys();
}

bool UMovieScene3DTransformTrackRecorder::LoadRecordedFile(const FString& FileName, UMovieScene *InMovieScene, TMap<FGuid, AActor*>& ActorGuidToActorMap,  TFunction<void()> InCompletionCallback)
{
	UE_SCOPED_TAKETRACKRECORDERS_TRACE(UMovieScene3DTransformTrackRecorder::LoadRecordedFile);
	bool bFileExists = TransformSerializer.DoesFileExist(FileName);
	if (bFileExists)
	{
		FText Error;
		FTransformFileHeader Header;

		if (TransformSerializer.OpenForRead(FileName, Header, Error))
		{
			TransformSerializer.GetDataRanges([this, InMovieScene, FileName, Header, InCompletionCallback](uint64 InMinFrameId, uint64 InMaxFrameId)
			{
				auto OnReadComplete = [this, InMovieScene, Header, InCompletionCallback]()
				{
					TArray<FTransformSerializedFrame> &InFrames = TransformSerializer.ResultData;
					if (InFrames.Num() > 0)
					{
						static FName Transform("Transform");
						MovieSceneTrack = InMovieScene->FindTrack<UMovieScene3DTransformTrack>(Header.Guid, Transform);
						if (!MovieSceneTrack.IsValid())
						{
							MovieSceneTrack = InMovieScene->AddTrack<UMovieScene3DTransformTrack>(Header.Guid);
						}
						else
						{
							MovieSceneTrack->RemoveAllAnimationData();
						}

						if (MovieSceneTrack.IsValid())
						{

							FFrameRate FileTickResolution = Header.TickResolution;
							FFrameRate TickResolution = InMovieScene->GetTickResolution();
							FFrameTime FrameTime;
							FFrameNumber CurrentFrame;

							MovieSceneSection = Cast<UMovieScene3DTransformSection>(MovieSceneTrack->CreateNewSection());

							MovieSceneTrack->UMovieSceneTrack::AddSection(*MovieSceneSection);
							TArrayView<FMovieSceneDoubleChannel*> DoubleChannels = MovieSceneSection->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();

							bool InFirst = true;
							// @todo: sequencer-timecode: this was previously never actually used - should it be??
							const ERichCurveInterpMode Interpolation = RCIM_Cubic;//AnimRecorder.IsValid() ? RCIM_Linear : RCIM_Cubic;
							TArray<FMovieSceneDoubleValue> TransX;
							TransX.SetNumUninitialized(InFrames.Num());
							TArray<FMovieSceneDoubleValue> TransY;
							TransY.SetNumUninitialized(InFrames.Num());
							TArray<FMovieSceneDoubleValue> TransZ;
							TransZ.SetNumUninitialized(InFrames.Num());
							TArray<FMovieSceneDoubleValue> RotX;
							RotX.SetNumUninitialized(InFrames.Num());
							TArray<FMovieSceneDoubleValue> RotY;
							RotY.SetNumUninitialized(InFrames.Num());
							TArray<FMovieSceneDoubleValue> RotZ;
							RotZ.SetNumUninitialized(InFrames.Num());
							TArray<FMovieSceneDoubleValue> ScaleX;
							ScaleX.SetNumUninitialized(InFrames.Num());
							TArray<FMovieSceneDoubleValue> ScaleY;
							ScaleY.SetNumUninitialized(InFrames.Num());
							TArray<FMovieSceneDoubleValue> ScaleZ;
							ScaleZ.SetNumUninitialized(InFrames.Num());
							TArray<FFrameNumber> Times;
							Times.SetNumUninitialized(InFrames.Num());

							int Index = 0;
							FMovieSceneDoubleValue NewValue;
							NewValue.InterpMode = RCIM_Cubic; //Linear if animation ? mz

							for (const FTransformSerializedFrame& SerializedFrame : InFrames)
							{
								const FSerializedTransform &Frame = SerializedFrame.Frame;

								FrameTime = FFrameRate::TransformTime(Frame.Time, FileTickResolution, TickResolution);
								CurrentFrame = FrameTime.FrameNumber;
								Times[Index] = CurrentFrame;

								if (InFirst)
								{
									MovieSceneSection->SetRange(TRange<FFrameNumber>::Inclusive(CurrentFrame, CurrentFrame));

									DoubleChannels[0]->SetDefault(Frame.Values[0]);
									DoubleChannels[1]->SetDefault(Frame.Values[1]);
									DoubleChannels[2]->SetDefault(Frame.Values[2]);
									DoubleChannels[3]->SetDefault(Frame.Values[3]);
									DoubleChannels[4]->SetDefault(Frame.Values[4]);
									DoubleChannels[5]->SetDefault(Frame.Values[5]);
									DoubleChannels[6]->SetDefault(Frame.Values[6]);
									DoubleChannels[7]->SetDefault(Frame.Values[7]);
									DoubleChannels[8]->SetDefault(Frame.Values[8]);
									InFirst = false;
								}

								NewValue.Value = Frame.Values[0];
								TransX[Index] = NewValue;
								NewValue.Value = Frame.Values[1];
								TransY[Index] = NewValue;
								NewValue.Value = Frame.Values[2];
								TransZ[Index] = NewValue;
								NewValue.Value = Frame.Values[3];
								RotX[Index] = NewValue;
								NewValue.Value = Frame.Values[4];
								RotY[Index] = NewValue;
								NewValue.Value = Frame.Values[5];
								RotZ[Index] = NewValue;
								NewValue.Value = Frame.Values[6];
								ScaleX[Index] = NewValue;
								NewValue.Value = Frame.Values[7];
								ScaleY[Index] = NewValue;
								NewValue.Value = Frame.Values[8];
								ScaleZ[Index] = NewValue;

								MovieSceneSection->ExpandToFrame(CurrentFrame);
								++Index;
							}
							DoubleChannels[0]->Set(Times, MoveTemp(TransX));
							DoubleChannels[1]->Set(Times, MoveTemp(TransY));
							DoubleChannels[2]->Set(Times, MoveTemp(TransZ));
							DoubleChannels[3]->Set(Times, MoveTemp(RotX));
							DoubleChannels[4]->Set(Times, MoveTemp(RotY));
							DoubleChannels[5]->Set(Times, MoveTemp(RotZ));
							DoubleChannels[6]->Set(Times, MoveTemp(ScaleX));
							DoubleChannels[7]->Set(Times, MoveTemp(ScaleY));
							DoubleChannels[8]->Set(Times, MoveTemp(ScaleZ));

						}
					}
					TransformSerializer.Close();
					InCompletionCallback();
				}; //callback

				TransformSerializer.ReadFramesAtFrameRange(InMinFrameId, InMaxFrameId, OnReadComplete);

			});
			return true;
		}
		else
		{
			TransformSerializer.Close();
		}
	}
	return false;
}

