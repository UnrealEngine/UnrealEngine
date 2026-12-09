// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGComponentBase.h"
#include "PCGData.h"
#include "PCGManagedResource.h"
#include "PCGParamData.h"
#include "Data/PCGBasePointData.h"

#include "Components/BoxComponent.h"
#include "GameFramework/Actor.h"

#if WITH_EDITOR
#include "Tests/PCGTestsCommon.h"

#include "Engine/EngineBaseTypes.h"
#include "Misc/AutomationTest.h"

#include <initializer_list>
#endif // WITH_EDITOR

class UInstancedStaticMeshComponent;
class UPCGGraph;
class UPCGSubsystem;
class UWorld;

/** Shared by the PCG actor-component tests: the automation tests of this module and the low-level tests of PCGTests. */
namespace PCGComponentTestCommon
{
	/** World-less actor with a static box root. Never registered, so the bounds the actor reports are computed by hand. */
	inline AActor* CreateActorWithBoxBounds(const FVector& InExtent)
	{
		AActor* Actor = NewObject<AActor>();

		UBoxComponent* Box = NewObject<UBoxComponent>(Actor);
		Box->SetBoxExtent(InExtent);
		Actor->AddOwnedComponent(Box);
		Actor->SetRootComponent(Box);
		Box->UpdateBounds();

		return Actor;
	}

	// Requests, as any caller of the execution source would issue them.

	inline FPCGTaskId Generate(UPCGComponentBase* InComponent, bool bForce = false)
	{
		IPCGGraphExecutionState::FGenerateParams Params;
		Params.bEvenIfAlreadyGenerated = bForce;
		return InComponent->GetExecutionState().Generate(Params);
	}

	inline FPCGTaskId Cleanup(UPCGComponentBase* InComponent, bool bReleaseManagedResources = true, bool bImmediate = false)
	{
		IPCGGraphExecutionState::FCleanupParams Params;
		Params.bReleaseManagedResources = bReleaseManagedResources;
		Params.bImmediate = bImmediate;
		return InComponent->GetExecutionState().Cleanup(Params);
	}

	// Readback.

	inline int32 CountManagedResources(const UPCGComponentBase* InComponent)
	{
		int32 Count = 0;
		InComponent->ForEachConstManagedResource([&Count](const UPCGManagedResource*) { ++Count; });
		return Count;
	}

	template <typename T>
	T* FindManagedResource(UPCGComponentBase* InComponent)
	{
		T* Found = nullptr;
		InComponent->ForEachManagedResource([&Found](UPCGManagedResource* Resource)
		{
			if (!Found)
			{
				Found = Cast<T>(Resource);
			}
		});

		return Found;
	}

	/** The single retained output, null when there is none or more than one. */
	inline const UPCGData* GetRetainedOutput(const UPCGComponentBase* InComponent)
	{
		const FPCGDataCollection& Output = InComponent->GetGeneratedGraphOutput();
		return Output.TaggedData.Num() == 1 ? Output.TaggedData[0].Data.Get() : nullptr;
	}

	/** Points across the retained output. */
	inline int32 CountOutputPoints(const UPCGComponentBase* InComponent)
	{
		int32 Count = 0;
		for (const FPCGTaggedData& TaggedData : InComponent->GetGeneratedGraphOutput().TaggedData)
		{
			if (const UPCGBasePointData* PointData = Cast<UPCGBasePointData>(TaggedData.Data))
			{
				Count += PointData->GetNumPoints();
			}
		}

		return Count;
	}

	/** One output item as the executor hands it to the component. Transient outer unless DataOuter is given. */
	inline FPCGTaggedData MakeOutputData(UObject* InDataOuter = nullptr, bool bIsUsedMultipleTimes = false)
	{
		FPCGTaggedData TaggedData;
		TaggedData.Data = InDataOuter ? NewObject<UPCGParamData>(InDataOuter) : NewObject<UPCGParamData>();
		TaggedData.Pin = PCGPinConstants::DefaultOutputLabel;
		TaggedData.bIsUsedMultipleTimes = bIsUsedMultipleTimes;
		return TaggedData;
	}

