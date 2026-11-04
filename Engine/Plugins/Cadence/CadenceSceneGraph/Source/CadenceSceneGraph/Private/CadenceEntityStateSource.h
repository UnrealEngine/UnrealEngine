// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Containers/Set.h"
#include "Entity.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "MeshEntityComponent.h"
#include "Misc/NotNull.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PossessableComponent.h"
#include "RigidBodyComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/WeakObjectPtr.h"

class APlayerState;

namespace UE::CadenceSceneGraph
{
	/** The APlayerState of the player possessing Possessable's entity on this machine, or null when no player possesses it (or its player state has not replicated yet). */
	const APlayerState* ResolvePossessingPlayer(const verse::possessable_component* Possessable);

	/** The players driving Entity, appended to OutPlayers each once: those whose input_events its <predicts> handlers subscribe to (clients, as of the last gather) and the one possessing it through Possessable. */
	void ResolveDrivingPlayers(const verse::entity* Entity, const verse::possessable_component* Possessable, TArray<const APlayerState*>& OutPlayers);

	/**
	 * Offers the state cache the predicted state Owner stands for:
	 * for an entity, or any object outered to one, the entity's transform.
	 * The transform component is the correlation object, and one transform is offered once per gather (Offered).
	 * A body Chaos simulates is left to the physics resim.
	 * An object of neither kind yields nothing.
	 */
	void AddPredictedStateCandidate(UWorld& World, UObject* Owner, TSet<verse::transform_component*>& Offered, TArray<FCadenceTrackedCandidate>& OutCandidates);

	/**
	 * The object the state cache tracks Object by:
	 * the entity's transform component for an entity or any object outered to one, Object itself otherwise.
	 */
	UObject* ResolvePredictedStateOwner(UObject* Object);

	/** The body of Entity's own mesh_component, with OutMesh set to that component; null when the entity has no mesh, or its body is not in the scene. */
	inline FBodyInstance* FindEntityBodyInScene(const verse::entity* Entity, verse::mesh_component*& OutMesh)
	{
		OutMesh = Entity ? Entity->GetComponentByType<verse::mesh_component>() : nullptr;
		/** In scene before GetRigidBody, which ensures when the mesh has no body yet. */
		verse::rigid_body* RigidBody = (OutMesh != nullptr && OutMesh->IsInScene().IsSet()) ? OutMesh->GetRigidBody().Get() : nullptr;
		if (RigidBody == nullptr || !RigidBody->IsInScene())
		{
			return nullptr;
		}

		FBodyInstance* Body = static_cast<const IPhysicsBodyInstanceOwner*>(RigidBody)->GetBodyInstance();
		return (Body != nullptr && Body->IsValidBodyInstance()) ? Body : nullptr;
	}

	/** The first body below Entity, depth first (Entity's own is not considered); null when no descendant has one. */
	inline const FBodyInstance* FindDescendantBody(const verse::entity* Entity)
	{
		if (Entity == nullptr)
		{
			return nullptr;
		}

		const FBodyInstance* Found = nullptr;
		FForEachEntityHelper::ForEachEntityAndDescendants(TNotNull<const verse::entity*>(Entity), [&Found](TNotNull<const verse::entity*> Descendant)
		{
			verse::mesh_component* Mesh = nullptr;
			Found = FindEntityBodyInScene(Descendant, Mesh);
			return Found == nullptr;
		}, /*bIncludeStartingEntity*/ false);
		return Found;
	}

	/** Entity's own body, else the first below it: where the visual debugger files the records of an entity and of what belongs to it. */
	inline const FBodyInstance* FindEntityOrDescendantBody(const verse::entity* Entity)
	{
		verse::mesh_component* Mesh = nullptr;
		if (const FBodyInstance* Own = FindEntityBodyInScene(Entity, Mesh))
		{
			return Own;
		}
		return FindDescendantBody(Entity);
	}

	/** The mesh_component of Entity or of an entity below it whose body in the scene is Body; null when none is. */
	inline const verse::mesh_component* FindBodyOwnerMesh(const verse::entity* Entity, const FBodyInstance& Body)
	{
		if (Entity == nullptr)
		{
			return nullptr;
		}

		const verse::mesh_component* Found = nullptr;
		FForEachEntityHelper::ForEachEntityAndDescendants(TNotNull<const verse::entity*>(Entity), [&Found, &Body](TNotNull<const verse::entity*> Candidate)
		{
			verse::mesh_component* Mesh = nullptr;
			if (FindEntityBodyInScene(Candidate, Mesh) == &Body)
			{
				Found = Mesh;
			}
			return Found == nullptr;
		}, /*bIncludeStartingEntity*/ true);
		return Found;
	}
}

