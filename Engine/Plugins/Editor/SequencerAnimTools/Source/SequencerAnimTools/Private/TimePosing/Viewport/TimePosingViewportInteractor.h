// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "EditMode/ControlRigEditMode.h"
#include "Misc/FrameNumber.h"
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
		 * Called by UTimePosingViewportDelegateProxy::HandleGizmoEnded - computes the per-channel delta
		 * and applies the weighted Time Posing falloff. When bAutoKeyOnRelease is off, control keys are
		 * written continuously through the drag, so the key at FrameAtStart is rewound to its pre-drag
		 * value before the algorithm runs to avoid double-applying.
		 */
		void OnGizmoInteractionEnded(FMultiControlRigElementSelection InteractionKeys);

		/**
		 * Bound to GEditor->OnBeginObjectMovement - fires when a viewport gizmo drag begins on an
		 * AActor or USceneComponent. Snapshots the 9 transform-section double channel values at
		 * the current frame.
		 */
		void OnActorMovementStarted(UObject& InObject);

		/**
		 * Bound to GEditor->OnEndObjectMovement - fires when a viewport gizmo drag ends. Computes
		 * the per-channel delta against the snapshot and applies the weighted Time Posing falloff.
		 * Sequencer's autokey has already written a key at FrameAtStart by the time this fires, so the
		 * current-frame key is rewound to its pre-drag value before the algorithm runs to avoid
		 * double-applying (same guard as the Control Rig path).
		 */
		void OnActorMovementEnded(UObject& InObject);

	private:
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
		};

		TMap<TWeakObjectPtr<UObject>, FActorSnapshot> ActorSnapshots;

		FDelegateHandle BeginObjectMovementHandle;
		FDelegateHandle EndObjectMovementHandle;

		/** Raw back-pointer to the extension that owns this struct. Set in Start(), valid until Stop(). */
		FTimePosingSequencerExtension* OwningExtension = nullptr;

		/** Created in Start, destroyed in Stop. Holds the UFUNCTIONs that the dynamic delegates bind to. */
		TStrongObjectPtr<UTimePosingViewportDelegateProxy> Proxy;

		bool bBound = false;
	};
}
