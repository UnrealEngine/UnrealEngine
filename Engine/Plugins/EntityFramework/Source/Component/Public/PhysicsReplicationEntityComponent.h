// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Components/ComponentInterfaces.h"

#include "Engine/ReplicatedState.h"
#include "Math/Quat.h"
#include "Chaos/PhysicsObject.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Vector3.h"
#include "Templates/SharedPointer.h"
#include "Tickable.h"

#include "SceneGraph.vector_quantization.gen.h"
#include "SceneGraph.rotator_quantization.gen.h"
#include "SceneGraph.VerseRepMovement.gen.h"

#include "SceneGraph.physics_replication_component.gen.h"

// Fired by physics_replication_component for the physics object of an entity body.
// Started: the entity is simulating and its body is dynamic. The handle is valid from now on.
// Stopped: that handle is about to be freed, or the body stopped being dynamic, or the entity stopped simulating.
// Every Started gets a matching Stopped before the handle is freed.
// FortniteGame listens to tag entity physics objects with physics-thread user data.
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnEntityPhysicsSimulationEvent, UWorld* /*World*/, Chaos::FPhysicsObjectHandle /*PhysicsObject*/);
extern COMPONENT_API FOnEntityPhysicsSimulationEvent GOnEntityPhysicsSimulationStarted;
extern COMPONENT_API FOnEntityPhysicsSimulationEvent GOnEntityPhysicsSimulationStopped;

#define UE_API COMPONENT_API

enum class EVerseRigidBodyEvent : uint8;

namespace verse {

	class FVerseRigidBody;

	struct VerseRepMovement
	{
		VERSEREPMOVEMENT_BODY();
		// Verse API
		FVVector3 LinearVelocity = { 0,0,0 };
		FVVector3 AngularVelocity = { 0,0,0 };
		FVVector3 Location = { 0,0,0 };
		FVRotation Rotation = { FQuat::Identity };
		FVVector3 Acceleration = { 0,0,0 };
		bool bSimulatedPhysicSleep = false;
		bool bRepPhysics = false;
		bool bRepAcceleration = false;
		int64 ServerFrame = 0;
		int64 ServerPhysicsHandle = 0;
		::Evector_quantization LocationQuantizationLevel = Evector_quantization::RoundTwoDecimals;
		::Evector_quantization VelocityQuantizationLevel = Evector_quantization::RoundTwoDecimals;
		::Erotator_quantization RotationQuantizationLevel = Erotator_quantization::ShortComponents;
		int64 TeleportSeq = 0;
	};

	class physics_replication_component : public component, public FTickableGameObject
	{
		PHYSICS_REPLICATION_COMPONENT_DEF();
	public:
		UE_API physics_replication_component();
		// component interface
		UE_API virtual void OnUninitializingInternal() override;
		UE_API virtual void OnRemovingFromSceneInternal() override;
		UE_API virtual void OnBeginSimulationInternal() override;
		UE_API virtual void OnEndSimulationInternal() override;

		// ************************************** BEGIN NET PHYSICS IMPL **************************************
		virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(physics_replication_component, STATGROUP_Tickables); }

		void GatherCurrentMovement();

		bool GetRigidBodyState(FRigidBodyState& OutState, FName BoneName = NAME_None);

		void UpdateReplicatePhysicsCondition();

		void SyncReplicatedPhysicsSimulation();

		void PostNetReceivePhysicsState();

		void FillRepMovement(const FRigidBodyState* FoundState, int ServerFrame);

		void SetRigidBodyReplicatedTarget(FRigidBodyState& UpdatedState, const FName BoneName = NAME_None, int32 ServerFrame = 0, int32 ServerHandle = 0);

		bool IsReplicatingMovement() const
		{
			// For now, always replicate movement
			return bReplicateMovement;
		}

		UE_API virtual void Tick(float dT) override;

		UE_API void UpdateIsDynamic(bool IsDynamic);

		/** Called right before receiving a bunch */
		UE_API virtual void PreNetReceive() override;

		/** Called right after receiving a bunch */
		UE_API virtual void PostNetReceive() override;

		/** ReplicatedMovement struct replication event */
		UE_API void OnRep_VerseReplicatedMovement();

		verse::VerseRepMovement TempRepMovement;
		verse::TPtr<verse::VerseRepMovement> VerseReplicatedMovement;

		/** ReplicatedScale replication event. Applies the server's local scale to the client transform. */
		UE_API void OnRep_ReplicatedScale();

		/** Local scale of the entity, replicated while dynamic since VerseRepMovement carries no scale. */
		verse::TPtr<FVVector3> ReplicatedScale;

		/** bReplicatedScaleValid replication event. Applies ReplicatedScale when it becomes valid. */
		UE_API void OnRep_bReplicatedScaleValid();

		/** True while dynamic. When false, transform_component replication owns scale and ReplicatedScale is ignored. */
		verse::TPtr<bool> bReplicatedScaleValid;

		/** Client: applies ReplicatedScale to the local transform if it is valid and the entity is initialized. */
		void ApplyReplicatedScale();

		// TODO: We need a way of reading the quantization levels from Entities should we choose to expose them.
		struct FRepMovement ReplicatedMovement_Converted;

