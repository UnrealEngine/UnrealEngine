// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/AssetUserData.h"
#include "Physics/Experimental/AsyncPhysicsStateProcessorInterface.h"
#include "PhysicsEngine/PhysicsBodyInstanceOwnerInterface.h"
#include "PhysicsEngine/BodyInstance.h"
#include "AI/Navigation/NavigationElement.h"
#include "FastGeoComponentCluster.h"
#include "FastGeoHLOD.h"
#include "UObject/ObjectPtr.h"

#if WITH_EDITOR
#include "UObject/ObjectSaveContext.h"
#endif // WITH_EDITOR

#include "FastGeoContainer.generated.h"

class UWorld;
class ULevel;
class URuntimeVirtualTexture;
class UStaticMesh;
class UMaterialInterface;
class UNavigationSystemBase;
class FFastGeoComponent;
class FFastGeoComponentCluster;
class FChaosUserDefinedEntity;
class AFastGeoSurrogateActor;

struct FFastGeoComponentClusterPendingState
{
	struct FRenderState
	{
		FRenderState()
		{
			Reset();
		}

		void Reset()
		{
			ComponentsToProcess.Reset();
			NumToProcess = 0;
			NumProcessed = 0;
			TotalNumProcessed = 0;
		}

		bool IsCompleted() const
		{
			return TotalNumProcessed >= ComponentsToProcess.Num();
		}

		TArray<FFastGeoComponent*> ComponentsToProcess;

		int32 NumToProcess;
		int32 NumProcessed;
		int32 TotalNumProcessed;
	};

	FRenderState RenderState;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	FRenderState PrecachePSOState;
#endif

	struct FPhysicsState
	{
		FPhysicsState()
		{
			Reset();
		}

		void Reset()
		{
			ComponentsToProcess = nullptr;
			TotalNumProcessed = 0;
		}

		bool IsCompleted() const
		{
			return !ComponentsToProcess || (TotalNumProcessed >= ComponentsToProcess->Num());
		}

		TArray<FFastGeoComponent*>* ComponentsToProcess;
		std::atomic<int32> TotalNumProcessed;
	} PhysicsState;

	bool bIsInBlockingWait;
	
	FFastGeoComponentClusterPendingState()
	{
		Reset();
	}

	void Reset()
	{
		RenderState.Reset();
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
		PrecachePSOState.Reset();
#endif
		PhysicsState.Reset();
		bIsInBlockingWait = false;
	}

	bool HasAnyPendingState() const
	{ 
		bool bHasAnyPendingState = !RenderState.IsCompleted() || !PhysicsState.IsCompleted();
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
		bHasAnyPendingState |= !PrecachePSOState.IsCompleted();
#endif
		return bHasAnyPendingState;
	}
};

UCLASS(Within = Level)
class FASTGEOSTREAMING_API UFastGeoContainer : public UAssetUserData, public IAsyncPhysicsStateProcessor, public IPhysicsBodyInstanceOwnerResolver
{
	GENERATED_BODY()

public:

	/**
	 * Creates a transient FastGeoContainer for a specific world (used for runtime).
	 */
	static UFastGeoContainer* CreateTransient(UWorld* InWorld);

	/**
	 * Destroys a transient FastGeoContainer.
	 */
	static void DestroyTransient(UFastGeoContainer* InFastGeo);

	void Register();
	void Unregister();
	bool IsRegistering() const;
	bool IsRegistered() const;
	bool IsUnregistering() const;
	bool IsUnregistered() const;
	bool IsFullyRegistered() const;
	bool IsFullyUnregistered() const;
	void Tick(bool bWaitForCompletion = false);
	bool HasAnyPendingTasks() const;
	bool HasAnyPendingCreateTasks() const;
	bool HasAnyPendingDestroyTasks() const;
	void PrecachePSOs();
	UWorld* GetWorld() const;
	ULevel* GetLevel() const;
	FFastGeoComponentCluster* GetComponentCluster(uint32 InComponentClusterTypeID, int32 InComponentClusterIndex);

	TArray<IPrimitiveComponent*> GetPrimitiveComponents() const;
	TArray<IStaticMeshComponent*> GetStaticMeshComponents() const;

	//~ Begin UObject Interface
	virtual void BeginDestroy() override;
	virtual bool IsReadyForFinishDestroy() override;
	virtual void Serialize(FArchive& Ar) override;
#if WITH_EDITOR
	virtual void PreSave(FObjectPreSaveContext ObjectSaveContext) override;
#endif
	//~ End UObject Interface