/** ICadenceStateSource over a SceneGraph entity's transform_component. Caches the LOCAL transform, the space transform_component replicates in, so neither the compare nor a restore needs parent maths; transform only, velocity is not part of an entity's state. */
class FCadenceEntityTransformStateSource : public ICadenceStateSource
{
public:
	FCadenceEntityTransformStateSource(verse::transform_component* InTransform, verse::possessable_component* InPossessable)
		: Transform(InTransform)
		, Possessable(InPossessable)
	{
	}

	virtual bool ReadState_GameThread(FCadenceBodyState& OutState) const override
	{
		const verse::transform_component* TransformComponent = Transform.Get();
		if (TransformComponent == nullptr)
		{
			return false;
		}
		const FTransform Local = TransformComponent->GetLocalFTransform();
		OutState.X = Local.GetLocation();
		OutState.R = Local.GetRotation();
		OutState.V = FVector::ZeroVector;
		OutState.W = FVector::ZeroVector;
		OutState.bSleeping = false;
		return true;
	}

	/** Keeps the current scale: only translation and rotation are cached and compared. */
	virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override
	{
		verse::transform_component* TransformComponent = Transform.Get();
		if (TransformComponent == nullptr)
		{
			return false;
		}
		FTransform Local = TransformComponent->GetLocalFTransform();
		Local.SetLocation(State.X);
		Local.SetRotation(State.R);
		TransformComponent->SetLocalFTransform(Local);
		return true;
	}

	virtual bool IsValid_GameThread() const override
	{
		return Transform.IsValid();
	}

	virtual ECadenceStateFields GetComparedFields() const override
	{
		return ECadenceStateFields::TransformOnly;
	}

	/**
	 * Predicted Verse code wrote this transform during Frame, through the <predicts> entity setter:
	 * while such a write lies within the ring the transform is the replay's to recompute, idle frames included.
	 * A transform with no such write within the ring is played back.
	 * A replayed write names an older frame and does not move the mark back.
	 */
	virtual void MarkWrittenByPrediction_GameThread(uint64 Frame) override
	{
		LastPredictedWriteFrame = (LastPredictedWriteFrame == TNumericLimits<uint64>::Max()) ? Frame : FMath::Max(LastPredictedWriteFrame, Frame);
	}

	virtual bool HasPredictedWriteSince_GameThread(uint64 Frame) const override
	{
		return LastPredictedWriteFrame != TNumericLimits<uint64>::Max() && LastPredictedWriteFrame >= Frame;
	}

	virtual int32 GetAttachmentDepth_GameThread() const override
	{
		int32 Depth = 0;
		const verse::transform_component* TransformComponent = Transform.Get();
		const verse::entity* Current = TransformComponent ? TransformComponent->GetEntity() : nullptr;
		/**
		 * Parent or origin, whichever the global follows: that is what a rewind must restore first.
		 * A corrupt hierarchy must not hang the rewind.
		 */
		while (Current != nullptr && Depth <= 64)
		{
			Current = verse::transform_component::GetOriginParentEntity(Current);
			if (Current != nullptr)
			{
				++Depth;
			}
		}
		return Depth;
	}

	/** Resolved on each call: a pawn that adds its possessable after its first predicted tick was tracked without one, and tracking is never re-offered. */
	virtual const APlayerState* GetDrivingPlayer_GameThread() const override
	{
		return UE::CadenceSceneGraph::ResolvePossessingPlayer(FindPossessable());
	}

	virtual void GetDrivingPlayers_GameThread(TArray<const APlayerState*>& OutPlayers) const override
	{
		const verse::transform_component* TransformComponent = Transform.Get();
		UE::CadenceSceneGraph::ResolveDrivingPlayers(TransformComponent ? TransformComponent->GetEntity() : nullptr, FindPossessable(), OutPlayers);
	}

	const verse::possessable_component* FindPossessable() const
	{
		if (const verse::possessable_component* Captured = Possessable.Get())
		{
			return Captured;
		}
		const verse::transform_component* TransformComponent = Transform.Get();
		const verse::entity* Entity = TransformComponent ? TransformComponent->GetEntity() : nullptr;
		return Entity ? Entity->GetComponentByType<verse::possessable_component>() : nullptr;
	}

	virtual bool GetVisualTransform_GameThread(FTransform& OutWorld) const override
	{
		const verse::transform_component* TransformComponent = Transform.Get();
		if (TransformComponent == nullptr)
		{
			return false;
		}
		OutWorld = TransformComponent->GetGlobalFTransform();
		return true;
	}

