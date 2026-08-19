// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimePosing/Viewport/TimePosingViewportInteractor.h"

#include "Channels/MovieSceneChannelData.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Components/SceneComponent.h"
#include "ControlRig.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EditorModeManager.h"
#include "GameFramework/Actor.h"
#include "ISequencer.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "MovieSceneSignedObject.h"
#include "Rigs/RigHierarchy.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sequencer/MovieSceneControlRigParameterSection.h"
#include "Sequencer/MovieSceneControlRigParameterTrack.h"
#include "TimePosing/Sequencer/TimePosingSequencerExtension.h"
#include "TimePosing/TimePosingAlgorithm.h"
#include "TimePosing/TimePosingData.h"
#include "TimePosing/TimePosingSettings.h"
#include "TimePosing/TimePosingTool.h"
#include "Tracks/MovieScene3DTransformTrack.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TimePosingViewportInteractor)

namespace UE::AIE::TimePosing::Private
{
	/** @return number of float channels the supplied control type uses, or 0 for non-float controls. */
	static int32 GetFloatChannelCount(ERigControlType InType)
	{
		switch (InType)
		{
		case ERigControlType::Float:
		case ERigControlType::ScaleFloat:
			return 1;
		case ERigControlType::Vector2D:
			return 2;
		case ERigControlType::Position:
		case ERigControlType::Rotator:
		case ERigControlType::Scale:
			return 3;
		case ERigControlType::TransformNoScale:
			return 6;
		case ERigControlType::Transform:
		case ERigControlType::EulerTransform:
			return 9;
		default:
			return 0;
		}
	}

	/**
	 * Read the current channel values directly from the live control transform on the rig. This is
	 * what the channels would store if we keyed right now - used to compute the post-drag delta in
	 * OnGizmoInteractionEnded without having to wait for the keyframer to write the new key.
	 *
	 * Returns false (and leaves OutValues untouched) for unsupported control types.
	 */
	static bool ReadControlValuesAsChannelValues(UControlRig* InRig, FRigControlElement* InControl, TArray<float>& OutValues)
	{
		if (!InRig || !InControl)
		{
			return false;
		}

		const ERigControlType ControlType = InRig->GetHierarchy()->GetControlType(InControl);
		OutValues.Reset();

		switch (ControlType)
		{
		case ERigControlType::Float:
		case ERigControlType::ScaleFloat:
		{
			OutValues.Add(InRig->GetControlValue(InControl, ERigControlValueType::Current).Get<float>());
			return true;
		}
		case ERigControlType::Vector2D:
		{
			const FVector3f Value = InRig->GetControlValue(InControl, ERigControlValueType::Current).Get<FVector3f>();
			OutValues.Add(Value.X);
			OutValues.Add(Value.Y);
			return true;
		}
		case ERigControlType::Position:
		case ERigControlType::Scale:
		{
			const FVector3f Value = InRig->GetControlValue(InControl, ERigControlValueType::Current).Get<FVector3f>();
			OutValues.Add(Value.X);
			OutValues.Add(Value.Y);
			OutValues.Add(Value.Z);
			return true;
		}
		case ERigControlType::Rotator:
		{
			const FVector EulerAngle = InRig->GetHierarchy()->GetControlSpecifiedEulerAngle(InControl);
			OutValues.Add(static_cast<float>(EulerAngle.X));
			OutValues.Add(static_cast<float>(EulerAngle.Y));
			OutValues.Add(static_cast<float>(EulerAngle.Z));
			return true;
		}
		case ERigControlType::Transform:
		case ERigControlType::EulerTransform:
		case ERigControlType::TransformNoScale:
		{
			FTransform Transform = FTransform::Identity;
			if (ControlType == ERigControlType::TransformNoScale)
			{
				Transform = InRig->GetControlValue(InControl, ERigControlValueType::Current)
					.Get<FRigControlValue::FTransformNoScale_Float>().ToTransform();
			}
			else if (ControlType == ERigControlType::EulerTransform)
			{
				const FEulerTransform Euler = InRig->GetControlValue(InControl, ERigControlValueType::Current)
					.Get<FRigControlValue::FEulerTransform_Float>().ToTransform();
				Transform = Euler.ToFTransform();
			}
			else
			{
				Transform = InRig->GetControlValue(InControl, ERigControlValueType::Current)
					.Get<FRigControlValue::FTransform_Float>().ToTransform();
			}

			const FVector Translation = Transform.GetTranslation();
			OutValues.Add(static_cast<float>(Translation.X));
			OutValues.Add(static_cast<float>(Translation.Y));
			OutValues.Add(static_cast<float>(Translation.Z));

			const FVector Rotation = InRig->GetHierarchy()->GetControlSpecifiedEulerAngle(InControl);
			OutValues.Add(static_cast<float>(Rotation.X));
			OutValues.Add(static_cast<float>(Rotation.Y));
			OutValues.Add(static_cast<float>(Rotation.Z));

			if (ControlType != ERigControlType::TransformNoScale)
			{
				const FVector Scale = Transform.GetScale3D();
				OutValues.Add(static_cast<float>(Scale.X));
				OutValues.Add(static_cast<float>(Scale.Y));
				OutValues.Add(static_cast<float>(Scale.Z));
			}
			return true;
		}
		default:
			return false;
		}
	}