	//~Begin IPhysicsBodyInstanceOwnerResolver
	virtual IPhysicsBodyInstanceOwner* ResolvePhysicsBodyInstanceOwner(Chaos::FConstPhysicsObjectHandle PhysicsObject) override;
	//~End IPhysicsBodyInstanceOwnerResolver

	bool IsUsingSurrogateComponents() const;
	AFastGeoSurrogateActor* GetSurrogateActor() const;

	void OnCreated(bool bCollectReferences = true);
	void AddComponentCluster(FFastGeoComponentCluster* ComponentCluster);

	void InitializeDynamicProperties(bool bInitForPlay = false);

	void OnPrecachePSOsBegin_GameThread() {}
	void OnPrecachePSOsEnd_GameThread() {}
	void OnCreateRenderStateBegin_GameThread();
	void OnDestroyRenderStateBegin_GameThread();
	void OnCreateRenderStateEnd_GameThread();
	void OnDestroyRenderStateEnd_GameThread();
	void OnPrecachePSOs_Concurrent();
	void OnCreateRenderState_Concurrent();
	void OnDestroyRenderState_Concurrent();

	void OnCreatePhysicsStateBegin_GameThread();
	void OnDestroyPhysicsStateBegin_GameThread();

	//~ Begin IAsyncPhysicsStateProcessor
	virtual bool AllowsAsyncPhysicsStateCreation() const override final;
	virtual bool AllowsAsyncPhysicsStateDestruction() const override final;
	virtual bool IsAsyncPhysicsStateCreated() const override final;
	virtual UObject* GetAsyncPhysicsStateObject() const override final;
	virtual void OnAsyncCreatePhysicsStateBegin_GameThread(TSet<UObject*>& OutRootedObjects) override;
	virtual bool OnAsyncCreatePhysicsState(const UE::FTimeout& Timeout) override;
	virtual void OnAsyncCreatePhysicsStateEnd_GameThread() override;
	virtual void OnAsyncDestroyPhysicsStateBegin_GameThread(TSet<UObject*>& OutRootedObjects) override;
	virtual bool OnAsyncDestroyPhysicsState(const UE::FTimeout& Timeout) override;
	virtual void OnAsyncDestroyPhysicsStateEnd_GameThread() override;
	virtual void CollectBodySetupsWithPhysicsMeshesToCreate(TSet<UBodySetup*>& OutBodySetups) const override;
	//~ End IAsyncPhysicsStateProcessor

	template <typename TComponentCluster = const FFastGeoComponentCluster, typename TFunc>
	void ForEachComponentCluster(TFunc&& InFunc) const
	{
		ForEachComponentCluster<const UFastGeoContainer, const TComponentCluster, TFunc>(this, Forward<TFunc>(InFunc));
	}

	template <typename TComponentCluster = FFastGeoComponentCluster, typename TFunc>
	void ForEachComponentCluster(TFunc&& InFunc)
	{
		ForEachComponentCluster<UFastGeoContainer, TComponentCluster, TFunc>(this, Forward<TFunc>(InFunc));
	}

	template <typename TComponentCluster = const FFastGeoComponentCluster, typename TFunc>
	bool ForEachComponentClusterBreakable(TFunc&& InFunc) const
	{
		return ForEachComponentClusterBreakable<const UFastGeoContainer, const TComponentCluster, TFunc>(this, Forward<TFunc>(InFunc));
	}

	template <typename TComponentCluster = FFastGeoComponentCluster, typename TFunc>
	bool ForEachComponentClusterBreakable(TFunc&& InFunc)
	{
		return ForEachComponentClusterBreakable<UFastGeoContainer, TComponentCluster, TFunc>(this, Forward<TFunc>(InFunc));
	}

	DECLARE_MULTICAST_DELEGATE(FOnUnregistered);
	FOnUnregistered& GetOnUnregistered() { return OnUnregistered; }

protected:

	FFastGeoComponentClusterPendingState PendingCreate;
	FFastGeoComponentClusterPendingState PendingDestroy;

private:

	void StartCreatePhysicsStateWork();
	void StartDestroyPhysicsStateWork();
	void TickPhysicsWork(bool bWaitForCompletion);

	void StartPrecachePSOWork();
	void StartCreateRenderStateWork();
	void StartDestroyRenderStateWork();
	void TickRenderWork(bool bWaitForCompletion);
	void TickRenderWork_Sync(bool bWaitForCompletion);
	bool TickPrecachePSO_Sync(const UE::FTimeout& Timeout);
	bool TickCreateRenderState_Sync(const UE::FTimeout& Timeout);
	bool TickDestroyRenderState_Sync(const UE::FTimeout& Timeout);
	bool IsPrecachePSOCompleted() const;
	bool IsCreateRenderStateCompleted() const;
	bool IsDestroyRenderStateCompleted() const;

