// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Resimulation for one Chaos solver, owned by the solver but not implemented by it.
// Holds the externally driven phase machinery and the driver claim.

#pragma once

#include "Chaos/ParticleDirtyFlags.h"
#include "Chaos/ParticleHandleFwd.h"
#include "Chaos/PhysicsObject.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "CoreTypes.h"

#include <atomic>

class IPhysicsProxyBase;

namespace Chaos
{
	class FPBDRigidsSolver;
	class FRewindData;
	class ISimCallbackObject;
	struct FDirtyProxy;
	struct FPushPhysicsData;
	struct FSimCallbackInput;

	/** Resimulation for one solver: a driver claims it, then walks QueryResimRange -> BeginResimulation -> per step BeginStepMarshalling/EndStepMarshalling/ResimulateStep -> EndResimulation. */
	class FPhysicsResimulationManager
	{
	public:
		explicit FPhysicsResimulationManager(FPBDRigidsSolver& InSolver)
			: Solver(InSolver)
		{
		}

		/** Exclusive claim keyed on an opaque owner, so two drivers cannot interleave rewinds. Game thread only; Release is refused while a resim is open. */
		CHAOS_API bool AcquireDriver(const void* InOwner);
		CHAOS_API void ReleaseDriver(const void* InOwner);

		/** True while any external driver owns this solver's resim. Safe from any thread. */
		CHAOS_API bool IsDriven() const;

		/** True while this owner holds the claim. */
		CHAOS_API bool IsDrivenBy(const void* InOwner) const;

		/** The step range the solver is willing to resimulate, oldest to head; false when it will not resimulate anything. */
		CHAOS_API bool QueryResimRange_External(int32& OutFirstStep, int32& OutLastStep);

		/** Steal the recorded push data for the range and rewind; false when the solver refuses (not driven, a resim already open, no history, rewind disallowed, bubble resim enabled). */
		CHAOS_API bool BeginResimulation_External(int32& ResimStep, int32 LastStep);

		/** Advance one resimulated step, consuming that step's recorded push data and any game-thread writes marshalled for it. Step must be the solver's current frame. */
		CHAOS_API void ResimulateStep_External(int32 Step, bool bFirst);

		/** Close the resim: finish any steps the driver skipped on recorded push data, restore sync state, release stolen history and overlays. Only valid after a successful Begin. */
		CHAOS_API void EndResimulation_External();

		/** Bracket the game thread's resimulation so its physics writes marshal for THAT step. Closes before ResimulateStep_External, which consumes what the bracket captured. */
		CHAOS_API void BeginStepMarshalling_External(int32 Step);
		CHAOS_API void EndStepMarshalling_External(int32 Step);

		/** Frame-only request: a game-thread-only divergence has no proxy to correct, but both halves must rewind to the same frame. Counted as a request of the last simulated frame, so it takes the older of itself and any request made while that frame was stepped. */
		CHAOS_API void RequestResimFrame_External(int32 LocalFrame);

		/** Declare which physics objects the driver re-derives, so rewind data classifies them FullResim instead of reading object state. Never while a resim is open: the rewind already classified its particles. */
		CHAOS_API void SetFullResimObjects_External(TConstArrayView<FConstPhysicsObjectHandle> PhysicsObjects);

	private:
		/** The solver calls the physics-thread hooks below from its own step, rewind and proxy-destroy tasks. */
		friend class FPBDRigidsSolver;

		/** Apply the push data the driver marshalled for this step, on top of the recorded push data just processed. No-op outside an externally driven resim. */
		void ApplyResimStepPushData_Internal();

		/** The stock, solver-driven resimulation: decides whether to rewind and, if so, resimulates the whole range itself. Stands down while an external driver owns resim. */
		void ConditionalApplyRewind_Internal();

		/** Null every FullResim declaration entry for a physics object about to be freed, so no entry is left dangling. */
		void OnPhysicsObjectDestroyed_Internal(FConstPhysicsObjectHandle PhysicsObject);

		bool HasFullResimObjects_Internal() const { return !ExternalResimFullResimObjects.IsEmpty(); }

		/** Wait for outstanding solver tasks, then run Func inline under physics-thread context, which is what lets each _External phase call its _Internal counterpart. */
		template <typename FuncType>
		void RunInPhysicsThreadContext(FuncType&& Func);

		/** Valid between Begin and End only; members because the phases span separate physics-thread invocations. */
		TArray<FPushPhysicsData*> ExternalResimRecordedPushData;
		FPushPhysicsData* ExternalResimConsumerData = nullptr;
		int32 ExternalResimFirstStep = INDEX_NONE;
		int32 ExternalResimLastStep = INDEX_NONE;

		/** Set when a step could not advance; later steps of the same resim are skipped instead of tripping the frame check. */
		bool bExternalResimStalled = false;

		/** Wall-clock start of the current resim for FResimDebugInfo; a raw timestamp rather than FDurationTimer because the resim spans separate invocations. */
		double ExternalResimStartTime = 0.0;