	static UMovieScene* GetFocusedMovieScene(const TSharedRef<ISequencer>& InSequencer)
	{
		UMovieSceneSequence* Sequence = InSequencer->GetFocusedMovieSceneSequence();
		return Sequence ? Sequence->GetMovieScene() : nullptr;
	}

	/**
	 * Restore the key at InFrame (if the channel has one) to InOriginalValue, the value sampled when
	 * the drag began.
	 *
	 * ApplyTimePosingDelta adds its weighted delta on top of whatever each key currently holds. When
	 * the editor's auto-key has already written the drag result into the playhead key before Time
	 * Posing runs, that key already carries the full observed change, so the add would double it. This
	 * happens on the actor path always (auto-key fires inside the gizmo-stop, before the
	 * OnEndObjectMovement broadcast) and on the Control Rig path whenever bAutoKeyOnRelease is off
	 * (control keys are written continuously through the drag). Rewinding the key to its pre-drag value
	 * first makes the delta land on the original baseline in every case; when the key was never touched
	 * this is a harmless no-op.
	 *
	 * Tangents are re-solved after the rewind: with bSetKeyOnBoundaries on, EnsureBoundaryKeys samples
	 * this channel via Evaluate before ApplyTimePosingDelta runs its own AutoSetTangents, so an auto
	 * tangent left over from the (larger) drag value would otherwise skew those samples.
	 */
	template<typename ChannelType>
	static void RestoreKeyToOriginalValue(ChannelType* InChannel, FFrameNumber InFrame, typename ChannelType::CurveValueType InOriginalValue)
	{
		if (!InChannel)
		{
			return;
		}

		using ChannelValueType = typename ChannelType::ChannelValueType;
		TMovieSceneChannelData<ChannelValueType> ChannelData = InChannel->GetData();
		const int32 KeyIndex = ChannelData.FindKey(InFrame);
		if (KeyIndex == INDEX_NONE)
		{
			return;
		}

		ChannelData.GetValues()[KeyIndex].Value = InOriginalValue;
		InChannel->AutoSetTangents();
	}
}

// ---------------------------------------------------------------------------
// UTimePosingViewportDelegateProxy
// ---------------------------------------------------------------------------

void UTimePosingViewportDelegateProxy::HandleGizmoStarted(FMultiControlRigElementSelection InteractionKeys, EControlRigInteractionType InteractionType)
{
	if (Owner)
	{
		Owner->OnGizmoInteractionStarted(InteractionKeys, InteractionType);
	}
}

void UTimePosingViewportDelegateProxy::HandleGizmoEnded(FMultiControlRigElementSelection InteractionKeys)
{
	if (Owner)
	{
		Owner->OnGizmoInteractionEnded(InteractionKeys);
	}
}

// ---------------------------------------------------------------------------
// FTimePosingViewportInteractor
// ---------------------------------------------------------------------------

namespace UE::AIE::TimePosing
{

	FTimePosingViewportInteractor::~FTimePosingViewportInteractor()
	{
		Stop();
	}