	/** World-less actor with a static box root, hosting the PCG components created on it. */
	struct FActorHarness
	{
		inline static const FVector DefaultBoundsExtent = FVector(100.0);

		explicit FActorHarness(const FVector& InExtent = DefaultBoundsExtent)
			: Actor(CreateActorWithBoxBounds(InExtent))
		{
		}

		template <typename ComponentType>
		ComponentType* AddComponent()
		{
			ComponentType* Component = NewObject<ComponentType>(Actor);
			Actor->AddOwnedComponent(Component);
			return Component;
		}

		AActor* Actor = nullptr;
	};

#if WITH_EDITOR
	/** Graph producing one point per transform. */
	UPCGGraph* MakePointsGraph(TConstArrayView<FTransform> InTransforms);

	/** Graph producing NumPoints points along X, 100 units apart, starting at the origin. */
	UPCGGraph* MakePointsGraph(int32 InNumPoints);

	/** Graph spawning one cube instance on a point at the origin, so that a managed component lands on the owner actor. */
	UPCGGraph* MakeMeshGraph();

	/** The instanced static mesh component the cube graph spawned on the owner actor, null when there is none. */
	UInstancedStaticMeshComponent* FindSpawnedMeshComponent(UPCGComponentBase* InComponent);

	/**
	 * Isolated world with a real PCG subsystem, actors with static box bounds and the PCG components registered on them, torn down together.
	 * The world is never handed to the editor as its edited world; the tests drive the subsystem themselves.
	 */
	struct FWorldHarness
	{
		static constexpr float TickDeltaSeconds = 1.0f / 60.0f;
		static constexpr int32 MaxTicks = 10000;
		inline static const FVector DefaultBoundsExtent = FVector(500.0);

		explicit FWorldHarness(EWorldType::Type InWorldType = EWorldType::Editor);
		~FWorldHarness();

		/** Actor with a static box root, so that the components registered on it have bounds. */
		AActor* SpawnActor(TConstArrayView<FName> InTags = {}, const FVector& InExtent = DefaultBoundsExtent);

		/**
		 * Registered component, tracked for idleness. A component added in the Blueprint editor comes from the simple construction script and
		 * the engine snapshots the properties of those only, so reconstruction tests create it that way.
		 */
		template <typename ComponentType>
		ComponentType* AddComponent(AActor* InActor, FName InName = NAME_None, bool bCreatedByConstructionScript = false)
		{
			ComponentType* Component = NewObject<ComponentType>(InActor, InName, RF_Transient);
			RegisterComponent(Component, bCreatedByConstructionScript);
			return Component;
		}

		/** Assigns the graph and absorbs the refresh the assignment schedules, so that the case starts idle. */
		void AssignGraph(UPCGComponentBase* InComponent, UPCGGraph* InGraph);

		bool IsIdle() const;

		/** Drives the subsystem, and the core ticker carrying the executor's deferred game-thread work, until nothing is left. */
		bool TickUntilIdle();

		UWorld* World = nullptr;
		UPCGSubsystem* Subsystem = nullptr;
		TArray<UPCGComponentBase*> Components;
		TArray<EPCGGenerationStatus> GenerationStatuses;

	private:
		void RegisterComponent(UPCGComponentBase* InComponent, bool bCreatedByConstructionScript);

		FDelegateHandle GenerationDoneHandle;
	};

	/** The components under test must stay quiet; a case expecting a warning registers it. */
	class FComponentAutomationTest : public FPCGTestBaseClass
	{
	public:
		using FPCGTestBaseClass::FPCGTestBaseClass;

		virtual bool ElevateLogWarningsToErrors() override { return true; }

	protected:
		bool TestGenerationStatuses(const TCHAR* What, TConstArrayView<EPCGGenerationStatus> InActual, std::initializer_list<EPCGGenerationStatus> InExpected);
	};
#endif // WITH_EDITOR
}