		const FRepMovement& GetReplicatedMovement()
		{
			ReplicatedMovement_Converted.Location = VerseSpatialMath::ToFVector(VerseReplicatedMovement.Get().Location);
			ReplicatedMovement_Converted.Rotation = VerseReplicatedMovement.Get().Rotation.Quaternion.Rotator();
			ReplicatedMovement_Converted.LinearVelocity = VerseSpatialMath::ToFVector(VerseReplicatedMovement.Get().LinearVelocity);
			ReplicatedMovement_Converted.AngularVelocity = VerseSpatialMath::ToFVector(VerseReplicatedMovement.Get().AngularVelocity);
			ReplicatedMovement_Converted.bSimulatedPhysicSleep = VerseReplicatedMovement.Get().bSimulatedPhysicSleep;
			ReplicatedMovement_Converted.bRepPhysics = VerseReplicatedMovement.Get().bRepPhysics;
			ReplicatedMovement_Converted.ServerPhysicsHandle = VerseReplicatedMovement.Get().ServerPhysicsHandle;
			ReplicatedMovement_Converted.ServerFrame = static_cast<int32>(VerseReplicatedMovement.Get().ServerFrame);
			ReplicatedMovement_Converted.TeleportSeq = static_cast<uint8>(VerseReplicatedMovement.Get().TeleportSeq);

			Erotator_quantization RotationQuant = VerseReplicatedMovement.Get().RotationQuantizationLevel;
			Evector_quantization LocationQuant = VerseReplicatedMovement.Get().LocationQuantizationLevel;
			Evector_quantization VelocityQuant = VerseReplicatedMovement.Get().VelocityQuantizationLevel;

			// Map Verse Enum to UE Enum
			ReplicatedMovement_Converted.RotationQuantizationLevel = RotationQuant == Erotator_quantization::ByteComponents ? ERotatorQuantization::ByteComponents : ERotatorQuantization::ShortComponents;

			ReplicatedMovement_Converted.LocationQuantizationLevel = LocationQuant == Evector_quantization::RoundWholeNumber ? EVectorQuantization::RoundWholeNumber :
				LocationQuant == Evector_quantization::RoundOneDecimal ? EVectorQuantization::RoundOneDecimal : EVectorQuantization::RoundTwoDecimals;

			ReplicatedMovement_Converted.VelocityQuantizationLevel = VelocityQuant == Evector_quantization::RoundWholeNumber ? EVectorQuantization::RoundWholeNumber :
				VelocityQuant == Evector_quantization::RoundOneDecimal ? EVectorQuantization::RoundOneDecimal : EVectorQuantization::RoundTwoDecimals;

			return ReplicatedMovement_Converted;
		}

		/** Flag indicating we have checked initial simulating physics state to sync networked proxies to the server. */
		uint8 bNetCheckedInitialPhysicsState : 1 = 0;

		/** If true, replicate movement / location related properties. */
		uint8 bReplicateMovement : 1 = 1;

		/** If true, replicates physics. Else, replicate via transform component*/
		uint8 bSavedDynamic : 1 = 0;

	private:
		bool bSavedbRepPhysics = true;

		/** Defers DisableTransformReplication to the next Tick so that the current
		*  transform state can be flushed via ForceNetUpdate first. */
		bool bPendingDisableTransformReplication = false;

		FVerseRigidBody* FindVerseRigidBody() const;

		/** Subscribes to the mesh component's rigid body events from BeginSimulation to EndSimulation. */
		void BindRigidBodyCallbacks();
		void UnbindRigidBodyCallbacks();
		void OnRigidBodyEvent(FVerseRigidBody& RigidBody, EVerseRigidBodyEvent Event, Chaos::FPhysicsObjectHandle PhysicsObject);

		/** Publishes the body's physics object through GOnEntityPhysicsSimulationStarted while the entity simulates
		  * and the body is dynamic, and retracts it through GOnEntityPhysicsSimulationStopped when either stops.
		  * Safe to call repeatedly.
		  */
		void UpdatePublishedPhysicsObject();
		void BroadcastPhysicsSimulationStarted(Chaos::FPhysicsObjectHandle PhysicsObject);
		void BroadcastPhysicsSimulationStopped();

		TWeakPtr<FVerseRigidBody> BoundRigidBody;
		FDelegateHandle RigidBodyEventHandle;

		/** Handle published through GOnEntityPhysicsSimulationStarted. Valid only while the body instance that
		  * created it is alive; the body's BodyInstanceDestroying event retracts it before the instance is freed.
		  */
		Chaos::FPhysicsObjectHandle CachedPhysicsObject = nullptr;

		/** Gathers the replicated movement right before the net send, so it goes out in the same frame, and from the
		  * same physics results, as actors' PreReplication gathers. This component's Tick is world-less and runs
		  * after the send, so a gather there went out one server frame late.
		  */
		void OnPreTickFlush(float DeltaSeconds);
		void UpdatePreTickFlushRegistration(const bool bShouldBeRegistered);

		FDelegateHandle PreTickFlushHandle;
		TWeakObjectPtr<UWorld> PreTickFlushWorld;

		// ************************************** END NET PHYSICS IMPL **************************************

	};
}

#undef UE_API