// Copyright Epic Games, Inc. All Rights Reserved.

#include "HasCollisionInterface.h"

#include "Component.gen.h"
#include "SceneGraph.has_collision.gen.ipp"
#include "SceneGraph.has_collision_impl.gen.ipp"

#include "AutoRTFM.h"
#include "Chaos/ChaosEngineInterface.h"
#include "Chaos/PhysicalMaterials.h"
#include "Engine/EngineTypes.h"
#include "Engine/OverlapResult.h"
#include "EventsData.h"
#include "ExecutionManager.h"
#include "Listenable.h"
#include "MeshEntityComponent.h"
#include "MeshPart.h"
#include "MeshPartPhysicsAssociation.h"
#include "Physics/Experimental/PhysInterface_Chaos.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "SceneGraphNetAPI.h"
#include "RigidPhysicsCore/Collision/CollisionMaterial.h"
#include "RigidPhysicsCore/Collision/CollisionChannel.h"
#include "RigidPhysicsCore/Collision/CollisionVolume.h"
#include "RigidPhysicsCore/RigidBody/VerseRigidBody.h"
#include "RigidPhysicsCore/Scene/VersePhysicsScene.h"
#include "VerseEvent.h"

namespace verse
{
	HAS_COLLISION_IMPL_IMPL();

	namespace
	{
		uint32 HashCollisionElementIdentity(const TNonNullPtr<verse::collision_volume>& Volume)
		{
			if (!Volume.IsInitialized())
			{
				return 0;
			}
			if (const verse::mesh_part_collision_element* MeshPartElement = Cast<verse::mesh_part_collision_element>(Volume.Get()))
			{
				uint32 Hash = 0;
				for (const TNonNullPtr<verse::mesh_part>& Part : MeshPartElement->MeshParts.Get())
				{
					// XOR so order of TSet::Array() iteration doesn't change the hash.
					Hash ^= PointerHash(Part.Get());
				}
				return Hash;
			}
			return PointerHash(Volume.Get());
		}

		bool CollisionElementsMatchByIdentity(const TNonNullPtr<verse::collision_volume>& A, const TNonNullPtr<verse::collision_volume>& B)
		{
			if (A == B)
			{
				return true;
			}
			if (!A.IsInitialized() || !B.IsInitialized())
			{
				return false;
			}
			const verse::mesh_part_collision_element* AMesh = Cast<verse::mesh_part_collision_element>(A.Get());
			const verse::mesh_part_collision_element* BMesh = Cast<verse::mesh_part_collision_element>(B.Get());
			if (!AMesh || !BMesh)
			{
				return false;
			}
			const TArray<TNonNullPtr<verse::mesh_part>>& AParts = AMesh->MeshParts.Get();
			const TArray<TNonNullPtr<verse::mesh_part>>& BParts = BMesh->MeshParts.Get();
			if (AParts.Num() != BParts.Num())
			{
				return false;
			}
			for (const TNonNullPtr<verse::mesh_part>& Part : AParts)
			{
				if (!BParts.Contains(Part))
				{
					return false;
				}
			}
			return true;
		}
	}

	uint32 has_collision_impl::FOverlapHitIdentityKeyFuncs::GetKeyHash(const verse::overlap_hit& Hit)
	{
		uint32 Hash = 0;
		if (Hit.SourceComponent.IsSet())
		{
			Hash = HashCombine(Hash, PointerHash(Hit.SourceComponent.GetValue().Get()));
		}
		if (Hit.TargetComponent.IsInitialized())
		{
			Hash = HashCombine(Hash, PointerHash(Hit.TargetComponent.Get()));
		}
		Hash = HashCombine(Hash, HashCollisionElementIdentity(Hit.SourceVolume));
		Hash = HashCombine(Hash, HashCollisionElementIdentity(Hit.TargetVolume));
		return Hash;
	}

	bool has_collision_impl::FOverlapHitIdentityKeyFuncs::Matches(const verse::overlap_hit& L, const verse::overlap_hit& R)
	{
		return L.SourceComponent == R.SourceComponent
			&& L.TargetComponent == R.TargetComponent
			&& CollisionElementsMatchByIdentity(L.SourceVolume, R.SourceVolume)
			&& CollisionElementsMatchByIdentity(L.TargetVolume, R.TargetVolume);
	}