	void CollectAssetReferences();
	void SerializeComponentClusters(FArchive& Ar);
	void RegisterToNavigationSystem();
	void UnregisterFromNavigationSystem();
	void OnNavigationInitDone(const UNavigationSystemBase& NavSys);
	void RegisterBodyInstances();
	void UnregisterBodyInstances();
	void OnRegisterCompleted();
	void OnUnregisterCompleted();
	void ApplyRegistrationTargetState();
	void StartRegisterTransition();
	void StartUnregisterTransition();

	template <typename ThisType, typename TComponentCluster, typename TFunc>
	static void ForEachComponentCluster(ThisType* Self, TFunc&& InFunc)
	{
		auto ForEachArray = [&InFunc](auto& InArray)
		{
			typedef typename TDecay<decltype(InArray)>::Type ArrayType;
			using TArrayComponentCluster = typename ArrayType::ElementType;

			if constexpr (std::is_same<TComponentCluster, FFastGeoComponentCluster>::value)
			{
				for (auto& ComponentCluster : InArray)
				{
					InFunc(ComponentCluster);
				}
			}
			else if (TArrayComponentCluster::Type.IsA(TComponentCluster::Type))
			{
				for (auto& ComponentCluster : InArray)
				{
					checkSlow(ComponentCluster.template IsA<TComponentCluster>());
					Forward<TFunc>(InFunc)(*StaticCast<TComponentCluster*>(&ComponentCluster));
				}
			}
		};

		ForEachArray(Self->ComponentClusters);
		ForEachArray(Self->HLODs);
	}

	template <typename ThisType, typename TComponentCluster, typename TFunc>
	static bool ForEachComponentClusterBreakable(ThisType* Self, TFunc&& InFunc)
	{
		auto ForEachArray = [&InFunc](auto& InArray) -> bool
		{
			typedef typename TDecay<decltype(InArray)>::Type ArrayType;
			using TArrayComponentCluster = typename ArrayType::ElementType;

			if constexpr (std::is_same<TComponentCluster, FFastGeoComponentCluster>::value)
			{
				for (auto& ComponentCluster : InArray)
				{
					if (!InFunc(ComponentCluster))
					{
						return false;
					}
				}
			}
			else if (TArrayComponentCluster::Type.IsA(TComponentCluster::Type))
			{
				for (auto& ComponentCluster : InArray)
				{
					checkSlow(ComponentCluster.template IsA<TComponentCluster>());
					if (!Forward<TFunc>(InFunc)(*StaticCast<TComponentCluster*>(&ComponentCluster)))
					{
						return false;
					}
				}
			}

			return true;
		};

		return ForEachArray(Self->ComponentClusters) &&
			ForEachArray(Self->HLODs);
	}

	// UFastGeoContainer's physics state
	enum class EPhysicsState : uint8
	{
		None,
		Creating,
		Created,
		Destroying
	};
	EPhysicsState PhysicsState = EPhysicsState::None;

	// UFastGeoContainer's registration state
	enum class ERegistrationState : uint8
	{
		Unregistered,
		Registering,
		Registered,
		Unregistering
	};
	ERegistrationState RegistrationState = ERegistrationState::Unregistered;

	// UFastGeoContainer's registration target state
	enum class ERegistrationTargetState : uint8
	{
		Registered,
		Unregistered
	};
	ERegistrationTargetState RegistrationTargetState = ERegistrationTargetState::Unregistered;

	// Persistent data
	TArray<FFastGeoComponentCluster> ComponentClusters;
	TArray<FFastGeoHLOD> HLODs;

	UPROPERTY()
	TArray<TObjectPtr<UObject>> Assets;

	UPROPERTY()
	TObjectPtr<AFastGeoSurrogateActor> SurrogateActor;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	bool bPrecachedPSOs = false;
#endif

	// Transient data
	TArray<IPrimitiveComponent*> PrimitiveComponents;
	TArray<IStaticMeshComponent*> StaticMeshComponents;
	TArray<FFastGeoComponent*> CollisionComponents;
	TArray<FNavigationElementHandle> NavigationElementHandles;

	bool bIsBeingAsyncDestroyed = false;
	int32 RegistrationEpoch = 0;

	FRenderCommandFence DestroyFence;

	FOnUnregistered OnUnregistered;

	friend class UFastGeoWorldPartitionRuntimeCellTransformer;
	friend class FFastGeoGatherFastGeoContainerAssetRefsArchive;
	friend struct FFastGeoRegisteredComponent;
	friend class UFastGeoWorldSubsystem;
};