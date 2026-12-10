// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosModularVehicle/ModularVehicleSimulationCU.h"

#include "ChaosModularVehicle/ModularVehicleDefaultAsyncInput.h"
#include "SimModule/SimModulesInclude.h"
#include "SimModule/ModuleInput.h"
#include "PhysicsEngine/PhysicsObjectExternalInterface.h"
#include "PhysicsProxy/ClusterUnionPhysicsProxy.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Chaos/ClusterUnionManager.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/DebugDrawQueue.h"
#include "Chaos/PhysicsObjectCollisionInterface.h"
#include "Chaos/PhysicsObjectInternalInterface.h"
#include "Chaos/ShapeInstance.h"
#include "Engine/World.h"
#include "Engine/HitResult.h"
#include "ChaosModularVehicle/ModularVehicleDebug.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/OverlapResult.h"
#include "Physics/GenericPhysicsInterface.h"
#include "Physics/PhysicsInterfaceUtils.h"
#include "Runtime/Experimental/Chaos/Private/Chaos/PhysicsObjectInternal.h"

#include "AutoRTFM.h"

#include <atomic>

FModularVehicleDebugParams GModularVehicleDebugParams;
DEFINE_LOG_CATEGORY(LogModularVehicleSim);

bool bModularVehicle_DumpModuleTreeStructure_Enabled = false;
FAutoConsoleVariableRef CVarModularVehicleDumpModuleTreeStructureEnabled2(TEXT("p.ModularVehicle.DumpModuleTreeStructure.Enabled"), bModularVehicle_DumpModuleTreeStructure_Enabled, TEXT("Enable/Disable logging of module tree structure every time there is a change."));

FAutoConsoleVariableRef CVarChaosModularVehiclesRaycastsEnabled(TEXT("p.ModularVehicle.SuspensionRaycastsEnabled"), GModularVehicleDebugParams.SuspensionRaycastsEnabled, TEXT("Enable/Disable Suspension Raycasts."));

bool bModularVehicle_ResimRaycastCache_Enabled = false;
FAutoConsoleVariableRef CVarModularVehicleResimRaycastCache(TEXT("p.ModularVehicle.ResimRaycastCache.Enabled"), bModularVehicle_ResimRaycastCache_Enabled, TEXT("Enable/Disable caching suspension raycasts for replay during network resimulation. When disabled, full raycasts are performed during resim frames."));

bool bModularVehicle_ResimRaycastCache_ExactReplay = true;
FAutoConsoleVariableRef CVarModularVehicleResimRaycastCacheExactReplay(TEXT("p.ModularVehicle.ResimRaycastCache.ExactReplay"), bModularVehicle_ResimRaycastCache_ExactReplay, TEXT("When a resim frame traces from the same endpoints as the cached frame, reuse the cached spring offset instead of the ray-plane intersection."));

bool bModularVehicle_IgnoreQueryOnlyShapesForSuspension = true;
FAutoConsoleVariableRef CVarModularVehicleIgnoreQueryOnlyShapesForSuspension(TEXT("p.ModularVehicle.IgnoreQueryOnlyShapesForSuspension"), bModularVehicle_IgnoreQueryOnlyShapesForSuspension, TEXT("Whether to ignore QueryOnly shapes for suspension raycasts. Objects whose shapes are all QueryOnly are left out of the traces, so a wheel finds the ground beneath them. A QueryOnly hit on an object that also has simulated shapes gives the wheel no ground."));

bool bModularVehicle_OutputData_Reuse = true;
FAutoConsoleVariableRef CVarModularVehicleOutputDataReuse(TEXT("p.ModularVehicle.OutputData.Reuse"), bModularVehicle_OutputData_Reuse, TEXT("Refill the physics thread output data of an earlier step instead of allocating new output data on every step. Applies only to output data types that support reuse."));

bool bModularVehicle_SuspensionPhysicsObjectOverlap = false;
FAutoConsoleVariableRef CVarModularVehicleSuspensionPhysicsObjectOverlap(TEXT("p.ModularVehicle.SuspensionPhysicsObjectOverlap"), bModularVehicle_SuspensionPhysicsObjectOverlap, TEXT("Find suspension ground candidates with the physics thread overlap that returns physics objects, skipping the FOverlapResult conversion and its game thread reads."));

bool bModularVehicle_SuspensionPrebuiltQueryFilter = false;
FAutoConsoleVariableRef CVarModularVehicleSuspensionPrebuiltQueryFilter(TEXT("p.ModularVehicle.SuspensionPrebuiltQueryFilter"), bModularVehicle_SuspensionPrebuiltQueryFilter, TEXT("Reuse the suspension overlap query filter between steps instead of building it for every overlap. Applies with p.ModularVehicle.SuspensionPhysicsObjectOverlap."));

const Chaos::Filter::FQueryFilterData& FModularVehicleSimulation::FSuspensionQueryFilterCache::Get(ECollisionChannel InChannel, const FCollisionQueryParams& InParams, const FCollisionResponseParams& InResponseParams)
{
	if (!bValid || InChannel != Channel || InParams.bTraceComplex != bTraceComplex || InParams.IgnoreMask != IgnoreMask || !(InResponseParams.CollisionResponse == Responses))
	{
		// Same arguments GeomOverlapMulti uses for a gather all query with default object params.
		FilterData = CreateChaosQueryFilterData(InChannel, InParams.bTraceComplex, InResponseParams.CollisionResponse, InParams, FCollisionObjectQueryParams::DefaultObjectQueryParam, /*bMultitrace=*/true);
		Responses = InResponseParams.CollisionResponse;
		Channel = InChannel;
		IgnoreMask = InParams.IgnoreMask;
		bTraceComplex = InParams.bTraceComplex;
		bValid = true;
	}
	return FilterData;
}

namespace ModularVehicleOutputReuse
{
	std::atomic<uint64> NextLayoutId{ 0 };
}

#if !UE_BUILD_SHIPPING
bool bModularVehicle_ResimRaycastCache_DebugIncludeLocalPlayer = false;
FAutoConsoleVariableRef CVarModularVehicleResimRaycastCacheDebugIncludeLocalPlayer(TEXT("p.ModularVehicle.ResimRaycastCache.Debug.IncludeLocalPlayer"), bModularVehicle_ResimRaycastCache_DebugIncludeLocalPlayer, TEXT("Testing only, not in Shipping. Also let the locally controlled vehicle use the resim raycast cache, so a single-vehicle test exercises it."));
#endif

namespace ModularVehicleSuspensionCache
{
	std::atomic<uint32> SceneBodyGeneration{ 0 };

	/** The cached ground bodies still exist and are still in the scene. */
	bool AreBodiesValid(const FModularVehicleSimulation::FSuspensionRaycastCacheFrame& Frame)
	{
		if (Frame.SceneBodyGeneration != SceneBodyGeneration.load(std::memory_order_relaxed))
		{
			return false;
		}
		for (const FCachedSuspensionRaycast& Raycast : Frame.Raycasts)
		{
			// Unregistering disables a particle at once but frees it frames later.
			if (Raycast.GroundParticle && Raycast.GroundParticle->Disabled())
			{
				return false;
			}
		}
		return true;
	}
}