		/** Physics-thread bodies of the public phases above, a 1:1 slice of the stock loop. Driven through those phases, never called directly. */
		int32 QueryExternalResimRange_Internal(int32& OutLastStep);
		bool BeginExternalResim_Internal(int32& ResimStep, int32 LastStep);
		void StepExternalResim_Internal(int32 Step, bool bFirst);
		void EndExternalResim_Internal();
		void RequestExternalResimFrame_Internal(int32 LocalFrame);
		void SetExternalResimFullResimObjects_Internal(TConstArrayView<FConstPhysicsObjectHandle> PhysicsObjects);

		/** True between a successful Begin and its End. */
		bool IsExternalResimOpen() const;

		/** Drop destroyed entries, then resolve and force the unresolved live ones; returns how many are resolved. */
		int32 RefreshExternalResimFullResimObjects_Internal();

		/** Unresolve entries whose physics object no longer resolves to the cached particle, so the refresh re-forces the current one. */
		void InvalidateDestroyedFullResimObjects_Internal();

		/** Overlay buffers the game thread stranded; it cannot free them itself because the push-data pool is a TSpscQueue produced only by the physics thread. */
		TArray<FPushPhysicsData*> StrandedResimOverlays;

		/** Return any game-thread-stranded overlay buffers to the pool. Physics thread only. */
		void FreeStrandedResimOverlays_Internal();

		/** Return every pooled push-data buffer this resim still holds - unconsumed overlay, parked overlay and game-thread strandings - in one call, so a fourth kind of leftover cannot be forgotten in the teardown. Physics thread only. */
		void FreeAllResimOverlays_Internal();

		/** One entry of the external driver's standing FullResim declaration. */
		struct FExternalResimFullResimEntry
		{
			/** The physics object as declared by the game thread; nulled by OnPhysicsObjectDestroyed_Internal before its proxy frees it. */
			FConstPhysicsObjectHandle PhysicsObject = nullptr;

			/** Particle it resolved to, or null. Cached so retraction is a pointer-identity Remove rather than a re-resolve through a possibly dead physics object. */
			const FGeometryParticleHandle* ResolvedParticle = nullptr;
		};

		/** The standing FullResim declaration, including objects whose particle is not reachable yet, so the refresh can retry them. */
		TArray<FExternalResimFullResimEntry> ExternalResimFullResimObjects;

		/** Frame F's recorded push data within the range stolen by BeginExternalResim_Internal, or null if out of range. */
		FPushPhysicsData* FindRecordedResimPushData(int32 Step) const;

		/** Drops the recorded pass's writes for every proxy the resim re-pushed this step, so a re-pushed proxy has one source of state instead of two. */
		void SuppressRecordedWritesForRepushedProxies_Internal(FPushPhysicsData& Recorded);

		/** True when ApplyResimStepPushData_Internal will apply the overlay rather than refuse it. */
		bool IsExternalResimOverlayApplicable_Internal() const;

		/** Put back the recorded flags the suppression cleared, once the recorded pass has run, so the history buffer keeps its original writes. */
		void RestoreSuppressedRecordedWrites_Internal();

		/** Recorded flags the suppression cleared this step; a member so the per-step pass does not allocate. */
		TArray<TPair<FDirtyProxy*, FDirtyChaosPropertyFlags>> SuppressedRecordedFlags;

		/** Logs every force and torque a resim step will apply, and whether each came from the overlay or the recorded pass. Call before the suppression. */
		void LogResimStepDynamics_Internal(int32 Step, FPushPhysicsData& Recorded);

		/** Proxies the resim re-pushed this step; a member rather than a local so the per-step suppression pass does not allocate. */
		TSet<const IPhysicsProxyBase*> RepushedProxiesScratch;

		/** Proxies the current step's recorded pass snapshotted (pushed and not suppressed), whose history recording the overlay must not repeat; a member so the per-step pass does not allocate. */
		TSet<const IPhysicsProxyBase*> RecordedProxiesScratch;

		/** Frees the buffer parked by ApplyResimStepPushData_Internal. MUST be called after the advance, never before - see ExternalResimOverlayPendingFree. */
		void FreeExternalResimOverlay_Internal();

		/** Push data marshalled from the game thread's resimulation of the current step, applied by ProcessPushedData_Internal as an overlay on top of the recorded data. */
		FPushPhysicsData* ExternalResimOverlayData = nullptr;

		/** The applied overlay, held alive until after the advance consumes it; freeing at the apply site would drop NumSteps to 0 and the step would advance with no input at all. */
		FPushPhysicsData* ExternalResimOverlayPendingFree = nullptr;

		/** A forward frame's producer input, parked for one step's marshalling bracket. */
		struct FParkedProducerInput
		{
			ISimCallbackObject* Callback = nullptr;
			FSimCallbackInput* Input = nullptr;
		};

		/** Parked by BeginStepMarshalling_External so replay writes allocate fresh inputs instead of landing in the next forward frame; restored by EndStepMarshalling_External. */
		TArray<FParkedProducerInput> ExternalResimParkedProducerInputs;

#if WITH_CHAOS_VISUAL_DEBUGGER
		/** Latched at Begin so every phase frames the resim consistently even if tracing is toggled mid-resim. */
		bool bExternalResimCVDTracing = false;
		bool bExternalResimCVDTracingDetails = false;
#endif

		FPBDRigidsSolver& Solver;

		/** Non-null while an external driver owns resim; written on the game thread, read on the physics thread by ConditionalApplyRewind_Internal. */
		std::atomic<const void*> DriverOwner{ nullptr };
	};
}
