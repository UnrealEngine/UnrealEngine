// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "EditMode/ControlRigEditMode.h"
#include "Misc/FrameNumber.h"
#include "Misc/Guid.h"
#include "Rigs/RigHierarchyDefines.h"
#include "UObject/Object.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#include "TimePosingViewportInteractor.generated.h"

class AActor;
class ISequencer;
class UControlRig;
class UMovieScene3DTransformSection;
class UMovieSceneControlRigParameterSection;
class USceneComponent;
enum class EMovieSceneDataChangeType;

namespace UE::AIE::TimePosing
{
	class FTimePosingSequencerExtension;
	struct FTimePosingViewportInteractor;
}

/**
 * Minimal UObject whose only job is to be the dynamic-multicast-delegate sink for
 * FControlRigEditMode's gizmo events. Forwards each call to the owning struct via a raw
 * back-pointer. Co-located in this file alongside FTimePosingViewportInteractor because it
 * exists purely to bridge the UFUNCTION-on-UObject requirement of DYNAMIC delegates.
 *
 * Lifecycle: created by FTimePosingViewportInteractor::Start and held by a TStrongObjectPtr on
 * that struct; reset to null by FTimePosingViewportInteractor::Stop. Owner is always valid while
 * the proxy is alive because the struct outlives any proxy it has created.
 */
UCLASS()
class UTimePosingViewportDelegateProxy : public UObject
{
	GENERATED_BODY()

public:
	/** Set by FTimePosingViewportInteractor::Start; cleared (implicitly) when the proxy is destroyed. */
	UE::AIE::TimePosing::FTimePosingViewportInteractor* Owner = nullptr;

	UFUNCTION()
	void HandleGizmoStarted(FMultiControlRigElementSelection InteractionKeys, EControlRigInteractionType InteractionType);

	UFUNCTION()
	void HandleGizmoEnded(FMultiControlRigElementSelection InteractionKeys);
};

namespace UE::AIE::TimePosing
{
	/**
	 * Plain C++ struct held by value on FTimePosingSequencerExtension. Drives the
	 * viewport-gizmo -> weighted-key-delta machinery for a single Sequencer.
	 *
	 * Lifecycle is driven directly by FTimePosingSequencerExtension::SetActive:
	 *  - SetActive(true) calls Start(this) -> creates the UTimePosingViewportDelegateProxy,
	 *    resolves the active FControlRigEditMode, AddDynamic'es the gizmo delegates.
	 *  - SetActive(false) calls Stop() -> RemoveDynamic'es the gizmo delegates, releases the proxy.
	 *  - Extension destructor calls Stop() so any still-bound delegates are cleaned up.
	 *
	 * Multi-Sequencer: each extension has its own struct; each binds independently to the global
	 * FControlRigEditMode. When a gizmo broadcast fires, all bound proxies receive it, but
	 * FindSectionToKey returns null when the manipulated rig isn't in this Sequencer's movie
	 * scene, so foreign extensions short-circuit with no work.
	 */
	struct FTimePosingViewportInteractor
	{
		FTimePosingViewportInteractor() = default;
		~FTimePosingViewportInteractor();

		// Held by value on the extension and identity matters (proxy holds a raw back-pointer to us),
		// so disable copy/move.
		FTimePosingViewportInteractor(const FTimePosingViewportInteractor&) = delete;
		FTimePosingViewportInteractor& operator=(const FTimePosingViewportInteractor&) = delete;
		FTimePosingViewportInteractor(FTimePosingViewportInteractor&&) = delete;
		FTimePosingViewportInteractor& operator=(FTimePosingViewportInteractor&&) = delete;

		/** Bind to FControlRigEditMode gizmo events. Idempotent: subsequent calls before Stop() no-op. */
		void Start(FTimePosingSequencerExtension* InOwningExtension);

		/** Unbind from FControlRigEditMode and release the proxy. Idempotent: safe if Start was never called. */
		void Stop();

		/** @return true if currently bound to the CR edit mode (between Start and Stop). */
		bool IsBound() const { return bBound; }

		/** Called by UTimePosingViewportDelegateProxy::HandleGizmoStarted - snapshots channel values per control. */
		void OnGizmoInteractionStarted(FMultiControlRigElementSelection InteractionKeys, EControlRigInteractionType InteractionType);

		/**
		 * Called by UTimePosingViewportDelegateProxy::HandleGizmoEnded - computes the per-control,
		 * per-channel delta and either applies it (if a key was already committed at the current frame
		 * during the drag - e.g. continuous autokey) or defers it until a key is committed. See
		 * OnMovieSceneDataChanged. Time Posing does not create keys itself; it only spreads the falloff
		 * once the normal keying writes the playhead key.
		 */
		void OnGizmoInteractionEnded(FMultiControlRigElementSelection InteractionKeys);

		/**
		 * Bound to GEditor->OnBeginObjectMovement - fires when a viewport gizmo drag begins on an
		 * AActor or USceneComponent. Snapshots the 9 transform-section double channel values (and the
		 * section signature) at the current frame.
		 */
		void OnActorMovementStarted(UObject& InObject);

		/**
		 * Bound to GEditor->OnEndObjectMovement - fires when a viewport gizmo drag ends. Computes the
		 * per-channel delta and, as with the Control Rig path, applies it now if the transform section
		 * was already keyed during the drag (autokey) or defers it until a key is committed.
		 */
		void OnActorMovementEnded(UObject& InObject);

