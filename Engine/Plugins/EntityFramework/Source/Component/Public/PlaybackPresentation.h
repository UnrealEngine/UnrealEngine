// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Engine/TimerHandle.h"
#include "Misc/Optional.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"

class UWorld;
struct FPredictsReceivedField;

namespace verse
{
	class component;
	class particle_system_component;
	class sound_component;
}

namespace UE::SceneGraphPlayback
{
	/** What a sound_component or a particle_system_component decided to present. */
	enum class EPlaybackDecision : uint8
	{
		Start,
		Stop,
		/** Stop presenting an unconfirmed one-shot, letting a sound fade out. */
		Fade,
		/** A re-predicted play that was already presented: nothing is emitted to presenters. */
		Silent,
	};

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnPlaybackDecision, const verse::component& /*Component*/, EPlaybackDecision /*Decision*/);

	/** Broadcasts every playback decision in the process, for headless tests. */
	COMPONENT_API FOnPlaybackDecision& OnPlaybackDecision();

	inline constexpr float FadeOutSeconds = 0.1f;

	/**
	 * Cadence's world simulation state as predicted playback needs it.
	 * Component does not depend on Cadence, so CadenceSceneGraph implements this, installs it per world with SetPrediction,
	 * and drives NotifyFrameSettled.
	 */
	class IPlaybackPrediction
	{
	public:
		virtual ~IPlaybackPrediction() = default;

		/** Whether the world's server runs Cadence; on a client, whether or not Cadence runs locally too. */
		virtual bool IsServerRunning() const = 0;

		/** Whether Cadence is running locally in this world, so frames can be rewound and resimulated. */
		virtual bool IsRunning() const = 0;

		/** Whether a variable-tick partial step is advancing received server state to the capture instant. */
		virtual bool IsAligningServerState() const = 0;

		virtual uint64 GetFrame() const = 0;
		virtual uint64 GetOldestHistoryFrame() const = 0;
		virtual bool MapServerFrameToLocal(uint64 ServerFrame, uint64& OutLocalFrame) const = 0;

		/** Synchronized server simulation time in seconds when Cadence's cross-machine frame clock is aligned; unset before offset assignment or when inactive. */
		virtual TOptional<double> GetServerSimulationTimeSeconds() const = 0;

		/** Converts a Predicts payload ServerFrame stamp into server simulation seconds on the same scale as GetServerSimulationTimeSeconds, without needing the client's tick offset. */
		virtual TOptional<double> DecodeServerFrameTimeSeconds(uint64 ServerFrame) const = 0;

		/** Revises Component's captured predicted state after CallFrame from its live vars, leaving server-landed captures untouched. */
		virtual void ReviseCapturedPlaybackState(const UObject& Component, uint64 CallFrame) = 0;
	};

	void RegisterPlaybackFields();

	/** Installs Prediction for World, or removes it with null before either goes away. */
	COMPONENT_API void SetPrediction(const UWorld& World, IPlaybackPrediction* Prediction);

	/** Settles dirty playbacks at the end of World's forward frame (after any resim). */
	COMPONENT_API void NotifyFrameSettled(const UWorld& World);

	/** Marks Object's playback dirty if Object is a sound_component or particle_system_component. */
	COMPONENT_API void MarkPlaybackDirtyIfCue(UObject& Object);

	/** Whether Object is a sound_component or particle_system_component: its predicted playback is confirmed or taken back here, at its own deadline. */
	COMPONENT_API bool IsCue(const UObject& Object);

	/** PlayingInternal and StartCountInternal are rewindable. The record of what was presented is not. */
	class FPredictedPlayback
	{
	public:
		COMPONENT_API explicit FPredictedPlayback(verse::sound_component& InSound);
		COMPONENT_API explicit FPredictedPlayback(verse::particle_system_component& InParticle);
		COMPONENT_API ~FPredictedPlayback();
		FPredictedPlayback(const FPredictedPlayback&) = delete;
		FPredictedPlayback& operator=(const FPredictedPlayback&) = delete;

		/** Clears scene and staged server state on uninitialization while keeping the owner bound for future payloads or re-initialization. */
		COMPONENT_API void Reset();

		COMPONENT_API bool IsActive() const;

		COMPONENT_API void Play();
		COMPONENT_API void Stop();

		COMPONENT_API void OnEnteredScene();
		COMPONENT_API void OnLeftScene();
		COMPONENT_API void OnStartCounterReplicated();

		COMPONENT_API void MarkDirty();

		/** True before any Play has touched the component. */
		COMPONENT_API bool IsInDefaultState() const;

		bool IsPresenting() const
		{
			return bStartOutstanding;
		}

		uint32 GetNumPresentedStarts() const
		{
			return NumPresentedStarts;
		}

		void OnFieldsReceived(const UObject* WorldContext, TConstArrayView<FPredictsReceivedField> Fields, uint64 ServerFrame);
		void Settle();

	private:
		UWorld* GetWorld() const;
		bool IsOwnerEnabled() const;
		bool IsOwnerLoop() const;
		bool PresentsAsLoop() const;
		/** Whether SceneGraph.Predicts.ReplayEndedOneShotsAtFirstSight applies: the cvar is on and the owner presents, as the path without predicted playback replays only where it presents. */
		bool ReplaysAsWithoutPrediction() const;
		double GetLastPlayServerTime() const;
		void SetLastPlayServerTime(double ServerTime);
		void PresentDecision(EPlaybackDecision Decision);
		bool ReadPlaying() const;
		int64 ReadStartCount() const;
		void WriteRealState(UWorld& World, bool bPlaying, int64 StartCount);
		void NoteForwardCall(const UWorld& World);
		void DecideForwardPlay(UWorld& World);
		void DecideForwardStop(UWorld& World);
		struct FPlaybackState
		{
			bool bPlaying = false;
			int64 StartCount = 0;
			bool operator==(const FPlaybackState&) const = default;
		};
		bool ResolveLocalPrediction(const UWorld& World);
		void StorePlaybackState(const FPlaybackState& State);
		void AdvanceServerStartCounter(bool bPlaying);
		int64 ReadStartCounter() const;
		void ReconcileStartCounterFallback(UWorld& World, bool bNewStartCounterEpoch);
		struct FFirstPlaybackTime
		{
			double LastPlayTime = -1.0;
			uint64 ServerFrame = 0;
			double ClientReceiptTime = -1.0;
		};
		TOptional<bool> ShouldStartAtFirstSight(const UWorld& World, const FFirstPlaybackTime& Time) const;
		void DecideFirstSight(UWorld& World, FPlaybackState State, const FFirstPlaybackTime& Time);
		bool HasServerCounterpart(const UWorld& World);
		void Emit(EPlaybackDecision Decision);
		void CancelPendingWork();
		void EmitStart(UWorld& World);
		void EndIfStarted(EPlaybackDecision Decision);
		static double Patience(const UWorld& World);
		void ResetRecord();

		TWeakObjectPtr<verse::component> Component;
		bool bIsParticle = false;

		/** Kept so CancelPendingWork can remove this entry even after the component loses its world. */
		TObjectKey<const UWorld> ListedWorld;
		bool bInScene = false;
		bool bServerRooted = false;
		bool bKnownReplicatedOnClient = false;
		bool bUsingStartCounterFallback = false;
		int64 FallbackStartCounter = -1;
		bool bPresentedEnabled = true;

		bool bPresentedPlaying = false;
		int64 PresentedStartCount = 0;
		double LastHeardTime = -UE_BIG_NUMBER;
		TOptional<double> DifferenceSince;
		/** Received playback values, or their declared defaults before the first packet; never sampled from client prediction. */
		FPlaybackState LastServerState;
		bool bPredictionExpired = false;
		FTimerHandle ConfirmationTimer;
		TOptional<uint64> LastPredictedCallFrame;
		bool bStartOutstanding = false;
		uint32 NumPresentedStarts = 0;

		bool bAwaitingFirstValues = false;
		/** Set only when LastServerState came from a complete first-sight record. */
		TOptional<FFirstPlaybackTime> FirstServerPlayback;
		double SceneEntryClientTime = -1.0;
		TOptional<double> SceneEntryServerTime;
	};
}