namespace ModularVehicleGroundBodies
{
	std::atomic<uint32> FreedBodyGeneration{ 0 };
}

namespace ModularVehicleSuspension
{
	/** An enabled raycast suspension and the data its raycast needs this step. */
	struct FRaycastSuspension
	{
		int32 NodeIdx = INDEX_NONE;
		Chaos::FSuspensionBaseInterface* Suspension = nullptr;
		Chaos::FWheelBaseInterface* Wheel = nullptr;
		/** WheelRadius and Trace are only filled on the trace path, by ComputeSuspensionTraces. */
		float WheelRadius = 0.f;
		Chaos::FSpringTrace Trace;
	};
	using FRaycastSuspensions = TArray<FRaycastSuspension, TInlineAllocator<8>>;
	using FWheels = TArray<Chaos::FWheelBaseInterface*, TInlineAllocator<8>>;

	/** Gathers the enabled wheels, and each enabled raycast suspension with its wheel, in node order. */
	void GatherWheelsAndRaycastSuspensions(const TArray<Chaos::FSimModuleTree::FSimModuleNode>& ModuleArray, FWheels& OutWheels, FRaycastSuspensions& OutSuspensions)
	{
		for (int32 NodeIdx = 0; NodeIdx < ModuleArray.Num(); ++NodeIdx)
		{
			const Chaos::FSimModuleTree::FSimModuleNode& Node = ModuleArray[NodeIdx];
			if (Node.IsValid() && Node.SimModule && Node.SimModule->IsEnabled())
			{
				if (Chaos::FWheelBaseInterface* Wheel = Node.SimModule->Cast<Chaos::FWheelBaseInterface>())
				{
					OutWheels.Add(Wheel);
				}

				if (Node.SimModule->IsClustered() && Node.SimModule->IsBehaviourType(Chaos::eSimModuleTypeFlags::Raycast))
				{
					FRaycastSuspension& Raycast = OutSuspensions.Emplace_GetRef();
					Raycast.NodeIdx = NodeIdx;
					Raycast.Suspension = static_cast<Chaos::FSuspensionBaseInterface*>(Node.SimModule);
					if (Raycast.Suspension->GetWheelSimTreeIndex() != Chaos::ISimulationModuleBase::INVALID_IDX)
					{
						Raycast.Wheel = static_cast<Chaos::FWheelBaseInterface*>(ModuleArray[Raycast.Suspension->GetWheelSimTreeIndex()].SimModule);
					}
				}
			}
		}
	}

	/** Fills each suspension's wheel radius and world trace endpoints. Returns the bounds of all the traces. */
	FBox ComputeSuspensionTraces(TArrayView<FRaycastSuspension> Suspensions, float DeltaSeconds, const FTransform& BodyTransform, const FVector& Velocity)
	{
		FBox Box;
		Box.Init();
		for (FRaycastSuspension& Raycast : Suspensions)
		{
			// would be cleaner an faster to just store radius in suspension also
			Raycast.WheelRadius = Raycast.Wheel ? Raycast.Wheel->GetWheelRadius() : 0.f;
			Raycast.Suspension->GetWorldTraceEndpoints(DeltaSeconds, BodyTransform, Velocity, Raycast.WheelRadius, Raycast.Trace);
			Box += Raycast.Trace.Start;
			Box += Raycast.Trace.End;
		}
		return Box;
	}

	/** Whether every shape of Object that collides is QueryOnly, so the object can never hold a wheel up. */
	bool HasOnlyQueryOnlyShapes(Chaos::FReadPhysicsObjectInterface_Internal& Interface, const Chaos::FConstPhysicsObjectHandle Object)
	{
		bool bHasQueryOnlyShape = false;
		bool bHasSimShape = false;
		Interface.VisitEveryShape({ &Object, 1 }, [&bHasQueryOnlyShape, &bHasSimShape](const Chaos::FConstPhysicsObjectHandle, Chaos::FShapeInstance* Shape)
		{
			const Chaos::FCollisionData& CollisionData = Shape->GetCollisionData();
			bHasQueryOnlyShape |= CollisionData.HasQueryOnlyData();
			bHasSimShape = CollisionData.bSimCollision;
			// Returning true ends the visit.
			return bHasSimShape;
		});
		return bHasQueryOnlyShape && !bHasSimShape;
	}
}

void FModularVehicleSimulation::NotifySceneBodyUnregistered()
{
	// A Verse transaction can unregister a body on the game thread, and AutoRTFM forbids atomic writes inside one.
	// An extra bump from a transaction that later aborts only costs one live trace.
	UE_AUTORTFM_OPEN
	{
		ModularVehicleSuspensionCache::SceneBodyGeneration.fetch_add(1, std::memory_order_relaxed);
	};
}

void FModularVehicleSimulation::NotifySceneBodyFreed()
{
	ModularVehicleGroundBodies::FreedBodyGeneration.fetch_add(1, std::memory_order_relaxed);
}

void FModularVehicleSimulation::ClearGroundBodiesIfBodyFreed()
{
	const uint32 CurrentFreedBodyGeneration = ModularVehicleGroundBodies::FreedBodyGeneration.load(std::memory_order_relaxed);
	if (GroundBodyFreedGeneration == CurrentFreedBodyGeneration)
	{
		return;
	}
	GroundBodyFreedGeneration = CurrentFreedBodyGeneration;

	// Disabled wheels too: the module velocity update reads every wheel's ground body, while the raycast step clears only enabled wheels.
	int32 NumCleared = 0;
	for (const Chaos::FSimModuleTree::FSimModuleNode& Node : SimModuleTree->GetSimulationModuleTree())
	{
		if (Node.IsValid())
		{
			if (Chaos::FWheelBaseInterface* Wheel = Node.SimModule->Cast<Chaos::FWheelBaseInterface>())
			{
				if (Wheel->GetGroundBody())
				{
					Wheel->ClearGroundBody();
					++NumCleared;
				}
			}
		}
	}
	UE_CLOGF(NumCleared > 0, LogModularVehicleSim, Verbose, "Cleared %d wheel ground bodies after a physics body was freed", NumCleared);
}

#if CHAOS_DEBUG_DRAW
FAutoConsoleVariableRef CVarChaosModularVehiclesShowRaycasts(TEXT("p.ModularVehicle.ShowSuspensionRaycasts"), GModularVehicleDebugParams.ShowSuspensionRaycasts, TEXT("Enable/Disable Suspension Raycast Visualisation."));
FAutoConsoleVariableRef CVarChaosModularVehiclesShowWheelData(TEXT("p.ModularVehicle.ShowWheelData"), GModularVehicleDebugParams.ShowWheelData, TEXT("Enable/Disable Displaying Wheel Simulation Data."));
FAutoConsoleVariableRef CVarChaosModularVehiclesShowRaycastMaterial(TEXT("p.ModularVehicle.ShowRaycastMaterial"), GModularVehicleDebugParams.ShowRaycastMaterial, TEXT("Enable/Disable Raycast Material Hit Visualisation."));
FAutoConsoleVariableRef CVarChaosModularVehiclesShowWheelCollisionNormal(TEXT("p.ModularVehicle.ShowWheelCollisionNormal"), GModularVehicleDebugParams.ShowWheelCollisionNormal, TEXT("Enable/Disable Wheel Collision Normal Visualisation."));
FAutoConsoleVariableRef CVarChaosModularVehiclesFrictionOverride(TEXT("p.ModularVehicle.FrictionOverride"), GModularVehicleDebugParams.FrictionOverride, TEXT("Override the physics material friction value.."));
FAutoConsoleVariableRef CVarChaosModularVehiclesDisableAnim(TEXT("p.ModularVehicle.DisableAnim"), GModularVehicleDebugParams.DisableAnim, TEXT("Disable animating wheels, etc"));
#endif