	/** The entity's own mesh only: child entities draw from their own transforms and are not offset. */
	virtual void SetVisualOffset_GameThread(const FVector* Translation, const FQuat* Rotation) override
	{
		const verse::transform_component* TransformComponent = Transform.Get();
		const verse::entity* Entity = TransformComponent ? TransformComponent->GetEntity() : nullptr;
		verse::mesh_component* Mesh = Entity ? Entity->GetComponentByType<verse::mesh_component>() : nullptr;
		if (Mesh == nullptr)
		{
			return;
		}
		if (Translation != nullptr && Rotation != nullptr)
		{
			Mesh->SetRenderOffset(*Translation, *Rotation);
		}
		else
		{
			Mesh->ClearRenderOffset();
		}
	}

	virtual void GetPhysicsBodies_GameThread(TArray<FBodyInstance*>& OutBodies) const override
	{
		verse::mesh_component* Mesh = nullptr;
		if (FBodyInstance* Body = FindBodyInScene(Mesh))
		{
			OutBodies.AddUnique(Body);
		}
	}

	/** A possessed entity often has no mesh of its own and draws through its children's. */
	virtual const FBodyInstance* FindRecordsPhysicsBodyForVD() const override
	{
		const verse::transform_component* TransformComponent = Transform.Get();
		return UE::CadenceSceneGraph::FindDescendantBody(TransformComponent ? TransformComponent->GetEntity() : nullptr);
	}

	/** The pose PushPhysicsBodies_GameThread writes to a mesh's body, read from the mesh: a replayed frame may not have pushed it yet. */
	virtual bool GetBodyOwnerTransformForVD(const FBodyInstance& Body, FTransform& OutWorld) const override
	{
		const verse::transform_component* TransformComponent = Transform.Get();
		const verse::mesh_component* Mesh = UE::CadenceSceneGraph::FindBodyOwnerMesh(TransformComponent ? TransformComponent->GetEntity() : nullptr, Body);
		if (Mesh == nullptr)
		{
			return false;
		}
		OutWorld = Mesh->GetTransform();
		return true;
	}

	/** The entity and its components, the objects that may hold <predicts> vars; the transform component this source is keyed on is visited by the caller. */
	virtual void ForEachRelatedObjectForVD(TFunctionRef<void(const UObject&)> Visit) const override
	{
		const verse::transform_component* TransformComponent = Transform.Get();
		const verse::entity* Entity = TransformComponent ? TransformComponent->GetEntity() : nullptr;
		if (Entity == nullptr)
		{
			return;
		}

		Visit(*Entity);
		FForEachEntityComponentHelper::ForEachComponent(TNotNull<const verse::entity*>(Entity), [&Visit](TNotNull<const verse::component*> Component)
		{
			Visit(*Component);
			return true;
		});
	}

	/** The entity's own push runs in the PhysicsTransformUpdate graph, which a replayed frame never runs. */
	virtual int32 PushPhysicsBodies_GameThread() override
	{
		verse::mesh_component* Mesh = nullptr;
		FBodyInstance* Body = FindBodyInScene(Mesh);
		if (Body == nullptr)
		{
			return 0;
		}

		/** SetTransform first so the rigid body's pose cache matches the body; it skips an unchanged pose, which the direct push then forces. */
		const FTransform Pose = Mesh->GetTransform();
		Mesh->GetRigidBody()->SetTransform(Pose);
		Body->SetBodyTransform(Pose, Body->IsInstanceSimulatingPhysics() ? ETeleportType::ResetPhysics : ETeleportType::None);
		return 1;
	}

	virtual FString GetDebugName() const override
	{
		const verse::transform_component* TransformComponent = Transform.Get();
		return GetNameSafe(TransformComponent ? TransformComponent->GetEntity() : nullptr);
	}

private:
	/** The entity's own mesh body only: child entities with bodies are not tracked through this source. */
	FBodyInstance* FindBodyInScene(verse::mesh_component*& OutMesh) const
	{
		const verse::transform_component* TransformComponent = Transform.Get();
		const verse::entity* Entity = TransformComponent ? TransformComponent->GetEntity() : nullptr;
		OutMesh = Entity ? Entity->GetComponentByType<verse::mesh_component>() : nullptr;
		/** In scene before GetRigidBody, which ensures when the mesh has no body yet. */
		verse::rigid_body* RigidBody = (OutMesh != nullptr && OutMesh->IsInScene().IsSet()) ? OutMesh->GetRigidBody().Get() : nullptr;
		if (RigidBody == nullptr || !RigidBody->IsInScene())
		{
			return nullptr;
		}

		FBodyInstance* Body = static_cast<const IPhysicsBodyInstanceOwner*>(RigidBody)->GetBodyInstance();
		return (Body != nullptr && Body->IsValidBodyInstance()) ? Body : nullptr;
	}

	TWeakObjectPtr<verse::transform_component> Transform;
	TWeakObjectPtr<verse::possessable_component> Possessable;
	uint64 LastPredictedWriteFrame = TNumericLimits<uint64>::Max();
};