	private:
		/**
		 * Bound to ISequencer::OnMovieSceneDataChanged while a pose is pending. For each pending
		 * snapshot whose section signature advanced, applies the stored delta if the pose key is now
		 * present at the current frame, or discards it if the section changed for some other reason
		 * (the "no unrelated change" guard). Ignored while bApplyingPending is set (re-entrancy).
		 */
		void OnMovieSceneDataChanged(EMovieSceneDataChangeType InChangeType);

		/** Bound to ISequencer::OnGlobalTimeChanged - discards any pending pose (the playhead moved). */
		void OnSequencerTimeChanged();

		/** Drop any armed/pending snapshots without applying them. */
		void InvalidatePending();

		UMovieSceneControlRigParameterSection* FindSectionToKey(const TSharedRef<ISequencer>& InSequencer, UControlRig* InRig) const;

		/** @return the actor's RootComponent for an AActor input, or the cast component for a USceneComponent input. */
		static USceneComponent* GetMovableSceneComponent(UObject* InObject);

		/** Locate the UMovieScene3DTransformSection bound to InComponent (or its owning actor) in InSequencer's focused movie scene. */
		UMovieScene3DTransformSection* FindActorTransformSection(const TSharedRef<ISequencer>& InSequencer, USceneComponent* InComponent) const;

		/** Per-control snapshot of the float channel values at the moment the gizmo drag started. */
		struct FControlSnapshot
		{
			TWeakObjectPtr<UMovieSceneControlRigParameterSection> WeakSection;
			int32 FirstChannelIndex = INDEX_NONE;
			int32 ChannelCount = 0;
			FFrameNumber FrameAtStart;
			TArray<float> PreDragValues;

			/** Full (weight-1) delta per channel, computed on drag end; 0 for channels that didn't move. */
			TArray<double> FullDeltas;

			/** Section signature at drag start; used to detect when the pose key gets committed. */
			FGuid SectionSignature;
		};

		struct FRigControlKey
		{
			TWeakObjectPtr<UControlRig> WeakRig;
			FName ControlName;

			friend uint32 GetTypeHash(const FRigControlKey& InKey)
			{
				return HashCombine(GetTypeHash(InKey.WeakRig), GetTypeHash(InKey.ControlName));
			}
			bool operator==(const FRigControlKey& InOther) const
			{
				return WeakRig == InOther.WeakRig && ControlName == InOther.ControlName;
			}
		};

		TMap<FRigControlKey, FControlSnapshot> Snapshots;

		/**
		 * Snapshot of the 9 transform-section double channel values at the moment a viewport drag
		 * began. The channel order matches UMovieScene3DTransformSection::CacheChannelProxy:
		 * 0..2 Location.X/Y/Z, 3..5 Rotation.X/Y/Z (Roll/Pitch/Yaw), 6..8 Scale.X/Y/Z.
		 */
		struct FActorSnapshot
		{
			TWeakObjectPtr<UMovieScene3DTransformSection> WeakSection;
			FFrameNumber FrameAtStart;
			double PreDragValues[9] = { 0,0,0, 0,0,0, 1,1,1 };

			/** Full (weight-1) delta per channel, computed on drag end; 0 for channels that didn't move. */
			double FullDeltas[9] = {};

			/** Section signature at drag start; used to detect when the pose key gets committed. */
			FGuid SectionSignature;
		};

		TMap<TWeakObjectPtr<UObject>, FActorSnapshot> ActorSnapshots;

		/**
		 * Poses whose delta was computed on drag-end but whose key had not been committed yet - held
		 * until OnMovieSceneDataChanged observes the key at the current frame (or discards them). Same
		 * snapshot structs, now carrying FullDeltas + the drag-start section signature.
		 */
		TMap<FRigControlKey, FControlSnapshot> PendingControlPoses;
		TMap<TWeakObjectPtr<UObject>, FActorSnapshot> PendingActorPoses;

		/**
		 * Apply one pending pose to its channels: rewind the committed key at FrameAtStart to the
		 * pre-drag value, then spread the weighted delta (ApplyTimePosingDelta), sealing boundaries if
		 * enabled. Guarded by bApplyingPending. No-op when the delta on a channel is zero.
		 */
		void ApplyControlPose(FControlSnapshot& InSnapshot);
		void ApplyActorPose(FActorSnapshot& InSnapshot);

		FDelegateHandle BeginObjectMovementHandle;
		FDelegateHandle EndObjectMovementHandle;

		/** OnMovieSceneDataChanged / OnGlobalTimeChanged subscriptions, live while bound. */
		FDelegateHandle DataChangedHandle;
		FDelegateHandle TimeChangedHandle;

		/** Re-entrancy guard: set while ApplyControlPose/ApplyActorPose mutate channels. */
		bool bApplyingPending = false;

		/** Raw back-pointer to the extension that owns this struct. Set in Start(), valid until Stop(). */
		FTimePosingSequencerExtension* OwningExtension = nullptr;

		/** Created in Start, destroyed in Stop. Holds the UFUNCTIONs that the dynamic delegates bind to. */
		TStrongObjectPtr<UTimePosingViewportDelegateProxy> Proxy;

		bool bBound = false;
	};
}