void FModularVehicleSimulation::Initialize(TUniquePtr<Chaos::FSimModuleTree>& InSimModuleTree)
{
	UE_LOGF(LogModularVehicleSim, Log, "FModularVehicleSimulation::Initialize");

	SimModuleTree = MoveTemp(InSimModuleTree);
	++SimTreeRevision;
}

void FModularVehicleSimulation::Terminate()
{
	UE_LOGF(LogModularVehicleSim, Log, "FModularVehicleSimulation::Terminate");

	RootParticle = nullptr;
	SuspensionRaycastCache.Empty();
	SimModuleTree.Reset(nullptr);
	++SimTreeRevision;
}

void FModularVehicleSimulation::Simulate(UWorld* InWorld, float DeltaSeconds, const FModularVehicleAsyncInput& InputData, FModularVehicleAsyncOutput& OutputData, IPhysicsProxyBase* Proxy, Chaos::FPBDRigidParticleHandle* InRigidHandle)
{
	// Use pre-resolved handle instead of CacheRootParticle - handle was validated by caller
	RootParticle = InRigidHandle;

	ActionTreeUpdates();

	Chaos::FPBDRigidsSolver* RigidsSolver = static_cast<Chaos::FPBDRigidsSolver*>(Proxy->GetSolver<Chaos::FPhysicsSolver>());
	int CurrentFrame = -1;
	if (RigidsSolver != nullptr)
	{
		Chaos::FRewindData* RewindData = RigidsSolver->GetRewindData();
		if (RewindData != nullptr)
		{
			CurrentFrame = RewindData->CurrentFrame();
		}
	}

	SimulateModuleTree(InWorld, DeltaSeconds, InputData, OutputData, Proxy, InRigidHandle);
}

void FModularVehicleSimulation::OnContactModification(Chaos::FCollisionContactModifier& Modifier, IPhysicsProxyBase* Proxy)
{
	using namespace Chaos;
	Chaos::EnsureIsInPhysicsThreadContext();

	if (SimModuleTree.IsValid())
	{
		// Excludes the game thread rebuilding or removing modules while the callback or the walk reads them.
		UE::TReadScopeLock TreeConfigLock(TreeConfigurationLock);
		if (!ContactModificationCallback.ExecuteIfBound(this, Modifier, Proxy, SimModuleTree.Get()))
		{
			SimModuleTree->OnContactModification(Modifier, Proxy);
		}
	}
}

const FModularVehicleSimulation::FSuspensionRaycastCacheFrame* FModularVehicleSimulation::FindSuspensionRaycastCache(const int32 PhysicsFrame) const
{
	if (PhysicsFrame == INDEX_NONE || SuspensionRaycastCache.Num() != SuspensionRaycastCacheSize)
	{
		return nullptr;
	}

	const FSuspensionRaycastCacheFrame& Slot = SuspensionRaycastCache[FMath::Abs(PhysicsFrame) % SuspensionRaycastCacheSize];
	return (Slot.bValid && Slot.PhysicsFrame == PhysicsFrame) ? &Slot : nullptr;
}

FModularVehicleSimulation::FSuspensionRaycastCacheFrame& FModularVehicleSimulation::AcquireSuspensionRaycastCache(const int32 PhysicsFrame)
{
	FSuspensionRaycastCacheFrame& Slot = SuspensionRaycastCache[FMath::Abs(PhysicsFrame) % SuspensionRaycastCacheSize];
	if (Slot.PhysicsFrame != PhysicsFrame)
	{
		Slot.PhysicsFrame = PhysicsFrame;
		Slot.bValid = false;
	}
	return Slot;
}

void FModularVehicleSimulation::InvalidateSuspensionRaycastCache()
{
	for (FSuspensionRaycastCacheFrame& Slot : SuspensionRaycastCache)
	{
		Slot.bValid = false;
		Slot.PhysicsFrame = INDEX_NONE;
	}
}

void FModularVehicleSimulation::PostSolve(UWorld* InWorld, float DeltaSeconds, IPhysicsProxyBase* Proxy, Chaos::FPBDRigidParticleHandle* InRigidHandle)
{
	using namespace Chaos;
	Chaos::EnsureIsInPhysicsThreadContext();

	if (SimModuleTree.IsValid())
	{
		// Excludes the game thread rebuilding or removing modules while the callback or the walk reads them.
		UE::TReadScopeLock TreeConfigLock(TreeConfigurationLock);
		if (!PostSolveCallback.ExecuteIfBound(this, DeltaSeconds, SimInputData, Proxy, InRigidHandle, SimModuleTree.Get()))
		{
			SimModuleTree->PostSolve(DeltaSeconds, SimInputData, Proxy, InRigidHandle);
		}
	}
}

