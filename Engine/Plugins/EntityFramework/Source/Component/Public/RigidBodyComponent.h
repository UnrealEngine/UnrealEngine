// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Component.h"
#include "Engine/EngineTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Collision/CollisionQuery.h"
#include "Physics/VerseRigidBody.h"
#include "RigidPhysicsCoreFwd.h"
#include "Physics/EntityComponentChaosData.h"
#include "UpdateConnector.h"
#include "PhysicsEngine/PhysicsBodyInstanceOwnerInterface.h"

#include "SceneGraph.rigid_body_component.gen.h"
#include "SceneGraph.rigid_body.gen.h"

#define UE_API COMPONENT_API


namespace Chaos
{
	struct FCollisionEventData;
}

namespace verse
{
	// A wrapper around VerseRigidBody and mesh_component.
	// This may not be required when mesh_component exposes mesh_collision.
	class rigid_body : public UObject, public IPhysicsBodyInstanceOwner
	{
		RIGID_BODY_DEF()

	public:
		UE_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		UE_API rigid_body();

		//~ Begin IPhysicsBodyInstanceOwner interface
		virtual bool IsStaticPhysics() const override;
		virtual bool IsMultiBodyOverlap() const override;
		virtual UObject* GetSourceObject() const override;
		virtual FTransform GetPhysicsOwnerTransform() const override;
		virtual ECollisionChannel GetCollisionObjectType() const override;
		virtual ECollisionEnabled::Type GetCollisionEnabled() const override;
		virtual ECollisionResponse GetCollisionResponseToChannel(ECollisionChannel Channel) const override;
		virtual Chaos::FPhysicsObject* GetPhysicsObjectById(Chaos::FPhysicsObjectId Id) const override;
		virtual TArray<Chaos::FPhysicsObject*> GetAllPhysicsObjects() const override;
		virtual FBodyInstance* GetBodyInstance(FName BoneName = NAME_None, bool bGetWelded = true, int32 Index = INDEX_NONE) const override;
		virtual UPhysicalMaterial* GetPhysicsMaterialOverride() const override;
		virtual UMaterialInterface* GetPhysicsMaterialBase() const override;
		virtual int32 GetNumMaterials() const override;
		virtual UMaterialInterface* GetMaterial(int32 Index) const override;
		virtual UObject* GetSourceObjectOwner() const override;
		virtual FTransform GetPhysicsOwnerSocketTransform(FName InSocketName) const override;
		virtual bool IsPhysicsOwnerMovable() const override;
		virtual bool IsPhysicsOwnerSimulatingPhysics() const override;
		virtual FVector GetPhysicsOwnerVelocity() const override;
		virtual UObject* GetPhysicsOwnerAttachmentRoot() const override;
		virtual bool IsPhysicsObjectWorldGeometry() const override;
		virtual bool DoesSocketExistOnPhysicsOwner(FName InSocketName) const override;
		virtual UBodySetup* GetPhysicsBodySetup() const override;
		virtual const FWalkableSlopeOverride& GetWalkableSlopeOverride() const override;
		//~ End IPhysicsBodyInstanceOwner interface

		//
		// rigid_body API
		//

		UE_API virtual void AddToPhysicsScene(const FTransform& Transform);
		UE_API virtual void RemoveFromPhysicsScene();

		//
		// Physics API
		//

		verse::FVerseRigidBody* GetVerseRigidBody()
		{
			return RigidBody.Get();
		}

		verse::FVersePhysicsScene* GetPhysicsScene()
		{
			return PhysicsScene;
		}

		UE_API void InitPhysics(verse::component* InComponent);
		UE_API bool GetIsDynamic() const;
		UE_API void SetIsDynamic(bool bInEnabled);
		UE_API void SetIsCollidable(bool bInEnabled);
		UE_API void SetIsQueryable(bool bInEnabled);
		UE_API void SetCanAffectNavigation(bool bInCanAffectNavigation);
		UE_API void SetIsStrictlyStatic(bool bInEnabled);
		UE_API ECollisionChannel GetCollisionChannel() const;
		UE_API FCollisionResponseContainer GetCollisionResponseToChannels() const;
		UE_API void SetGravityGroupIndex(const int64 NewValue);
		UE_API void SetMaxAngularVelocityInRadians(const double NewValue);

		//
		// Verse API
		//

		UE_API double GetMassInKg(Eaccessor) const;
		UE_API void SetMassInKg(Eaccessor, const double NewValue);

		UE_API void GetInertia(Eaccessor, FVVector3& Value) const;
		UE_API void SetInertia(Eaccessor, const FVVector3& Value);

		UE_API void GetLocalMassTranslation(Eaccessor, FVVector3& Value) const;
		UE_API void SetLocalMassTranslation(Eaccessor, const FVVector3& NewValue);

		UE_API void GetLocalMassRotation(Eaccessor, FVRotation& Value) const;
		UE_API void SetLocalMassRotation(Eaccessor, const FVRotation& Value);