	void has_collision_impl::OnInitializedInternal(TNonNullPtr<mesh_part> InOwner)
	{
		// Store the owning mesh part
		Owner = InOwner;

		// Mark ourself as a replicated object
		if (TObjectPtr<mesh_component> MeshComponent = Owner->GetOwner())
		{
			if (TVal<TNonNullPtr<entity>> Entity = MeshComponent->Entity)
			{
				UE::Net::FSceneGraphNetAPI::AddReplicatedSubObject(MeshComponent, this);
			}
		}

		// Create physics callbacks with underlying bodies
		// NOTE: Actually just one callback with one underlying body... more detail on why below...
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				TWeakObjectPtr ThisWeak = MakeWeakObjectPtr(this);
				Body->AddOnCollisionCallback([ThisWeak](FVerseRigidBody* RigidBody, const Chaos::FCollisionEventData& CollisionEventData)
					{
						if (TStrongObjectPtr<has_collision_impl> ThisStrong = ThisWeak.Pin())
						{
							ThisStrong->OnCollisionCallback(RigidBody, CollisionEventData);
						}
					});

				// NOTE: Every object callback gets called every frame - we only need one per part, so
				// we hook into the first body callback that we have.
				//
				// TODO: Once we have proper "exit" callbacks from Chaos, we can fix this. The changes
				// we'll need to make are to have a callback per-body, and we'll be able to stop tracking
				// the list of parts and components we're touching.
				break;
			}
		}
	
		if (bPendingIsCollidableRep)
		{
			bPendingIsCollidableRep = false;
			OnRep_IsCollidableInternal();
		}

		if (bPendingCollisionMaterialRep)
		{
			bPendingCollisionMaterialRep = false;
			OnRep_CollisionMaterialInternal();
		}
	}

	void has_collision_impl::OnBeginSimulationInternal()
	{
		// The physics actor should be valid by now, so we need to set some values before the gets.
		// Safe in closed: physics scene lock is FPhysSceneLockTransactionallySafe (Engine/Source/Runtime/Experimental/Chaos/Public/Framework/Threading.h)
		if (bPendingCollisionMaterialPhysicsActor)
		{
			bPendingCollisionMaterialPhysicsActor = false;
			OnRep_CollisionMaterialInternal();
		}

		IsCollidableInternal.Set(GetCollidableImpl(), this);

		collision_material CollisionMaterial;
		GetCollisionMaterialImpl(CollisionMaterial);
		CollisionMaterialInternal.Set(CollisionMaterial, this);

		// TODO: Only do this if overlaps enabled. To make that change, we'll need callbacks to know when
		// the overlap setting has changed so we can unregister or re-register.
		OverlapUpdateConnector = FExecutionManager::Get().RegisterObject(this, &has_collision_impl::FindOverlaps, FUpdateDependencies());
	}

	void has_collision_impl::OnEndSimulationInternal()
	{
		FExecutionManager::Get().Unregister(OverlapUpdateConnector);
	}

	bool has_collision_impl::IsSupportedForNetworking() const
	{
		return true;
	}


	void has_collision_impl::FindOverlaps(float)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(has_collision_impl::FindOverlaps);

		using namespace Chaos;

		TNotNull<subscribable_event_intrnl*> OverlapEnteredEvent = CastChecked<subscribable_event_intrnl>(OverlapEnteredEventImpl.Get().GetObject().Get());
		TNotNull<subscribable_event_intrnl*> OverlapExitedEvent = CastChecked<subscribable_event_intrnl>(OverlapExitedEventImpl.Get().GetObject().Get());

		// Avoid doing any scene queries if there are no listeners
		if (!OverlapEnteredEvent->HasListeners() && !OverlapExitedEvent->HasListeners())
		{
			OldOverlaps.Empty();
			return;
		}

		// Collect new overlaps since the last call to this function.
		//
		// NOTE: This section is just inside a lambda rather than a scope so that we can "early exit"
		// with "return", without creating too many embedded scopes.
		TSet<overlap_hit, FOverlapHitIdentityKeyFuncs> NewOverlaps;
		NewOverlaps.Reserve(OldOverlaps.Num());
		[&]()
		{
			if (!Owner)
			{
				return;
			}

			mesh_component* MeshComponent = Owner->GetOwner();
			if (!MeshComponent)
			{
				return;
			}

			// TODO: Note this won't make sense anymore with multi-body
			// We're going to use this rigid body to get the scene and extract the trace channel
			FVerseRigidBody* BaseRigidBody = MeshComponent->GetVerseRigidBody();
			if (!BaseRigidBody)
			{
				return;
			}

			FVersePhysicsScene* Scene = BaseRigidBody->GetPhysicsScene();
			if (!Scene)
			{
				return;
			}

			// I'm not sure if this HAS to be non-null
			ICollisionQueryActorConvertor* QueryConverter = Scene->GetQueryConvertor();
			ICollisionElementBuilder* CollisionElementBuilder = Scene->GetCollisionElementBuilder();

			UWorld* World = MeshComponent->GetWorld();
			if (!World)
			{
				return;
			}

			FOverlapHitFunctor HitCollector = [&](const overlap_hit& Hit)
			{
				NewOverlaps.Add(Hit);
			};

			//
			// NOTE: The following is adapted from FVersePhysicsScene::OverlapRigidBody,
			// with changes which allow it to use specific shapes from various bodies
			//
			// It should probably be a function in that class, but I didn't want to directly
			// expose chaos shape proxies to that public api just yet.
			//

			// TODO: Use ImplicitObject and go straight to Chaos query API

			// For each body in the mesh part...
			for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
			{
				FVerseRigidBody* Body = PerRigidBody.RigidBody;
				if (!Body)
				{
					continue;
				}

				// Get the physics object(s) for this body... really there's just one. the api limits you to plural.
				TArray<Chaos::FPhysicsObject*> PhysicsObjects = Body->GetAllPhysicsObjects();

				// There should exactly one physics object
				if (PhysicsObjects.Num() == 0)
				{
					continue;
				}

				FLockedReadPhysicsObjectExternalInterface Interface = FPhysicsObjectExternalInterface::LockRead(PhysicsObjects);
				Chaos::FPhysicsObject* PhysicsObject = PhysicsObjects[0];

				// TODO: we need to get the trace channel and responses per shape when supported
				const ECollisionChannel TraceChannel = Body->GetCollisionChannel();
				FCollisionQueryParams QueryParams;
				QueryParams.bFindInitialOverlaps = true;
				QueryParams.bIgnoreBlocks = false;
				QueryParams.bIgnoreTouches = false;
				QueryParams.bTraceComplex = false;
				QueryParams.bReturnPhysicalMaterial = true;
				QueryParams.IgnoreMask = 0;
				QueryParams.TraceTag = NAME_None;

				FCollisionResponseParams ResponseParams = Body->GetCollisionResponseToChannels();

				FCollisionObjectQueryParams ObjectParams = FCollisionObjectQueryParams::DefaultObjectQueryParam;
				AddIgnoreActorsToQueryParamsFromShapes(Interface->GetAllThreadShapes(PhysicsObjects), QueryParams);

				// Build list of relevant shapes for this body
				TArray<Chaos::FShapeInstanceProxy*> Shapes = Interface->GetAllThreadShapes({ &PhysicsObject, 1 });
				if (!PerRigidBody.ShapeIndices)
				{
					continue;
				}
				for (int32 ShapeIndex : *PerRigidBody.ShapeIndices)
				{
					if (!Shapes.IsValidIndex(ShapeIndex))
					{
						continue;
					}

					Chaos::FShapeInstanceProxy* Shape = Shapes[ShapeIndex];
					if (!Shape)
					{
						continue;
					}

					// Assume objects in the same component are not intended to be swept against each other
					const FTransform ComponentToQuery = MeshComponent->GetTransform();
					FTransform WorldToComponent = MeshComponent->GetTransform();
					WorldToComponent.SetScale3D(FVector::One());
					WorldToComponent = WorldToComponent.Inverse();

					const FTransform ObjectToWorld = Interface->GetTransform(PhysicsObject);
					const FTransform ObjectToQuery = ComponentToQuery * WorldToComponent * ObjectToWorld;

					if (!Shape->GetQueryEnabled())
					{
						continue;
					}

					FPhysicsShapeHandle ShapeRef{ Shape, nullptr };
					FPhysicsGeometryCollection GeomCollection = FPhysicsInterface::GetGeometryCollection(ShapeRef);
					if (!ShapeRef.GetGeometry().IsConvex())
					{
						continue;	//we skip complex shapes - should this respect ComplexAsSimple?
					}

					TArray<FOverlapResult> ShapeHits;
					FPhysicsInterface::GeomOverlapMulti(World, GeomCollection, ObjectToQuery.GetLocation(), ObjectToQuery.GetRotation(), ShapeHits, TraceChannel, QueryParams, ResponseParams, ObjectParams);

					for (const FOverlapResult& ShapeHit : ShapeHits)
					{
						overlap_hit OverlapHit = FromFOverlapResult(ShapeHit, Body->GetOwner(), ComponentToQuery, QueryConverter, CollisionElementBuilder);
						if (!OverlapHit.TargetComponent.IsInitialized())
						{
							continue;
						}

						OverlapHit.SourceVolume = MakeMeshPartCollisionElement({ TNonNullPtr<mesh_part>(Owner) });
						HitCollector(OverlapHit);
					}
				}
			}
		}();

		// Ok! Now that we've got our hits for this frame, trigger callbacks based on what changed,
		// exactly how the rigid_body::GenerateOverlapEvents does it for whole-body overlap detection.

		if (OverlapExitedEvent->HasListeners())
		{
			TSet<overlap_hit, FOverlapHitIdentityKeyFuncs> EndedOverlaps = OldOverlaps.Difference(NewOverlaps);
			if (EndedOverlaps.Num() > 0)
			{
				OverlapExitedEvent->Signal(FVerseValue(EndedOverlaps.Array()));
			}
		}

		if (OverlapEnteredEvent->HasListeners())
		{
			TSet<overlap_hit, FOverlapHitIdentityKeyFuncs> StartedOverlaps = NewOverlaps.Difference(OldOverlaps);
			if (StartedOverlaps.Num() > 0)
			{
				OverlapEnteredEvent->Signal(FVerseValue(StartedOverlaps.Array()));
			}
		}

		Swap(OldOverlaps, NewOverlaps);
	}

	// Returns true if any shape in any body is physically collidable
	bool has_collision_impl::GetCollidableImpl() const
	{
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (const UBodySetup* BodySetup = Body->GetBodySetup())
				{
					const int32 ElementCount = BodySetup->AggGeom.GetElementCount();
					if (!PerRigidBody.ShapeIndices)
					{
						continue;
					}
					for (const int32 ShapeIndex : *PerRigidBody.ShapeIndices)
					{
						if (0 <= ShapeIndex && ShapeIndex < ElementCount)
						{
							const FBodyInstance& BodyInst = Body->GetBodyInstance();
							if (BodyInst.GetBodySetup() && CollisionEnabledHasPhysics(BodyInst.GetShapeCollisionEnabled(ShapeIndex)))
							{
								return true;
							}
						}
					}
				}
			}
		}

		return false;
	}

	// Sets the physical collidability of every shape of every body
	void has_collision_impl::SetCollidableImpl(bool In)
	{
		IsCollidableInternal.Set(In, this);
		OnRep_IsCollidableInternal();
	}

	void has_collision_impl::OnRep_IsCollidableInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingIsCollidableRep = true;
			return;
		}
		
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				if (const UBodySetup* BodySetup = Body->GetBodySetup())
				{
					const int32 ElementCount = BodySetup->AggGeom.GetElementCount();
					if (!PerRigidBody.ShapeIndices)
					{
						continue;
					}
					for (const int32 ShapeIndex : *PerRigidBody.ShapeIndices)
					{
						if (0 <= ShapeIndex && ShapeIndex < ElementCount)
						{
							FBodyInstance& BodyInst = Body->GetBodyInstance();
							if (BodyInst.GetBodySetup())
							{
								ECollisionEnabled::Type OldEnum = BodyInst.GetShapeCollisionEnabled(ShapeIndex);
								bool bQuery, bPhysics, bProbe;
								CollisionEnabledToFlags(OldEnum, bQuery, bPhysics, bProbe);
								BodyInst.SetShapeCollisionEnabled(ShapeIndex, CollisionEnabledFromFlags(bQuery, IsCollidableInternal.Get(), bProbe));
							}
						}
					}
				}
			}
		}

		// Update overlap connector based on collision setting
		if (IsCollidableInternal.Get() && !OverlapUpdateConnector.IsConnected())
		{
			OverlapUpdateConnector = FExecutionManager::Get().RegisterObject(this, &has_collision_impl::FindOverlaps, FUpdateDependencies());
		}
		else if (OverlapUpdateConnector.IsConnected() && !IsCollidableInternal.Get())
		{
			FExecutionManager::Get().Unregister(OverlapUpdateConnector);
		}
	}

	void has_collision_impl::GetCollisionMaterialImpl(collision_material& Out) const
	{
		static const Chaos::FChaosPhysicsMaterial DefaultPhysicalMaterial;
		Out.InitFromChaosMaterial(DefaultPhysicalMaterial);
		
		InitCollisionMaterialFromChaosMaterial(Owner, Out);
	}

	void has_collision_impl::InitCollisionMaterialFromChaosMaterial(TObjectPtr<mesh_part> Owner, IVerseCollisionMaterial& Out)
	{
		if (IsValid(Owner) == false)
		{
			return;
		}

		// Try to populate the material with real data
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (const FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				FPhysicsCommand::ExecuteRead(Body->GetBodyInstance().GetPhysicsActor(), [&Out, &PerRigidBody, &Body](const FPhysicsActorHandle& Actor)
					{
						if (const UBodySetup* BodySetup = Body->GetBodySetup())
						{
							const int32 ElementCount = BodySetup->AggGeom.GetElementCount();
							if (!PerRigidBody.ShapeIndices)
							{
								return;
							}
							for (const int32 ShapeIndex : *PerRigidBody.ShapeIndices)
							{
								if (0 <= ShapeIndex && ShapeIndex < ElementCount)
								{
									const Chaos::FRigidBodyHandle_External& ChaosBody = Body->GetBodyInstance().GetPhysicsActor()->GetGameThreadAPI();
									const Chaos::FShapesArray& ShapesArray = ChaosBody.ShapesArray();
									if (ShapesArray.IsValidIndex(ShapeIndex))
									{
										if (const Chaos::FPerShapeData* PerShapeData = ShapesArray[ShapeIndex].Get())
										{
											const Chaos::FMaterialHandle& MaterialHandle = PerShapeData->GetMaterial(0);
											if (const Chaos::FChaosPhysicsMaterial* Material = MaterialHandle.Get())
											{
												Out.InitFromChaosMaterial(*Material);
											}
										}
									}
								}
							}
						}
					});
			}
		}
	}

	void has_collision_impl::SetCollisionMaterialImpl(collision_material const& In)
	{
		CollisionMaterialInternal.Set(In, this);
		OnRep_CollisionMaterialInternal();
	}

	void has_collision_impl::OnRep_CollisionMaterialInternal()
	{
		if (IsValid(Owner) == false)
		{
			bPendingCollisionMaterialRep = true;
			return;
		}
		
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				Chaos::FSingleParticlePhysicsProxy* Proxy = Body->GetBodyInstance().GetPhysicsActor();
				if (Proxy == nullptr)
				{
					bPendingCollisionMaterialPhysicsActor = true;
					return;
				}
			}
		}

		ApplyChaosMaterialHandleToShapes(Owner, ChaosMaterialHandle, CollisionMaterialInternal.Get());
	}

	void has_collision_impl::ApplyChaosMaterialHandleToShapes(TObjectPtr<mesh_part> Owner, TUniquePtr<Chaos::FMaterialHandle>& ChaosMaterialHandle, const IVerseCollisionMaterial& CollisionMaterial)
	{
		if (IsValid(Owner) == false)
		{
			return;
		}

		// Assume we need to create a new material
		// Note: This assumption will change with the "Find a scheme for sharing materials between identical instances" TODO on ChaosMaterialHandle
		if (!ChaosMaterialHandle)
		{
			ChaosMaterialHandle = MakeUnique<Chaos::FMaterialHandle>(Chaos::FPhysicalMaterialManager::Get().Create());
		}

		bool bAppliedInitialCopy = false;

		// Apply to all associated shapes
		if (Chaos::FChaosPhysicsMaterial* HandleMaterial = ChaosMaterialHandle->Get())
		{
			for (const FMeshPartPhysicsAssociation::FPerBodyAccessor PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
			{
				if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
				{
					FPhysicsCommand::ExecuteWrite(Body->GetBodyInstance().GetPhysicsActor(), [&](const FPhysicsActorHandle& Actor)
						{
							if (const UBodySetup* BodySetup = Body->GetBodySetup())
							{
								const int32 ElementCount = BodySetup->AggGeom.GetElementCount();
								if (!PerRigidBody.ShapeIndices)
								{
									return;
								}
								for (const int32 ShapeIndex : *PerRigidBody.ShapeIndices)
								{
									if (0 <= ShapeIndex && ShapeIndex < ElementCount)
									{
										const Chaos::FRigidBodyHandle_External& ChaosBody = Body->GetBodyInstance().GetPhysicsActor()->GetGameThreadAPI();
										const Chaos::FShapesArray& ShapesArray = ChaosBody.ShapesArray();
										if (ShapesArray.IsValidIndex(ShapeIndex))
										{
											if (Chaos::FPerShapeData* PerShapeData = ShapesArray[ShapeIndex].Get())
											{
												if (!bAppliedInitialCopy)
												{
													// Copy existing values. This is because there may be values that are not visible to Verse <public> than should remain (Verse::ue_collision_material)
													const Chaos::FMaterialHandle& ExistingMaterialHandle = PerShapeData->GetMaterial(0);

													*HandleMaterial = *ExistingMaterialHandle.Get();
													CollisionMaterial.WriteToChaosMaterial(*HandleMaterial);
													Chaos::FPhysicalMaterialManager::Get().UpdateMaterial(*ChaosMaterialHandle);

													bAppliedInitialCopy = true;
												}

												CollisionMaterial.WriteToChaosMaterial(*HandleMaterial);
												PerShapeData->SetMaterial(*ChaosMaterialHandle);
											}
										}
									}
								}
							}
						});
				}
			}
		}
	}

	// This collision callback happens once per frame, every time there is ANY collision data
	// received from the solver, even if it's empty. Not amazing, but that's how it be right now.
	void has_collision_impl::OnCollisionCallback(FVerseRigidBody* RigidBody, const Chaos::FCollisionEventData& CollisionEventData)
	{
		// Get the subscribable event ptrs
		subscribable_event_intrnl& CollisionEnteredEventSubscribable = *Cast<subscribable_event_intrnl>(CollisionEnteredEventImpl.Get().GetObject().Get());
		subscribable_event_intrnl& CollisionEventSubscribable = *Cast<subscribable_event_intrnl>(CollisionEventImpl.Get().GetObject().Get());
		subscribable_event_intrnl& CollisionExitedEventSubscribable = *Cast<subscribable_event_intrnl>(CollisionExitedEventImpl.Get().GetObject().Get());

		// Skip the per-frame collision rebuild and signal pass when no Verse code is
		// listening. Drop prior state so a future subscriber sees fresh "enter" events
		// rather than stale "exit" events - matches the FindOverlaps early-out behaviour.
		if (!CollisionEnteredEventSubscribable.HasListeners() &&
			!CollisionEventSubscribable.HasListeners() &&
			!CollisionExitedEventSubscribable.HasListeners())
		{
			PrevCollisions.Reset();
			return;
		}

		// Get lists of currently touching components and parts
		UpdateCurrCollisions(CollisionEventData);

		// Run new and continuing contact callbacks
		for (TPair<TObjectPtr<component>, FCollision> CurrCollision : CurrCollisions)
		{
			if (FCollision* PrevCollision = PrevCollisions.Find(CurrCollision.Key))
			{

				/*
					Thought experiment:

						// Say you've got this data:
						PrevCollision { Component A, Part A0, Part A1 }
						CurrCollision { Component A, Part A1, Part A2 }

						// Then you want to trigger these events:
						CollisionExited(Component A, Part A0)
						CollisionContinued(Component A, Part A1)
						CollisionEntered(Component A Part A2)


					Process:

						for Part in CurrCollision.Parts:
							if PrevCollision.Parts.Contains(Part):
								CollisionContinued(Part)
								PrevCollision.Parts.Remove(Part)
							else:
								EnteredCollision(Part)
						for Part in PrevCollision.Parts:
							ExitedCollision(Part)
				*/

				for (const TPair<TNonNullPtr<mesh_part>, TArray<collision_hit>>& CurrPartHits : CurrCollision.Value.MeshPartHits)
				{
					if (PrevCollision->MeshPartHits.Contains(CurrPartHits.Key))
					{
						CollisionEventSubscribable.Signal(FVerseValue(CurrPartHits.Value)); // TODO: Only send hits for Part

						// Remove the part from the prev collision - because we'll trigger "exited" events for all
						// elements that remain.
						PrevCollision->MeshPartHits.Remove(CurrPartHits.Key);
					}
					else
					{
						CollisionEnteredEventSubscribable.Signal(FVerseValue(CurrPartHits.Value)); // TODO Only send hits for Part
					}
				}

				for (const TPair<TNonNullPtr<mesh_part>, TArray<collision_hit>>& PrevPartHits : PrevCollision->MeshPartHits)
				{
					CollisionExitedEventSubscribable.Signal(FVerseValue(PrevPartHits.Value));
				}

				// Fire a "collision continued" event for all hits that were against non-parts (ie, components with no mesh part specifications)
				if (CurrCollision.Value.MeshComponentHits.Num() > 0)
				{
					CollisionEventSubscribable.Signal(FVerseValue(CurrCollision.Value.MeshComponentHits));
				}

				// In the next phase we'll loop over all prev collisions checking for presence
				// in the curr collisions list. Rather than actually performing the check in the
				// next loop we can remove all elements that are present in both, which should
				// leave only the elements which we've just lost contact with.
				PrevCollisions.Remove(CurrCollision.Key);
			}
			else
			{
				// Run callback for new collisions against mesh parts
				for (const TPair<TNonNullPtr<mesh_part>, TArray<collision_hit>>& CurrPartHits : CurrCollision.Value.MeshPartHits)
				{
					CollisionEnteredEventSubscribable.Signal(FVerseValue(CurrPartHits.Value)); // TODO: only send hits from Part
				}

				// Run callback for new collisions against non-part components
				if (CurrCollision.Value.MeshComponentHits.Num() > 0)
				{
					CollisionEnteredEventSubscribable.Signal(FVerseValue(CurrCollision.Value.MeshComponentHits));
				}
			}
		}

		// Run lost contact callbacks.
		// 
		// NOTE: Since we removed all elements which appeared in both sets, we are guaranteed that
		// any elements that remain in the prev set will be "lost" contacts.
		for (TPair<TObjectPtr<component>, FCollision> PrevCollision : PrevCollisions)
		{
			// Run callback for lost contact with mesh parts
			for (const TPair<TNonNullPtr<mesh_part>, TArray<collision_hit>>& PrevPartHits : PrevCollision.Value.MeshPartHits)
			{
				CollisionExitedEventSubscribable.Signal(FVerseValue(PrevPartHits.Value)); // TODO: Add hits only from Part
			}

			// Run callback for lost contact with non-part components
			if (PrevCollision.Value.MeshComponentHits.Num() > 0)
			{
				CollisionExitedEventSubscribable.Signal(FVerseValue(PrevCollision.Value.MeshComponentHits));
			}
		}

		// Put previous where current is
		Swap(PrevCollisions, CurrCollisions);

		// If we still have anything to track, ask the scene to re-dispatch us next frame
		// so we can fire exit events even if no collisions involve us next frame.
		if (PrevCollisions.Num() > 0 && RigidBody != nullptr)
		{
			RigidBody->NotifyHadContactThisFrame();
		}
	}

	void has_collision_impl::UpdateCurrCollisions(const Chaos::FCollisionEventData& CollisionEventData)
	{
		// Clear the current list of collisions for new population
		CurrCollisions.Reset();

		// Probably shoulnd't do it this way, but we just grab the phys scene from the first
		// body that we find.
		FVersePhysicsScene* PhysScene = nullptr;

		// Get a list of proxies for the bodies in this mesh part, and cache the phys scene
		TArray<const IPhysicsProxyBase*> Proxies;
		TSet<int32> OwnShapeIndices;
		for (const FMeshPartPhysicsAssociation::FPerBodyAccessor& PerRigidBody : FMeshPartPhysicsAssociation::GetBodies(Owner))
		{
			if (FVerseRigidBody* Body = PerRigidBody.RigidBody)
			{
				Proxies.Add(Body->GetBodyInstance().GetPhysicsActor());

				// cache the first physscene we find
				if (PhysScene == nullptr)
				{
					PhysScene = Body->GetPhysicsScene();
				}

				if (PerRigidBody.ShapeIndices)
				{
					OwnShapeIndices.Append(*PerRigidBody.ShapeIndices);
				}
			}
		}

		// No associated shapes = no data has_collision can act upon = collision events shouldn't fire
		if (OwnShapeIndices.IsEmpty())
		{
			return;
		}

		if (!ensureMsgf(PhysScene, TEXT("Phys scene is null!")))
		{
			return;
		}

		// Iterate through collision events involving these proxies to build a list of components
		// and parts that this mesh part is currently touching.
		for (Chaos::FCollisionEventDataIterator It(MakeArrayView(Proxies), CollisionEventData); It; ++It)
		{
			const Chaos::FCollidingDataIndex CollidingDataIndex = It.GetCurrentCollidingDataIndex();
			if (CollidingDataIndex.IsValid())
			{
				const Chaos::FCollidingData& Hit = CollisionEventData.CollisionData.AllCollisionsArray[CollidingDataIndex.GetIndex()];
				if (PhysScene->IsValidProxy(Hit.Proxy1) && PhysScene->IsValidProxy(Hit.Proxy2))
				{
					// Extract the other object's verse component and shape index
					const bool bSwapOrder = CollidingDataIndex.GetProxyIndex() != 0;
					const IPhysicsProxyBase* OtherProxy = bSwapOrder ? Hit.Proxy1 : Hit.Proxy2;
					component* OtherComponent = FEntityComponentChaosData::GetComponentFromPhysicsProxy(OtherProxy);
					const int32 OwnShapeIndex = bSwapOrder ? Hit.ShapeIndex2 : Hit.ShapeIndex1;
					const int32 OtherShapeIndex = bSwapOrder ? Hit.ShapeIndex1 : Hit.ShapeIndex2;

					// Skip contacts that aren't on one of the shapes of this mesh_part
					if (!OwnShapeIndices.Contains(OwnShapeIndex))
					{
						continue; // Collision was with this body, but different mesh_part
					}

					// Try to find the corresponding mesh parts on the other side of this collision
					if (TObjectPtr<mesh_component> OtherMeshComponent = Cast<mesh_component>(OtherComponent))
					{
						// If there was a verse component on the other end of the collision, add it to
						// our list of currently touching components
						FCollision& CurrCollision = CurrCollisions.FindOrAdd(OtherComponent);

						// Get the collision hit objects for this collision
						collision_hit CollisionHit = FromFCollidingData(Hit, bSwapOrder);
						CollisionHit.CollisionVolumes.SourceComponent = Owner ? Owner->GetOwner() : nullptr;
						CollisionHit.CollisionVolumes.TargetComponent = OtherMeshComponent;
						CollisionHit.CollisionVolumes.SourceVolume = Owner ? MakeMeshPartCollisionElement({ TNonNullPtr<mesh_part>(Owner) }) : MakeMeshPartCollisionElement({});
						CollisionHit.CollisionVolumes.TargetVolume = MakeMeshPartCollisionElement({});

						// If we hit a part or parts on the other component, store this hit as a "part" hit.
						// Otherwise store it as a component hit.
						if (OtherShapeIndex != INDEX_NONE)
						{
							const TSet<TNonNullPtr<mesh_part>> OtherMeshParts = FMeshPartPhysicsAssociation::FindMeshPartsForBody(OtherMeshComponent, OtherMeshComponent->GetVerseRigidBody(), OtherShapeIndex);
							if (OtherMeshParts.Num() > 0)
							{
								CollisionHit.CollisionVolumes.TargetVolume = MakeMeshPartCollisionElement(OtherMeshParts);
								for (TNonNullPtr<mesh_part> OtherMeshPart : OtherMeshParts)
								{
									TArray<collision_hit>& Hits = CurrCollision.MeshPartHits.FindOrAdd(OtherMeshPart);
									Hits.Add(CollisionHit);
								}

								continue;
							}
						}

						CurrCollision.MeshComponentHits.Add(CollisionHit);
					}
				}
			}
		}
	}


	TObjectPtr<mesh_part_collision_element> has_collision_impl::MakeMeshPartCollisionElement(const TSet<TNonNullPtr<mesh_part>> MeshParts)
	{
		TObjectPtr<mesh_part_collision_element> CollisionElement = NewObject<mesh_part_collision_element>();
		CollisionElement->MeshParts.Init(MeshParts.Array(), CollisionElement);
		return CollisionElement;
	}
} // namespace verse