void FModularVehicleSimulation::SimulateModuleTree(UWorld* InWorld, float DeltaSeconds, const FModularVehicleAsyncInput& InputData, FModularVehicleAsyncOutput& OutputData, IPhysicsProxyBase* Proxy, Chaos::FPBDRigidParticleHandle* InRigidHandle)
{
	Chaos::EnsureIsInPhysicsThreadContext();

	// Excludes the game thread terminating and reconstructing modules while they simulate; FSuspensionSimModule
	// replaces the ConstraintHandle that Simulate reads. Must not enclose ActionTreeUpdates, which takes this for write.
	UE::TReadScopeLock TreeConfigLock(TreeConfigurationLock);

	// Use pre-resolved handle
	RootParticle = InRigidHandle;

	if (Proxy && SimModuleTree.IsValid())
	{
		int InitialNum = SimModuleTree->GetSimulationModuleTree().Num();
		if (InitialNum == 0)
		{
			return;
		}
		//if (InWorld)
		//{
		//	WriteNetReport(InWorld->IsNetMode(NM_Client), FString::Printf(TEXT("X %s,  R %s,  V %s,  W %s")
		//		, *Proxy->GetParticle_Internal()->X().ToString()
		//		, *Proxy->GetParticle_Internal()->R().ToString()
		//		, *Proxy->GetParticle_Internal()->V().ToString()
		//		, *Proxy->GetParticle_Internal()->W().ToString()));
		//}

		UE::TReadScopeLock InputConfigLock(InputConfigurationLock);

		ControlInputsCopy = InputData.PhysicsInputs.NetworkInputs.VehicleInputs.Container;

		if (ImplementsTestBuffer())
		{
			Chaos::FPBDRigidsSolver* RigidsSolver = static_cast<Chaos::FPBDRigidsSolver*>(Proxy->GetSolver<Chaos::FPhysicsSolver>());
			check(RigidsSolver);
			const int32 CurrentPhysicsFrame = RigidsSolver->GetCurrentFrame();

			if (TestInputBufferStartFrame < 0)
			{
				TestInputBufferStartFrame = CurrentPhysicsFrame;
			}

			if (TestInputBufferStartFrame <= CurrentPhysicsFrame)
			{
				int32 InputFrame = (CurrentPhysicsFrame - TestInputBufferStartFrame);

				if (ImplementsLoopingTestBuffer() && !TestInputBuffer.IsValidIndex(InputFrame))
				{
					TestInputBufferStartFrame = CurrentPhysicsFrame;
					InputFrame = 0;
				}

				if (TestInputBuffer.IsValidIndex(InputFrame))
				{
					ControlInputsCopy = TestInputBuffer[InputFrame];
				}
			}
		}

		FInputInterface InputInterface(InputNameMap, ControlInputsCopy, InputQuantizationType);

		StateInputsCopy = InputData.PhysicsInputs.StateInputs.StateInputContainer;
		FInputInterface StateInterface(StateNameMap, StateInputsCopy, InputQuantizationType);

		SimInputData.ControlInputs = &InputInterface;
		SimInputData.StateInputs = &StateInterface;
		SimInputData.bKeepVehicleAwake = InputData.PhysicsInputs.NetworkInputs.VehicleInputs.KeepAwake;
		SimInputData.CurrentTimeDilation = InputData.PhysicsInputs.CurrentTimeDilation;

		ClearGroundBodiesIfBodyFreed();

		if(SimModuleTree->GetSimTreeProcessingOrder() != ESimTreeProcessingOrder::ManualOverride)
		{
			PerformAdditionalSimWork(DeltaSeconds, InWorld, InputData, Proxy, SimInputData);
		}
		// run the dynamics simulation, engine, suspension, wheels, aerofoils etc.
		SimModuleTree->Simulate(DeltaSeconds, SimInputData, Proxy, RootParticle);

		if(SimModuleTree->GetSimTreeProcessingOrder() == ESimTreeProcessingOrder::ManualOverride)
		{
			VehicleSimulationCallback.Broadcast(this, InWorld, DeltaSeconds, InputData, SimInputData, Proxy, RootParticle, SimModuleTree.Get());
		}

		// Clear those Inputs that we don't want to remain set if the physics simulation thread ticks more frames than the GT
		InputData.PhysicsInputs.NetworkInputs.VehicleInputs.Container.ClearConsumedInputs();
		InputData.PhysicsInputs.StateInputs.StateInputContainer.ClearConsumedInputs();
	}

}