		UE_API void GetGlobalMassTranslation(Eaccessor, FVVector3& Value) const;
		UE_API void SetGlobalMassTranslation(Eaccessor, const FVVector3& NewValue);

		UE_API void GetGlobalRotation(Eaccessor, FVRotation& Value) const;
		UE_API void SetGlobalRotation(Eaccessor, const FVRotation& Value);

		UE_API void GetGlobalTranslation(Eaccessor, FVVector3& Value) const;
		UE_API void SetGlobalTranslation(Eaccessor, const FVVector3& NewValue);

		UE_API void GetLinearVelocity(Eaccessor, FVVector3& Value) const;
		UE_API void SetLinearVelocity(Eaccessor, const FVVector3& NewValue);

		UE_API void GetAngularVelocity(Eaccessor, FVVector3& Value) const;
		UE_API void SetAngularVelocity(Eaccessor, const FVVector3& NewValue);

		UE_API bool GetIsDynamic(Eaccessor) const;
		UE_API void SetIsDynamic(Eaccessor, bool bIsDynamic);

		UE_API void AddLinearImpulse(const FVVector3& LinearImpulseVector);
		UE_API void AddAngularImpulse(const FVVector3& AngularImpulseVector);

		// Whether the body is currently active in the simulation
		UE_API bool IsInScene() const;

		// Move the body and reset physics at the new location
		UE_API void SetTransform(const FTransform& InTransform);

		// Move the body without changing any non-transform related state (e.g., velocity is unchanged)
		UE_API void UpdateTransform(const FTransform& InTransform);

		// Find all overlaps and pass them to the visitor
		UE_API void VisitOverlaps(const FTransform& InTransform, const verse::FOverlapHitFunctorRef& OverlapVisitor);

		UE_API void GenerateOverlapEvents(
			const FTransform& InTransform,
			const verse::FEntityHitFunctor& EntityEnterFunc,
			const verse::FEntityHitFunctor& EntityExitFunc,
			const verse::FOverlapHitFunctor& BeginOverlapFunc,
			const verse::FOverlapHitFunctor& EndOverlapFunc);

		UE_API void SetOnCollisionCallback(const TFunction<void(verse::FVerseRigidBody* RigidBody, const Chaos::FCollisionEventData&)>& InOnCollisionCallback);

		UE_API virtual void BeginDestroy() override;
		UE_API virtual void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) override;

	protected:
		UE_API virtual void CreatePhysics();
		UE_API virtual void DestroyPhysics();
		
		TObjectPtr<verse::entity> Entity;
		TObjectPtr<verse::component> OwnerComponent;
		TObjectPtr<verse::physics_scene_component> PhysicsSceneComponent;
		TObjectPtr<verse::mesh_component> MeshComponent;

		verse::FVersePhysicsScene* PhysicsScene;
		verse::FVerseRigidBodySharedPtr RigidBody;

		TSet<TWeakObjectPtr<verse::entity>> OldEntityOverlaps;
		TSet<verse::overlap_hit> OldOverlaps;
	};

	class rigid_body_component : public component
	{
		RIGID_BODY_COMPONENT_DEF();

	public:
		COMPONENT_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		COMPONENT_API rigid_body_component();

		//
		// Verse API
		//

		COMPONENT_API void SetDynamic(Eaccessor, bool bInDynamic);
		COMPONENT_API void SetMassInKg(Eaccessor Accessor, const double NewValue);
		COMPONENT_API void SetGravityGroupIndex(Eaccessor Accessor, const int64 NewValue);
		COMPONENT_API void SetMaxAngularVelocityInRadians(Eaccessor Accessor, const double NewValue);

		// component interface
		COMPONENT_API virtual void OnInitializedInternal() override final;
		COMPONENT_API virtual void OnUninitializingInternal() override final;
		COMPONENT_API virtual void OnAddedToSceneInternal() override final;
		COMPONENT_API virtual void OnRemovingFromSceneInternal() override final;
		COMPONENT_API virtual void OnBeginSimulationInternal() override final;
		COMPONENT_API virtual void OnEndSimulationInternal() override final;

		//
		// Native API
		//
		COMPONENT_API bool IsDynamic() const;
		COMPONENT_API FVerseRigidBody* GetVerseRigidBody();
		COMPONENT_API int64 GetGravityGroupIndex() const;

	private:
		FTransform GetTransform() const;
		
		UE_API void OnRep_DynamicInternal();
		UE_API void OnRep_MassInKgInternal();
		UE_API void OnRep_GravityGroupIndexInternal();
		UE_API void OnRep_MaxAngularVelocityInRadiansInternal();

		verse::TPtr<bool> DynamicInternal;
		verse::TPtr<double> MassInKgInternal;
		verse::TPtr<int64> GravityGroupIndexInternal;
		verse::TPtr<double> MaxAngularVelocityInRadiansInternal;


		TObjectPtr<transform_component> TransformComponent;
		TObjectPtr<mesh_component> MeshComponent;
		verse::FVerseRigidBodySharedPtr RigidBody;
	};
}


#undef UE_API