	void FTimePosingViewportInteractor::Start(FTimePosingSequencerExtension* InOwningExtension)
	{
		if (bBound)
		{
			return;
		}
		if (!InOwningExtension)
		{
			return;
		}
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("ControlRigEditor")))
		{
			return;
		}

		FControlRigEditMode* EditMode = static_cast<FControlRigEditMode*>(
			GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
		if (!EditMode)
		{
			return;
		}

		OwningExtension = InOwningExtension;

		Proxy.Reset(NewObject<UTimePosingViewportDelegateProxy>(GetTransientPackage()));
		Proxy->Owner = this;

		EditMode->OnGizmoInteractionStarted().AddDynamic(Proxy.Get(), &UTimePosingViewportDelegateProxy::HandleGizmoStarted);
		EditMode->OnGizmoInteractionEnded().AddDynamic(Proxy.Get(), &UTimePosingViewportDelegateProxy::HandleGizmoEnded);

		// AActor / USceneComponent viewport gizmo drags. These delegates are non-dynamic, so we bind
		// the struct directly without a UObject proxy.
		if (GEditor)
		{
			BeginObjectMovementHandle = GEditor->OnBeginObjectMovement().AddRaw(this, &FTimePosingViewportInteractor::OnActorMovementStarted);
			EndObjectMovementHandle = GEditor->OnEndObjectMovement().AddRaw(this, &FTimePosingViewportInteractor::OnActorMovementEnded);
		}

		// Deferred apply: watch for the pose key being committed, and drop pending poses when the
		// playhead moves. Both are cheap no-ops until a pose is actually pending.
		if (const TSharedPtr<ISequencer> Sequencer = OwningExtension->GetSequencer())
		{
			DataChangedHandle = Sequencer->OnMovieSceneDataChanged().AddRaw(this, &FTimePosingViewportInteractor::OnMovieSceneDataChanged);
			TimeChangedHandle = Sequencer->OnGlobalTimeChanged().AddRaw(this, &FTimePosingViewportInteractor::OnSequencerTimeChanged);
		}

		bBound = true;
	}

	void FTimePosingViewportInteractor::Stop()
	{
		if (!bBound)
		{
			Proxy.Reset();
			OwningExtension = nullptr;
			Snapshots.Reset();
			ActorSnapshots.Reset();
			PendingControlPoses.Reset();
			PendingActorPoses.Reset();
			return;
		}

		// The CR edit mode may have been torn down by now; be defensive.
		FControlRigEditMode* EditMode = static_cast<FControlRigEditMode*>(
			GLevelEditorModeTools().GetActiveMode(FControlRigEditMode::ModeName));
		if (EditMode && Proxy.IsValid())
		{
			EditMode->OnGizmoInteractionStarted().RemoveDynamic(Proxy.Get(), &UTimePosingViewportDelegateProxy::HandleGizmoStarted);
			EditMode->OnGizmoInteractionEnded().RemoveDynamic(Proxy.Get(), &UTimePosingViewportDelegateProxy::HandleGizmoEnded);
		}

		if (GEditor)
		{
			if (BeginObjectMovementHandle.IsValid())
			{
				GEditor->OnBeginObjectMovement().Remove(BeginObjectMovementHandle);
			}
			if (EndObjectMovementHandle.IsValid())
			{
				GEditor->OnEndObjectMovement().Remove(EndObjectMovementHandle);
			}
		}
		BeginObjectMovementHandle.Reset();
		EndObjectMovementHandle.Reset();

		if (OwningExtension)
		{
			if (const TSharedPtr<ISequencer> Sequencer = OwningExtension->GetSequencer())
			{
				if (DataChangedHandle.IsValid())
				{
					Sequencer->OnMovieSceneDataChanged().Remove(DataChangedHandle);
				}
				if (TimeChangedHandle.IsValid())
				{
					Sequencer->OnGlobalTimeChanged().Remove(TimeChangedHandle);
				}
			}
		}
		DataChangedHandle.Reset();
		TimeChangedHandle.Reset();

		if (Proxy.IsValid())
		{
			Proxy->Owner = nullptr;
			Proxy.Reset();
		}

		Snapshots.Reset();
		ActorSnapshots.Reset();
		PendingControlPoses.Reset();
		PendingActorPoses.Reset();
		OwningExtension = nullptr;
		bBound = false;
	}

	USceneComponent* FTimePosingViewportInteractor::GetMovableSceneComponent(UObject* InObject)
	{
		if (!InObject)
		{
			return nullptr;
		}
		if (AActor* AsActor = Cast<AActor>(InObject))
		{
			return AsActor->GetRootComponent();
		}
		return Cast<USceneComponent>(InObject);
	}

	UMovieScene3DTransformSection* FTimePosingViewportInteractor::FindActorTransformSection(const TSharedRef<ISequencer>& InSequencer, USceneComponent* InComponent) const
	{
		if (!InComponent)
		{
			return nullptr;
		}
		UMovieScene* MovieScene = Private::GetFocusedMovieScene(InSequencer);
		if (!MovieScene)
		{
			return nullptr;
		}

		// Try the component itself first; fall back to its owning actor (matches the
		// HasTransformTrack(component) -> actor fallback in F3DTransformTrackEditor::OnTransformChanged).
		auto FindTrackFor = [&](UObject* InObject) -> UMovieScene3DTransformTrack*
		{
			if (!InObject)
			{
				return nullptr;
			}
			const FGuid BindingGuid = InSequencer->GetHandleToObject(InObject, /*bCreateHandleIfMissing=*/false);
			if (!BindingGuid.IsValid())
			{
				return nullptr;
			}
			return MovieScene->FindTrack<UMovieScene3DTransformTrack>(BindingGuid);
		};

		UMovieScene3DTransformTrack* Track = FindTrackFor(InComponent);
		if (!Track)
		{
			Track = FindTrackFor(InComponent->GetOwner());
		}
		if (!Track)
		{
			return nullptr;
		}
		const TArray<UMovieSceneSection*>& AllSections = Track->GetAllSections();
		if (AllSections.Num() <= 0)
		{
			return nullptr;
		}

		UMovieSceneSection* SectionToKey = Track->GetSectionToKey() ? Track->GetSectionToKey() : AllSections[0];
		return Cast<UMovieScene3DTransformSection>(SectionToKey);
	}

	UMovieSceneControlRigParameterSection* FTimePosingViewportInteractor::FindSectionToKey(const TSharedRef<ISequencer>& InSequencer, UControlRig* InRig) const
	{
		const UMovieScene* MovieScene = Private::GetFocusedMovieScene(InSequencer);
		if (!MovieScene || !InRig)
		{
			return nullptr;
		}
		const TArray<FMovieSceneBinding>& Bindings = MovieScene->GetBindings();
		for (const FMovieSceneBinding& Binding : Bindings)
		{
			TArray<UMovieSceneTrack*> FoundTracks = MovieScene->FindTracks(UMovieSceneControlRigParameterTrack::StaticClass(), Binding.GetObjectGuid(), NAME_None);
			for (UMovieSceneTrack* Track : FoundTracks)
			{
				UMovieSceneControlRigParameterTrack* CRTrack = Cast<UMovieSceneControlRigParameterTrack>(Track);
				if (CRTrack && CRTrack->GetControlRig() == InRig)
				{
					return Cast<UMovieSceneControlRigParameterSection>(CRTrack->GetSectionToKey());
				}
			}
		}
		return nullptr;
	}

	void FTimePosingViewportInteractor::OnGizmoInteractionStarted(FMultiControlRigElementSelection InteractionKeys, EControlRigInteractionType InteractionType)
	{
		Snapshots.Reset();

		if (!OwningExtension || !OwningExtension->IsActive())
		{
			return;
		}

		const TSharedPtr<ISequencer> Sequencer = OwningExtension->GetSequencer();
		if (!Sequencer.IsValid())
		{
			return;
		}
		const TSharedRef<ISequencer> SequencerRef = Sequencer.ToSharedRef();

		const FFrameNumber CurrentFrame = SequencerRef->GetLocalTime().Time.GetFrame();

		const UTimePosingData* Data = (OwningExtension && OwningExtension->IsActive())
			? OwningExtension->GetTool()->GetData() : nullptr;
		if (!Data)
		{
			return;
		}

		if (CurrentFrame < Data->FarLeft || CurrentFrame > Data->FarRight)
		{
			return;
		}

		for (int32 RigIdx = 0; RigIdx < InteractionKeys.Rigs.Num(); ++RigIdx)
		{
			UControlRig* Rig = InteractionKeys.Rigs[RigIdx].Get();
			if (!Rig)
			{
				continue;
			}
			if (!InteractionKeys.KeysPerRig.IsValidIndex(RigIdx))
			{
				continue;
			}

			UMovieSceneControlRigParameterSection* Section = FindSectionToKey(SequencerRef, Rig);
			if (!Section)
			{
				continue;
			}

			const TArrayView<FMovieSceneFloatChannel* const> FloatChannels =
				Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();

			for (const FRigElementKey& ElementKey : InteractionKeys.KeysPerRig[RigIdx])
			{
				if (ElementKey.Type != ERigElementType::Control)
				{
					continue;
				}

				FRigControlElement* Control = Rig->FindControl(ElementKey.Name);
				if (!Control)
				{
					continue;
				}

				const FChannelMapInfo* ChannelInfo = Section->ControlChannelMap.Find(ElementKey.Name);
				if (!ChannelInfo)
				{
					continue;
				}

				const ERigControlType ControlType = Rig->GetHierarchy()->GetControlType(Control);
				const int32 ChannelCount = Private::GetFloatChannelCount(ControlType);
				if (ChannelCount <= 0)
				{
					continue;
				}

				FControlSnapshot Snapshot;
				Snapshot.WeakSection = Section;
				Snapshot.FirstChannelIndex = ChannelInfo->ChannelIndex;
				Snapshot.ChannelCount = ChannelCount;
				Snapshot.FrameAtStart = CurrentFrame;
				Snapshot.SectionSignature = Section->GetSignature();

				Snapshot.PreDragValues.SetNumZeroed(ChannelCount);
				for (int32 LocalIdx = 0; LocalIdx < ChannelCount; ++LocalIdx)
				{
					const int32 ChannelIndex = Snapshot.FirstChannelIndex + LocalIdx;
					if (!FloatChannels.IsValidIndex(ChannelIndex))
					{
						continue;
					}
					float Value = 0.0f;
					FloatChannels[ChannelIndex]->Evaluate(FFrameTime(CurrentFrame), Value);
					Snapshot.PreDragValues[LocalIdx] = Value;
				}

				FRigControlKey Key{ Rig, ElementKey.Name };
				Snapshots.Add(Key, MoveTemp(Snapshot));
			}
		}
	}

	void FTimePosingViewportInteractor::OnGizmoInteractionEnded(FMultiControlRigElementSelection InteractionKeys)
	{
		if (Snapshots.IsEmpty())
		{
			return;
		}

		const UTimePosingData* Data = (OwningExtension && OwningExtension->IsActive())
			? OwningExtension->GetTool()->GetData() : nullptr;
		if (!Data)
		{
			Snapshots.Reset();
			return;
		}

		for (TPair<FRigControlKey, FControlSnapshot>& Pair : Snapshots)
		{
			UControlRig* Rig = Pair.Key.WeakRig.Get();
			UMovieSceneControlRigParameterSection* Section = Pair.Value.WeakSection.Get();
			if (!Rig || !Section)
			{
				continue;
			}

			FRigControlElement* Control = Rig->FindControl(Pair.Key.ControlName);
			if (!Control)
			{
				continue;
			}

			TArray<float> PostValues;
			if (!Private::ReadControlValuesAsChannelValues(Rig, Control, PostValues)
				|| PostValues.Num() != Pair.Value.ChannelCount)
			{
				continue;
			}

			// Compute the full (weight-1) delta per channel; leave 0 for channels that didn't move or
			// whose frame is outside the falloff range.
			Pair.Value.FullDeltas.Init(0.0, Pair.Value.ChannelCount);
			bool bAnyDelta = false;
			for (int32 LocalIdx = 0; LocalIdx < Pair.Value.ChannelCount; ++LocalIdx)
			{
				const double ObservedDelta = static_cast<double>(PostValues[LocalIdx]) - static_cast<double>(Pair.Value.PreDragValues[LocalIdx]);
				if (FMath::IsNearlyZero(ObservedDelta))
				{
					continue;
				}
				const TOptional<double> FullDelta = Data->ComputeFullDelta(Pair.Value.FrameAtStart, ObservedDelta);
				if (FullDelta.IsSet())
				{
					Pair.Value.FullDeltas[LocalIdx] = *FullDelta;
					bAnyDelta = true;
				}
			}

			if (!bAnyDelta)
			{
				continue;
			}

			// Time Posing does not key on its own - it only spreads once the normal keying commits the
			// playhead key. If the section was already keyed during the drag (its signature advanced -
			// continuous autokey), the key is present now, so apply immediately. Otherwise defer and
			// wait for the key commit (OnMovieSceneDataChanged).
			if (Section->GetSignature() != Pair.Value.SectionSignature)
			{
				ApplyControlPose(Pair.Value);
			}
			else
			{
				PendingControlPoses.Add(Pair.Key, Pair.Value);
			}
		}

		Snapshots.Reset();
	}

	void FTimePosingViewportInteractor::OnActorMovementStarted(UObject& InObject)
	{
		if (!OwningExtension || !OwningExtension->IsActive())
		{
			return;
		}

		USceneComponent* Component = GetMovableSceneComponent(&InObject);
		if (!Component)
		{
			return;
		}

		const TSharedPtr<ISequencer> Sequencer = OwningExtension->GetSequencer();
		if (!Sequencer.IsValid())
		{
			return;
		}
		const TSharedRef<ISequencer> SequencerRef = Sequencer.ToSharedRef();

		UMovieScene3DTransformSection* Section = FindActorTransformSection(SequencerRef, Component);
		if (!Section)
		{
			// Not in our Sequencer (or no transform track for this binding) - ignore. Multi-Sequencer
			// safety: each extension's interactor short-circuits when the moved object isn't its own.
			return;
		}

		const TArrayView<FMovieSceneDoubleChannel* const> DoubleChannels =
			Section->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
		if (DoubleChannels.Num() < 9)
		{
			return;
		}

		const FFrameNumber CurrentFrame = SequencerRef->GetLocalTime().Time.GetFrame();

		FActorSnapshot Snapshot;
		Snapshot.WeakSection = Section;
		Snapshot.FrameAtStart = CurrentFrame;
		Snapshot.SectionSignature = Section->GetSignature();
		for (int32 ChannelIdx = 0; ChannelIdx < 9; ++ChannelIdx)
		{
			double Value = 0.0;
			DoubleChannels[ChannelIdx]->Evaluate(FFrameTime(CurrentFrame), Value);
			Snapshot.PreDragValues[ChannelIdx] = Value;
		}

		ActorSnapshots.Add(TWeakObjectPtr<UObject>(&InObject), MoveTemp(Snapshot));
	}

	void FTimePosingViewportInteractor::OnActorMovementEnded(UObject& InObject)
	{
		const TWeakObjectPtr<UObject> Key(&InObject);
		FActorSnapshot Snapshot;
		if (!ActorSnapshots.RemoveAndCopyValue(Key, Snapshot))
		{
			return;
		}

		if (!OwningExtension || !OwningExtension->IsActive())
		{
			return;
		}

		const UTimePosingData* Data = OwningExtension->GetTool()->GetData();
		if (!Data)
		{
			return;
		}

		USceneComponent* Component = GetMovableSceneComponent(&InObject);
		UMovieScene3DTransformSection* Section = Snapshot.WeakSection.Get();
		if (!Component || !Section)
		{
			return;
		}

		// Post-drag values come from the actor's live relative transform - this is what the autokey
		// will (or already did) write to the channels. Channel order matches CacheChannelProxy:
		// Location.X/Y/Z, Rotation.X/Y/Z (Roll/Pitch/Yaw), Scale.X/Y/Z.
		const FVector Translation = Component->GetRelativeLocation();
		const FRotator Rotation = Component->GetRelativeRotation();
		const FVector Scale = Component->GetRelativeScale3D();

		double PostValues[9];
		PostValues[0] = Translation.X;
		PostValues[1] = Translation.Y;
		PostValues[2] = Translation.Z;
		PostValues[3] = Rotation.Roll;
		PostValues[4] = Rotation.Pitch;
		PostValues[5] = Rotation.Yaw;
		PostValues[6] = Scale.X;
		PostValues[7] = Scale.Y;
		PostValues[8] = Scale.Z;

		// Compute the full delta per channel; leave 0 for channels that didn't move or are out of range.
		bool bAnyDelta = false;
		for (int32 ChannelIdx = 0; ChannelIdx < 9; ++ChannelIdx)
		{
			Snapshot.FullDeltas[ChannelIdx] = 0.0;
			const double ObservedDelta = PostValues[ChannelIdx] - Snapshot.PreDragValues[ChannelIdx];
			if (FMath::IsNearlyZero(ObservedDelta))
			{
				continue;
			}
			const TOptional<double> FullDelta = Data->ComputeFullDelta(Snapshot.FrameAtStart, ObservedDelta);
			if (FullDelta.IsSet())
			{
				Snapshot.FullDeltas[ChannelIdx] = *FullDelta;
				bAnyDelta = true;
			}
		}

		if (!bAnyDelta)
		{
			return;
		}

		// Apply now if the transform section was keyed during the drag (autokey fires inside the
		// gizmo-stop, so its signature has already advanced), otherwise defer until a key is committed.
		if (Section->GetSignature() != Snapshot.SectionSignature)
		{
			ApplyActorPose(Snapshot);
		}
		else
		{
			PendingActorPoses.Add(Key, Snapshot);
		}
	}

	void FTimePosingViewportInteractor::ApplyControlPose(FControlSnapshot& InSnapshot)
	{
		UMovieSceneControlRigParameterSection* Section = InSnapshot.WeakSection.Get();
		if (!Section || !OwningExtension || !OwningExtension->IsActive())
		{
			return;
		}

		const UTimePosingData* Data = OwningExtension->GetTool()->GetData();
		if (!Data)
		{
			return;
		}

		const UTimePosingSettings* Settings = GetDefault<UTimePosingSettings>();
		const bool bSetKeyOnBoundaries = Settings && Settings->bSetKeyOnBoundaries;
		const TSharedPtr<ISequencer> Sequencer = OwningExtension->GetSequencer();
		const EMovieSceneKeyInterpolation DefaultInterp = Sequencer.IsValid()
			? Sequencer->GetKeyInterpolation() : EMovieSceneKeyInterpolation::SmartAuto;

		const TArrayView<FMovieSceneFloatChannel* const> FloatChannels =
			Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();

		TGuardValue<bool> ApplyGuard(bApplyingPending, true);
		Section->Modify();

		for (int32 LocalIdx = 0; LocalIdx < InSnapshot.ChannelCount; ++LocalIdx)
		{
			if (!InSnapshot.FullDeltas.IsValidIndex(LocalIdx) || InSnapshot.FullDeltas[LocalIdx] == 0.0)
			{
				continue;
			}

			const int32 ChannelIndex = InSnapshot.FirstChannelIndex + LocalIdx;
			FMovieSceneFloatChannel* const Channel = FloatChannels.IsValidIndex(ChannelIndex)
				? FloatChannels[ChannelIndex] : nullptr;
			if (!Channel)
			{
				continue;
			}

			// The committed key at FrameAtStart holds the post-drag value; rewind it to the pre-drag
			// baseline so ApplyTimePosingDelta adds the weighted delta back to the original instead of
			// doubling it.
			Private::RestoreKeyToOriginalValue(Channel, InSnapshot.FrameAtStart, InSnapshot.PreDragValues[LocalIdx]);

			FMovieSceneFloatChannel* SingleChannel[1] = { Channel };
			ApplyTimePosingDelta<FMovieSceneFloatChannel>(
				TArrayView<FMovieSceneFloatChannel*>(SingleChannel, 1),
				/*InStartChannelIndex=*/ 0,
				/*InEndChannelIndex=*/ 0,
				InSnapshot.FullDeltas[LocalIdx],
				*Data,
				/*bInSetKeyOnBoundaries=*/ bSetKeyOnBoundaries,
				/*InDefaultInterpolation=*/ DefaultInterp);
		}
	}

	void FTimePosingViewportInteractor::ApplyActorPose(FActorSnapshot& InSnapshot)
	{
		UMovieScene3DTransformSection* Section = InSnapshot.WeakSection.Get();
		if (!Section || !OwningExtension || !OwningExtension->IsActive())
		{
			return;
		}

		const UTimePosingData* Data = OwningExtension->GetTool()->GetData();
		if (!Data)
		{
			return;
		}

		const UTimePosingSettings* Settings = GetDefault<UTimePosingSettings>();
		const bool bSetKeyOnBoundaries = Settings && Settings->bSetKeyOnBoundaries;
		const TSharedPtr<ISequencer> Sequencer = OwningExtension->GetSequencer();
		const EMovieSceneKeyInterpolation DefaultInterp = Sequencer.IsValid()
			? Sequencer->GetKeyInterpolation() : EMovieSceneKeyInterpolation::SmartAuto;

		const TArrayView<FMovieSceneDoubleChannel* const> DoubleChannels =
			Section->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
		if (DoubleChannels.Num() < 9)
		{
			return;
		}

		TGuardValue<bool> ApplyGuard(bApplyingPending, true);
		Section->Modify();

		for (int32 ChannelIdx = 0; ChannelIdx < 9; ++ChannelIdx)
		{
			if (InSnapshot.FullDeltas[ChannelIdx] == 0.0)
			{
				continue;
			}

			FMovieSceneDoubleChannel* Channel = DoubleChannels[ChannelIdx];
			if (!Channel)
			{
				continue;
			}

			Private::RestoreKeyToOriginalValue(Channel, InSnapshot.FrameAtStart, InSnapshot.PreDragValues[ChannelIdx]);

			FMovieSceneDoubleChannel* SingleChannel[1] = { Channel };
			ApplyTimePosingDelta<FMovieSceneDoubleChannel>(
				TArrayView<FMovieSceneDoubleChannel*>(SingleChannel, 1),
				/*InStartChannelIndex=*/ 0,
				/*InEndChannelIndex=*/ 0,
				InSnapshot.FullDeltas[ChannelIdx],
				*Data,
				/*bInSetKeyOnBoundaries=*/ bSetKeyOnBoundaries,
				/*InDefaultInterpolation=*/ DefaultInterp);
		}
	}

	void FTimePosingViewportInteractor::OnMovieSceneDataChanged(EMovieSceneDataChangeType InChangeType)
	{
		if (bApplyingPending || (PendingControlPoses.IsEmpty() && PendingActorPoses.IsEmpty()))
		{
			return;
		}

		// Control poses.
		{
			TArray<FRigControlKey> ToRemove;
			for (TPair<FRigControlKey, FControlSnapshot>& Pair : PendingControlPoses)
			{
				UMovieSceneControlRigParameterSection* Section = Pair.Value.WeakSection.Get();
				if (!Section)
				{
					ToRemove.Add(Pair.Key);
					continue;
				}
				if (Section->GetSignature() == Pair.Value.SectionSignature)
				{
					// Section untouched since the drag; keep waiting for the key commit.
					continue;
				}

				// The section changed. Apply only if a moved channel now carries a fresh key (value
				// changed from the pre-drag baseline) at the current frame - that is the committed pose.
				// Any other change discards the pending pose ("no unrelated changes" guard).
				const TArrayView<FMovieSceneFloatChannel* const> FloatChannels =
					Section->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();
				bool bCommitted = false;
				for (int32 LocalIdx = 0; LocalIdx < Pair.Value.ChannelCount; ++LocalIdx)
				{
					if (Pair.Value.FullDeltas[LocalIdx] == 0.0)
					{
						continue;
					}
					const int32 ChannelIndex = Pair.Value.FirstChannelIndex + LocalIdx;
					FMovieSceneFloatChannel* const Channel = FloatChannels.IsValidIndex(ChannelIndex)
						? FloatChannels[ChannelIndex] : nullptr;
					if (!Channel)
					{
						continue;
					}
					TMovieSceneChannelData<FMovieSceneFloatValue> ChannelData = Channel->GetData();
					const int32 KeyIndex = ChannelData.FindKey(Pair.Value.FrameAtStart);
					if (KeyIndex != INDEX_NONE
						&& !FMath::IsNearlyEqual((double)ChannelData.GetValues()[KeyIndex].Value, (double)Pair.Value.PreDragValues[LocalIdx]))
					{
						bCommitted = true;
						break;
					}
				}

				if (bCommitted)
				{
					ApplyControlPose(Pair.Value);
				}
				ToRemove.Add(Pair.Key);
			}
			for (const FRigControlKey& RemoveKey : ToRemove)
			{
				PendingControlPoses.Remove(RemoveKey);
			}
		}

		// Actor poses.
		{
			TArray<TWeakObjectPtr<UObject>> ToRemove;
			for (TPair<TWeakObjectPtr<UObject>, FActorSnapshot>& Pair : PendingActorPoses)
			{
				UMovieScene3DTransformSection* Section = Pair.Value.WeakSection.Get();
				if (!Section)
				{
					ToRemove.Add(Pair.Key);
					continue;
				}
				if (Section->GetSignature() == Pair.Value.SectionSignature)
				{
					continue;
				}

				const TArrayView<FMovieSceneDoubleChannel* const> DoubleChannels =
					Section->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();
				bool bCommitted = false;
				for (int32 ChannelIdx = 0; ChannelIdx < 9 && ChannelIdx < DoubleChannels.Num(); ++ChannelIdx)
				{
					if (Pair.Value.FullDeltas[ChannelIdx] == 0.0)
					{
						continue;
					}
					FMovieSceneDoubleChannel* Channel = DoubleChannels[ChannelIdx];
					if (!Channel)
					{
						continue;
					}
					TMovieSceneChannelData<FMovieSceneDoubleValue> ChannelData = Channel->GetData();
					const int32 KeyIndex = ChannelData.FindKey(Pair.Value.FrameAtStart);
					if (KeyIndex != INDEX_NONE
						&& !FMath::IsNearlyEqual(ChannelData.GetValues()[KeyIndex].Value, Pair.Value.PreDragValues[ChannelIdx]))
					{
						bCommitted = true;
						break;
					}
				}

				if (bCommitted)
				{
					ApplyActorPose(Pair.Value);
				}
				ToRemove.Add(Pair.Key);
			}
			for (const TWeakObjectPtr<UObject>& RemoveKey : ToRemove)
			{
				PendingActorPoses.Remove(RemoveKey);
			}
		}
	}

	void FTimePosingViewportInteractor::OnSequencerTimeChanged()
	{
		// The playhead moved - any pending pose was scoped to the old frame, so drop it.
		InvalidatePending();
	}

	void FTimePosingViewportInteractor::InvalidatePending()
	{
		PendingControlPoses.Reset();
		PendingActorPoses.Reset();
	}
}