void FModularVehicleSimulation::PerformAdditionalSimWork(float DeltaSeconds, UWorld* InWorld, const FModularVehicleAsyncInput& InputData, IPhysicsProxyBase* Proxy, Chaos::FAllInputs& AllInputs)
{
	using namespace Chaos;
	check(Proxy);
	Chaos::EnsureIsInPhysicsThreadContext();
	QUICK_SCOPE_CYCLE_COUNTER(STAT_VehicleSim_PerformAdditionalSimWork);

	bool bIsResimming = false;
	int32 CurrentPhysicsFrame = INDEX_NONE;
	if (Chaos::FPhysicsSolver* Solver = Proxy->GetSolver<Chaos::FPhysicsSolver>())
	{
		if (auto* Evolution = Solver->GetEvolution())
		{
			bIsResimming = Evolution->IsResimming();
		}
		CurrentPhysicsFrame = static_cast<Chaos::FPBDRigidsSolver*>(Solver)->GetCurrentFrame();
	}

	if (SuspensionRaycastCache.Num() != SuspensionRaycastCacheSize)
	{
		SuspensionRaycastCache.SetNum(SuspensionRaycastCacheSize);
	}

	// One walk of the module tree serves the ground body clear and the suspension raycasts below.
	ModularVehicleSuspension::FRaycastSuspensions RaycastSuspensions;
	if (SimModuleTree)
	{
		ModularVehicleSuspension::FWheels Wheels;
		ModularVehicleSuspension::GatherWheelsAndRaycastSuspensions(SimModuleTree->GetSimulationModuleTree(), Wheels, RaycastSuspensions);

		// clear all ground interactions
		for (FWheelBaseInterface* Wheel : Wheels)
		{
			Wheel->ClearGroundBody();
		}
	}

	if (SimModuleTree && RootParticle)
	{
		FRigidTransform3 ClusterWorldTM = FRigidTransform3(RootParticle->GetX(), RootParticle->GetR());
		AllInputs.VehicleWorldTransform = ClusterWorldTM;
		FVector ClusterVelocity = RootParticle->GetV();
		
		const TArray<FSimModuleTree::FSimModuleNode>& ModuleArray = SimModuleTree->GetSimulationModuleTree();

		// Only vehicles this client does not control replay cached contacts; the locally controlled vehicle always
		// traces.
		bool bControllerAllowsCache = !InputData.bIsLocallyControlled;
#if !UE_BUILD_SHIPPING
		bControllerAllowsCache |= bModularVehicle_ResimRaycastCache_DebugIncludeLocalPlayer;
#endif
		const bool bCacheEnabled = bModularVehicle_ResimRaycastCache_Enabled && bUsingNetworkPhysicsPrediction && bControllerAllowsCache;
		const bool bWriteCache = bCacheEnabled && !bIsResimming;
		// Only usable if this exact frame was cached and its ground bodies still exist; otherwise fall through to a live trace.
		const FSuspensionRaycastCacheFrame* ResimCacheFrame = (bCacheEnabled && bIsResimming)
			? FindSuspensionRaycastCache(CurrentPhysicsFrame) : nullptr;
		const bool bUseResimCache = ResimCacheFrame != nullptr && ModularVehicleSuspensionCache::AreBodiesValid(*ResimCacheFrame);

		if (bUseResimCache)
		{
			// RESIM PATH - recompute spring length from vehicle's current position
			// against the cached ground plane. Skips all physics queries (broad-phase
			// overlap, line trace, shape sweep) but produces correct spring compression
			// for the vehicle's actual resim position each frame.
			FVector Up = ClusterWorldTM.GetUnitAxis(EAxis::Z);

			for (const ModularVehicleSuspension::FRaycastSuspension& Raycast : RaycastSuspensions)
			{
				if (!ResimCacheFrame->Raycasts.IsValidIndex(Raycast.NodeIdx))
				{
					continue;
				}

				const FCachedSuspensionRaycast& Cache = ResimCacheFrame->Raycasts[Raycast.NodeIdx];
				Chaos::FSuspensionBaseInterface* Suspension = Raycast.Suspension;

				float Offset = Suspension->GetMaxSpringLength();
				FVector HitPoint = FVector::ZeroVector;
				FVector GroundHitPoint = FVector::ZeroVector;
				bool bInContact = false;

				if (Cache.bHasHit && GModularVehicleDebugParams.SuspensionRaycastsEnabled)
				{
					// Recompute trace endpoints from vehicle's CURRENT position (cheap transform math)
					Chaos::FSpringTrace OutTrace;
					Suspension->GetWorldTraceEndpoints(DeltaSeconds, ClusterWorldTM, ClusterVelocity, Cache.WheelRadius, OutTrace);

					FVector TraceStart = OutTrace.Start;
					FVector TraceEnd = OutTrace.End;
					FVector TraceDir = (TraceEnd - TraceStart).GetSafeNormal();

					if (bModularVehicle_ResimRaycastCache_ExactReplay && TraceStart == Cache.TraceStart && TraceEnd == Cache.TraceEnd)
					{
						// Same trace as the live frame, so a live trace would return exactly the cached hit. The plane
						// intersection rounds differently, which moves the resim off the result of the live frame.
						Offset = Cache.SpringOffset;
						GroundHitPoint = Cache.GroundHitPosition;
						bInContact = true;
					}
					else
					{
						// Ray-plane intersection: find where the new trace hits the cached ground plane
						float Denom = FVector::DotProduct(TraceDir, Cache.GroundHitNormal);
						if (FMath::Abs(Denom) > SMALL_NUMBER)
						{
							float NewDistance = FVector::DotProduct(Cache.GroundHitPosition - TraceStart, Cache.GroundHitNormal) / Denom;
							if (NewDistance >= 0.f && NewDistance <= (TraceEnd - TraceStart).Size())
							{
								Offset = NewDistance - Cache.WheelRadius;
								bInContact = true;
								GroundHitPoint = TraceStart + TraceDir * NewDistance;
							}
						}
					}

					// Reconstruct HitPoint the same way the normal path does
					if (bInContact)
					{
						if (InputData.PhysicsInputs.TraceType == ETraceType::Spherecast)
						{
							HitPoint = GroundHitPoint;
						}
						else
						{
							HitPoint = GroundHitPoint + Up * Cache.WheelRadius;
						}
					}
				}

				Suspension->SetSpringLength(Offset, Cache.WheelRadius);

				FSuspensionTargetPoint TargetPoint(
					HitPoint,
					Cache.GroundHitNormal,
					Offset,
					bInContact,
					Cache.SurfaceType,
					bInContact ? Cache.HitProxy : nullptr
				);
				Suspension->SetTargetPoint(TargetPoint);

				if (bInContact)
				{
					if (Chaos::FWheelBaseInterface* Wheel = Raycast.Wheel)
					{
						Wheel->SetSurfaceFriction(Cache.SurfaceFriction);
						if (Cache.bHasGroundInteraction)
						{
							Wheel->SetGroundInteraction(Cache.GroundParticle, GroundHitPoint, Cache.GroundHitNormal);
						}
					}
				}
			}
		}
		else
		{
		// NORMAL PATH  - perform raycasts and cache results

		//Collect all rays, find intersecting objects via aabb box of rays.
		const FBox Box = ModularVehicleSuspension::ComputeSuspensionTraces(RaycastSuspensions, DeltaSeconds, ClusterWorldTM, ClusterVelocity);
		FCollisionQueryParams& TraceParams = InputData.PhysicsInputs.TraceParams;
		ECollisionChannel SpringCollisionChannel = InputData.PhysicsInputs.CollisionChannel;
		const FCollisionResponseParams& ResponseParams = InputData.PhysicsInputs.TraceCollisionResponse;
		TraceParams.bIgnoreTouches = true;
		TraceParams.bSkipNarrowPhase = true;
		TraceParams.bTraceComplex = true;
		
		TArray<FConstPhysicsObjectHandle, TInlineAllocator<8>> BlockingPhysicsObjects;
		FReadPhysicsObjectInterface_Internal Interface = FPhysicsObjectInternalInterface::GetRead();
		// A trace stops at the closest shape and a QueryOnly hit gives the wheel no ground, so an object that is only
		// QueryOnly, such as a visual mesh made queryable for surface reads, would hide the ground beneath it.
		const bool bSkipQueryOnlyObjects = bModularVehicle_IgnoreQueryOnlyShapesForSuspension;
		bool bHasOverlap = false;
		if (InWorld && Box.IsValid && !Box.ContainsNaN() && Box.GetSize().Length() > 0)
		{
			FCollisionShape Shape = FCollisionShape::MakeBox(Box.GetExtent());
			// Note: Make sure to query PT explicitly.
			if (bModularVehicle_SuspensionPhysicsObjectOverlap)
			{
				const Chaos::Filter::FQueryFilterData* PrebuiltFilterData = bModularVehicle_SuspensionPrebuiltQueryFilter ? &SuspensionQueryFilterCache.Get(SpringCollisionChannel, TraceParams, ResponseParams) : nullptr;
				TArray<Chaos::Private::FPhysicsObjectOverlap> Overlaps;
				bHasOverlap = Chaos::Private::FGenericPhysicsInterface_Internal::GeomOverlapMultiPhysicsObjects(
					InWorld,
					Shape,
					Box.GetCenter(),
					FQuat::Identity,
					Overlaps,
					SpringCollisionChannel,
					TraceParams,
					ResponseParams,
					FCollisionObjectQueryParams::DefaultObjectQueryParam,
					PrebuiltFilterData);

				for (const Chaos::Private::FPhysicsObjectOverlap& Overlap : Overlaps)
				{
					if (Overlap.bBlockingHit && Overlap.PhysicsObject->GetParticle<EThreadContext::Internal>()
						&& !(bSkipQueryOnlyObjects && ModularVehicleSuspension::HasOnlyQueryOnlyShapes(Interface, Overlap.PhysicsObject)))
					{
						BlockingPhysicsObjects.Add(Overlap.PhysicsObject);
					}
				}
			}
			else
			{
				TArray<FOverlapResult> Overlaps;
				bHasOverlap = Chaos::Private::FGenericPhysicsInterface_Internal::GeomOverlapMulti(
					InWorld,
					Shape,
					Box.GetCenter(),
					FQuat::Identity,
					Overlaps,
					SpringCollisionChannel,
					TraceParams,
					ResponseParams,
					FCollisionObjectQueryParams::DefaultObjectQueryParam);

				for (const FOverlapResult& Overlap : Overlaps)
				{
					if (Overlap.PhysicsObject && Overlap.bBlockingHit && Overlap.PhysicsObject->GetParticle<EThreadContext::Internal>()
						&& !(bSkipQueryOnlyObjects && ModularVehicleSuspension::HasOnlyQueryOnlyShapes(Interface, Overlap.PhysicsObject)))
					{
						BlockingPhysicsObjects.Add(Overlap.PhysicsObject);
					}
				}
			}
		}
		FPhysicsObjectCollisionInterface_Internal CollisionInterface{ Interface };
		
		auto GetMaterialFromInternalFaceIndex_InternalHelper = [](const FPhysicsShape& Shape, const Chaos::FGeometryParticleHandle& PTActor, uint32 InternalFaceIndex)-> Chaos::FChaosPhysicsMaterial*
		{
			const auto& Materials = Shape.GetMaterials();
			if(Materials.Num() > 0 && PTActor.PhysicsProxy())
			{
				Chaos::FPBDRigidsSolver* Solver = PTActor.PhysicsProxy()->GetSolver<Chaos::FPBDRigidsSolver>();

				if(ensure(Solver))
				{
					if(Materials.Num() == 1)
					{
						return Solver->GetSimMaterials().Get(Materials[0].InnerHandle);
					}

					uint8 Index = Shape.GetGeometry()->GetMaterialIndex(InternalFaceIndex);

					if(Materials.IsValidIndex(Index))
					{
						return Solver->GetSimMaterials().Get(Materials[Index].InnerHandle);
					}
				}
			}

			return nullptr;
		};
		
		auto GetUserDataHelper = [](const Chaos::FChaosPhysicsMaterial& Material) -> UPhysicalMaterial*
		{
			void* UserData = Material.UserData;
			return UserData ? FChaosUserData::Get<UPhysicalMaterial>(UserData) : nullptr;
		};

		FSuspensionRaycastCacheFrame* WriteCacheFrame = nullptr;
		if (bWriteCache)
		{
			WriteCacheFrame = &AcquireSuspensionRaycastCache(CurrentPhysicsFrame);
			// Slots are reused; an entry this frame does not write must not keep a body pointer from an earlier frame.
			WriteCacheFrame->Raycasts.Reset();
			WriteCacheFrame->Raycasts.SetNum(ModuleArray.Num());
			WriteCacheFrame->bValid = false;
			WriteCacheFrame->SceneBodyGeneration = ModularVehicleSuspensionCache::SceneBodyGeneration.load(std::memory_order_relaxed);
		}

		const FVector Up = ClusterWorldTM.GetUnitAxis(EAxis::Z);

		for (const ModularVehicleSuspension::FRaycastSuspension& Raycast : RaycastSuspensions)
		{
			const int32 NodeIdx = Raycast.NodeIdx;
			Chaos::FSuspensionBaseInterface* Suspension = Raycast.Suspension;
			Chaos::FWheelBaseInterface* Wheel = Raycast.Wheel;
			const float WheelRadius = Raycast.WheelRadius;
			const FVector& TraceStart = Raycast.Trace.Start;
			const FVector& TraceEnd = Raycast.Trace.End;

			ChaosInterface::FPTLocationHit HitResult = ChaosInterface::FPTLocationHit();
			bool bHasActualHit = false;
			if (InWorld && bHasOverlap && BlockingPhysicsObjects.Num() > 0)
			{
				switch (InputData.PhysicsInputs.TraceType)
				{
					case ETraceType::Spherecast:
						{
							TRACE_CPUPROFILER_EVENT_SCOPE(STAT_VehicleSim_ShapeSweep);
							ChaosInterface::FPTSweepHit SweepResult = ChaosInterface::FPTSweepHit();
							FSweepParameters SweepParams;
							SweepParams.bComputeMTD = false;
							SweepParams.bSweepComplex = TraceParams.bTraceComplex;
							FTransform SphereStart(FQuat::Identity,TraceStart);
							const FPhysicsShapeAdapter SphereShapeAdapter(FQuat::Identity, FCollisionShape::MakeSphere(WheelRadius));
							const bool bHasHit = CollisionInterface.ShapeSweep(BlockingPhysicsObjects, SphereShapeAdapter.GetGeometry(), SphereStart, TraceEnd, SweepParams, SweepResult);
							const bool bIgnoreShape = (bModularVehicle_IgnoreQueryOnlyShapesForSuspension && SweepResult.Shape) ? SweepResult.Shape->GetCollisionData().HasQueryOnlyData() : false;
							bHasActualHit = bHasHit && !bIgnoreShape;
							if (bHasActualHit)
							{
								HitResult.WorldPosition = SweepResult.WorldPosition;
								HitResult.WorldNormal = SweepResult.WorldNormal;
								HitResult.Distance = SweepResult.Distance;
								HitResult.Actor = SweepResult.Actor;
								HitResult.Shape = SweepResult.Shape;
								HitResult.FaceIndex = SweepResult.FaceIndex;
								HitResult.ElementIndex = SweepResult.ElementIndex;
								HitResult.Flags	= SweepResult.Flags;
								HitResult.FaceNormal = SweepResult.FaceNormal;
							}
						}
					break;
					case ETraceType::Raycast:
					default:
						{
							ChaosInterface::FPTRaycastHit RayResult = ChaosInterface::FPTRaycastHit();
							TRACE_CPUPROFILER_EVENT_SCOPE(STAT_VehicleSim_LineTrace);
							bool bHasHit = CollisionInterface.LineTrace(BlockingPhysicsObjects, TraceStart, TraceEnd, TraceParams.bTraceComplex, RayResult);
							if (SuspensionRaycastRefineCallback.IsBound())
							{
								bHasHit = SuspensionRaycastRefineCallback.Execute(Interface, BlockingPhysicsObjects, TraceStart, TraceEnd, TraceParams.bTraceComplex, bHasHit, RayResult);
							}
							const bool bIgnoreShape = (bModularVehicle_IgnoreQueryOnlyShapesForSuspension && RayResult.Shape) ? RayResult.Shape->GetCollisionData().HasQueryOnlyData() : false;
							bHasActualHit = bHasHit && !bIgnoreShape;
							if (bHasActualHit)
							{
								HitResult.WorldPosition = RayResult.WorldPosition;
								HitResult.WorldNormal = RayResult.WorldNormal;
								HitResult.Distance = RayResult.Distance;
								HitResult.Actor = RayResult.Actor;
								HitResult.Shape = RayResult.Shape;
								HitResult.FaceIndex = RayResult.FaceIndex;
								HitResult.ElementIndex = RayResult.ElementIndex;
								HitResult.Flags	= RayResult.Flags;
								HitResult.FaceNormal = RayResult.FaceNormal;
							}
						}
					break;
				}
			}
			
			FConstPhysicsObjectHandle ActualHitObjectHandle = nullptr;
			bool bHasGroundInteraction = false;
			Chaos::FPBDRigidParticleHandle* GroundInteractionParticle = nullptr;
			if (bHasActualHit)
			{
				if (!HitResult.Actor)
				{
					bHasActualHit = false;
				}
				else
				{
					const IPhysicsProxyBase* HitActorProxy = HitResult.Actor->PhysicsProxy();
					for (const FConstPhysicsObjectHandle BlockingObject : BlockingPhysicsObjects)
					{
						if (HitActorProxy == BlockingObject->PhysicsProxy())
						{
							ActualHitObjectHandle = BlockingObject;
							break;
						}
					}
					if (ActualHitObjectHandle == nullptr)
					{
						bHasActualHit = false;
					}
				}
			}

			// Friction and surface type both need this; the helper returns null when the hit has no proxy.
			const FPhysicsMaterial* HitMaterial = (HitResult.Shape && HitResult.Actor && HitResult.FaceIndex >= 0)
				? GetMaterialFromInternalFaceIndex_InternalHelper(*HitResult.Shape, *HitResult.Actor, HitResult.FaceIndex)
				: nullptr;

			float Offset = Suspension->GetMaxSpringLength();
			if (bHasActualHit && GModularVehicleDebugParams.SuspensionRaycastsEnabled)
			{
				Offset = HitResult.Distance - WheelRadius;

				if (Wheel)
				{
					if (GModularVehicleDebugParams.FrictionOverride > 0)
					{
						Wheel->SetSurfaceFriction(GModularVehicleDebugParams.FrictionOverride);
					}
					else
					{
						if (HitMaterial)
						{
							Wheel->SetSurfaceFriction(HitMaterial->Friction);
						}
					}


					IPhysicsProxyBase* HitProxy = nullptr;
					if (InWorld)
					{
						HitProxy = Chaos::FPhysicsObjectInterface::GetProxy({ &ActualHitObjectHandle, 1 });

						if (HitProxy && HitProxy->GetType() == EPhysicsProxyType::SingleParticleProxy)
						{
							if (FSingleParticlePhysicsProxy* ParticleProxy = static_cast<FSingleParticlePhysicsProxy*>(HitProxy))
							{
								Chaos::FPBDRigidParticleHandle* GroundParticle = HitResult.Actor->CastToRigidParticle();
								Wheel->SetGroundInteraction(GroundParticle, HitResult.WorldPosition, HitResult.WorldNormal);
								bHasGroundInteraction = true;
								GroundInteractionParticle = GroundParticle;
							}
						}
					}

				}

#if CHAOS_DEBUG_DRAW
				if (GModularVehicleDebugParams.ShowSuspensionRaycasts)
				{
					Chaos::FDebugDrawQueue::GetInstance().DrawDebugSphere(HitResult.WorldPosition, 3, 16, FColor::Red, false, -1.f, 0, 10.f);
				}

				if (Wheel)
				{
					if (GModularVehicleDebugParams.ShowWheelData)
					{
						FString TextOut = FString::Format(TEXT("{0}"), { Wheel->GetForceIntoSurface() });
						FColor Col = FColor::White;
						if (InWorld)
						{
							if (InWorld->GetNetMode() == ENetMode::NM_Client)
							{
								Col = FColor::Blue;
							}
							else
							{
								Col = FColor::Red;
							}
						}
						Chaos::FDebugDrawQueue::GetInstance().DrawDebugString(HitResult.WorldNormal + FVec3(0, 50, 50), TextOut, nullptr, Col, -1.f, true, 1.0f);
					}
				}

#endif
			}

#if CHAOS_DEBUG_DRAW
			if (GModularVehicleDebugParams.ShowSuspensionRaycasts)
			{
				FColor DrawColor = FColor::Green;
				DrawColor = (bHasActualHit) ? FColor::Red : FColor::Green;
				Chaos::FDebugDrawQueue::GetInstance().DrawDebugLine(TraceStart, TraceEnd, DrawColor, false, -1.f, 0, 2.f);
				Chaos::FDebugDrawQueue::GetInstance().DrawDebugSphere(TraceStart, 3, 16, FColor::White, false, -1.f, 0, 10.f);
				Chaos::FDebugDrawQueue::GetInstance().DrawDebugSphere(HitResult.WorldPosition, 1, 16, FColor::Red, false, -1.f, 0, 10.f);
				FString TextOut = FString::Format(TEXT("{0}"), { HitResult.Distance });

				FColor Col = FColor::White;
				if (InWorld)
				{
					if (InWorld->GetNetMode() == ENetMode::NM_Client)
					{
						Col = FColor::Blue;
					}
					else
					{
						Col = FColor::Red;
					}
				}
				Chaos::FDebugDrawQueue::GetInstance().DrawDebugString(HitResult.WorldPosition + FVector(0, 50, 50), TextOut, nullptr, Col, -1.f, true, 1.0f);
			}

			if (GModularVehicleDebugParams.ShowRaycastMaterial)
			{
				if (HitMaterial)
				{
					if (UPhysicalMaterial* GTMaterial = GetUserDataHelper(*HitMaterial))
					{
						FDebugDrawQueue::GetInstance().DrawDebugString(HitResult.WorldPosition, GTMaterial->GetName(), nullptr, FColor::White, -1.f, true, 1.0f);
					}
				}
			}

			if (GModularVehicleDebugParams.ShowWheelCollisionNormal)
			{
				FVector Pt = HitResult.WorldPosition;
				FDebugDrawQueue::GetInstance().DrawDebugLine(Pt, Pt + HitResult.WorldNormal * 20.0f, FColor::Yellow, false, 1.0f, 0, 1.0f);
				FDebugDrawQueue::GetInstance().DrawDebugSphere(Pt, 5.0f, 4, FColor::White, false, 1.0f, 0, 1.0f);
			}

#endif
			Suspension->SetSpringLength(Offset, WheelRadius);

			FVector HitPoint;
			float HitDistance = Offset;
			if (InputData.PhysicsInputs.TraceType == ETraceType::Spherecast)
			{
				HitPoint = HitResult.WorldPosition;
			}
			else
			{
				HitPoint = HitResult.WorldPosition + Up * WheelRadius;
			}
			
			IPhysicsProxyBase* const TargetHitProxy = bHasActualHit && HitResult.Actor ? HitResult.Actor->PhysicsProxy() : nullptr;

			TEnumAsByte<EPhysicalSurface> SurfaceType = EPhysicalSurface::SurfaceType_Default;
			if (HitMaterial)
			{
				if (UPhysicalMaterial* GTMaterial = GetUserDataHelper(*HitMaterial))
				{
					SurfaceType = GTMaterial->SurfaceType;
				}
			}
			
			FSuspensionTargetPoint TargetPoint(
				HitPoint
				, HitResult.WorldNormal
				, HitDistance
				, bHasActualHit
				, SurfaceType
				, TargetHitProxy
			);

			Suspension->SetTargetPoint(TargetPoint);

			// Cache ground-plane data for resim replay. We store the raw
			// ground hit (before wheel-radius offset) so the resim path can
			// recompute spring length from the vehicle's actual position via
			// ray-plane intersection.
			if (WriteCacheFrame != nullptr)
			{
				FCachedSuspensionRaycast& Cache = WriteCacheFrame->Raycasts[NodeIdx];
				Cache.bHasHit = bHasActualHit;
				Cache.WheelRadius = WheelRadius;
				Cache.GroundHitPosition = HitResult.WorldPosition;
				Cache.GroundHitNormal = HitResult.WorldNormal;
				Cache.SurfaceType = SurfaceType;
				Cache.bHasGroundInteraction = bHasGroundInteraction;
				Cache.GroundParticle = GroundInteractionParticle;
				Cache.HitProxy = TargetHitProxy;
				Cache.TraceStart = TraceStart;
				Cache.TraceEnd = TraceEnd;
				Cache.SpringOffset = Offset;

				if (bHasActualHit && Suspension->GetWheelSimTreeIndex() != Chaos::ISimulationModuleBase::INVALID_IDX)
				{
					if (Wheel)
					{
						Cache.SurfaceFriction = Wheel->GetSurfaceFriction();
					}
				}
				else
				{
					Cache.SurfaceFriction = 1.f;
				}
			}

		}

		if (WriteCacheFrame != nullptr)
		{
			WriteCacheFrame->bValid = true;
		}

		} // end else (normal path)

	}
}

void FModularVehicleSimulation::ApplyDeferredForces(IPhysicsProxyBase* Proxy)
{
	using namespace Chaos;

	Chaos::EnsureIsInPhysicsThreadContext();

	if (SimModuleTree && Proxy)
	{

		SimModuleTree->AccessDeferredForces().Apply(RootParticle);
		
	}
}

void FModularVehicleSimulation::FillOutputState(FModularVehicleAsyncOutput& Output)
{
	QUICK_SCOPE_CYCLE_COUNTER(Stat_FModularVehicleSimulation_FillOutputState);

	Output.VehicleSimOutput.NewlyCreatedModuleGuids = NewlyCreatedModuleGuids;
	NewlyCreatedModuleGuids.Empty();

	if (OutputLayoutId == 0 || OutputLayoutRevision != SimTreeRevision)
	{
		OutputLayoutId = ModularVehicleOutputReuse::NextLayoutId.fetch_add(1, std::memory_order_relaxed) + 1;
		OutputLayoutRevision = SimTreeRevision;
	}
	const bool bReuse = bModularVehicle_OutputData_Reuse && ReusableOutputLayoutId == OutputLayoutId;
	int32 ReuseIndex = 0;

	if (Chaos::FSimModuleTree* SimTree = GetSimComponentTree().Get())
	{
		for (int I = 0; I < SimTree->GetNumNodes(); I++)
		{
			if (SimTree->GetSimModule(I))
			{
				Chaos::FSimOutputData* OutData = nullptr;
				if (bReuse && ReusableOutputNodes.IsValidIndex(ReuseIndex) && ReusableOutputNodes[ReuseIndex] == I)
				{
					Chaos::FSimOutputData* Reusable = ReusableOutputData[ReuseIndex];
					ReusableOutputData[ReuseIndex] = nullptr;
					++ReuseIndex;
					if (Reusable->SupportsReuse())
					{
						OutData = Reusable;
					}
					else
					{
						delete Reusable;
					}
				}
				if (OutData == nullptr)
				{
					OutData = SimTree->AccessSimModule(I)->GenerateOutputData();
				}
				if (OutData)
				{
					OutData->FillOutputState(SimTree->GetSimModule(I));
					Output.VehicleSimOutput.SimTreeOutputData.Add(OutData);
					Output.VehicleSimOutput.SimTreeOutputNodes.Add(I);
				}
			}
		}
	}
	Output.VehicleSimOutput.OutputLayoutId = OutputLayoutId;

	DeleteReusableOutputData();
}

void FModularVehicleSimulation::SetReusableOutput(TUniquePtr<FModularVehicleAsyncOutput>&& InOutput)
{
	FPhysicsVehicleOutput& SimOutput = InOutput->VehicleSimOutput;

	// A resim step fills no data, so keep the objects from the last step that did.
	if (SimOutput.SimTreeOutputData.Num() > 0)
	{
		DeleteReusableOutputData();
		Swap(ReusableOutputData, SimOutput.SimTreeOutputData);
		Swap(ReusableOutputNodes, SimOutput.SimTreeOutputNodes);
		ReusableOutputLayoutId = SimOutput.OutputLayoutId;
	}
	SimOutput.OutputLayoutId = 0;
	SimOutput.NewlyCreatedModuleGuids.Reset();
	InOutput->bValid = false;
	InOutput->Vehicle = nullptr;
	ReusableOutput = MoveTemp(InOutput);
}

void FModularVehicleSimulation::DeleteReusableOutputData()
{
	for (Chaos::FSimOutputData* Data : ReusableOutputData)
	{
		delete Data;
	}
	ReusableOutputData.Reset();
	ReusableOutputNodes.Reset();
	ReusableOutputLayoutId = 0;
}


void FModularVehicleSimulation::AppendTreeUpdates(Chaos::FSimTreeUpdates* InNextTreeUpdatesInternal)
{
	Chaos::EnsureIsInGameThreadContext();

	if (InNextTreeUpdatesInternal == nullptr)
	{
		return;
	}

	UE::TWriteScopeLock PendingLock(PendingTreeUpdatesLock);
	NextTreeUpdatesInternal.Add(*InNextTreeUpdatesInternal);
}

void FModularVehicleSimulation::ActionTreeUpdates()
{
	Chaos::EnsureIsInPhysicsThreadContext();

	TArray<Chaos::FSimTreeUpdates> PendingTreeUpdates;
	{
		UE::TWriteScopeLock PendingLock(PendingTreeUpdatesLock);
		PendingTreeUpdates = MoveTemp(NextTreeUpdatesInternal);
	}

	if (PendingTreeUpdates.IsEmpty())
	{
		return;
	}

	// Write, not read: this resizes the tree, and the game thread walks it under this lock (RebindPhysicsRoot,
	// RemoveComponentFromSimulationImpl).
	UE::TWriteScopeLock InputConfigLock(TreeConfigurationLock);

	bool bSimModulesUpdated = false;
	if (SimModuleTree.IsValid())
	{
		for (Chaos::FSimTreeUpdates& TreeUpdate : PendingTreeUpdates)
		{
			SimModuleTree->AppendTreeUpdates(TreeUpdate);
			FModularVehicleBuilder::FixupTreeLinks(SimModuleTree);

			// NewlyCreatedModuleGuids will be passed back to GT to inform that these now exist
			for (const Chaos::FPendingModuleAdds& ModuleAdd : TreeUpdate.GetNewModules())
			{
				if (ModuleAdd.NewSimModule)
				{
					bSimModulesUpdated = true;
					bReplicationStructureDirty = true;
					NewlyCreatedModuleGuids.Add(Chaos::FCreatedModule(
						ModuleAdd.NewSimModule->GetSimType(),
						ModuleAdd.NewSimModule->GetGuid(),
						ModuleAdd.NewSimModule->GetTreeIndex()));
				}
			}

			if (TreeUpdate.GetDeletedModules().Num() > 0)
			{
				bSimModulesUpdated = true;
			}
		}
		++SimTreeRevision;

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
		if (bModularVehicle_DumpModuleTreeStructure_Enabled)
		{
			UE_LOGF(LogModularVehicleSim, Warning, "SimTreeModules:");
			for (int I = 0; I < SimModuleTree->GetNumNodes(); I++)
			{
				if (Chaos::ISimulationModuleBase* Module = SimModuleTree->GetNode(I).SimModule)
				{
					FString String;
					Module->GetDebugString(String);
					UE_LOGF(LogModularVehicleSim, Warning, "..%ls", *String);
				}
			}
		}
#endif // !(UE_BUILD_SHIPPING || UE_BUILD_TEST)

	}

	if (bSimModulesUpdated)
	{
		// Module tree changed  - cached suspension raycasts are no longer valid
		InvalidateSuspensionRaycastCache();
	}
}

void FModularVehicleSimulation::GenerateReplicationStructure(FNetworkModularVehicleStates& State)
{
	// The states live in the physics thread history, which RecordData writes every step.
	Chaos::EnsureIsInPhysicsThreadContext();

	// ensure tree resizing from ActionTreeUpdates doesn't run at the same time as this
	UE::TReadScopeLock InputConfigLock(TreeConfigurationLock);

	State.ModuleData.Empty();
	if (SimModuleTree.IsValid())
	{
		SimModuleTree->GenerateReplicationStructure(State.ModuleData);
	}
}

