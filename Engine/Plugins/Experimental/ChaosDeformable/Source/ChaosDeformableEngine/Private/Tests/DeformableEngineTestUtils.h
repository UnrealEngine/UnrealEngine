// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/CollectionClothSimPatternFacade.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "ChaosDeformable/DeformableSimulationProxy.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"
#include "ClothingSystemRuntimeTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Chaos::Deformable::Private::EngineTestUtils
{
	constexpr float DeltaTime = 1.f / 30.f;
	constexpr int32 GridSize = 4;
	constexpr float GridSpacing = 10.f;
	constexpr int32 NumParticles = GridSize * GridSize;
	// Large enough to never limit a falling particle while still marking every particle dynamic
	constexpr float UnlimitedMaxDistance = 1.e6f;

	/** Set a console variable for the scope, restoring its previous value afterwards. */
	class FScopedCVar
	{
	public:
		FScopedCVar(const TCHAR* Name, const TCHAR* Value)
			: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
		{
			if (Variable)
			{
				PreviousValue = Variable->GetString();
				Variable->Set(Value, ECVF_SetByCode);
			}
		}

		~FScopedCVar()
		{
			if (Variable)
			{
				Variable->Set(*PreviousValue, ECVF_SetByCode);
			}
		}

		FScopedCVar(const FScopedCVar&) = delete;
		FScopedCVar& operator=(const FScopedCVar&) = delete;

	private:
		IConsoleVariable* Variable = nullptr;
		FString PreviousValue;
	};

	/** Square cloth grid layout. */
	struct FClothGridParams
	{
		int32 NumPerSide = GridSize;
		float Spacing = GridSpacing;
		FVector3f Origin = FVector3f::ZeroVector;
		// Adds dynamic uniform mass simulation properties, otherwise the cloth only carries geometry
		bool bDynamic = true;
		// Copies the sim mesh to the render mesh, without it the cloth asset has no render data to bound the merged LOD count
		bool bWithRenderMesh = true;
	};

	/** Start position of a grid particle, in the order MakeClothGrid creates them. */
	inline FVector3f GetGridStartPosition(int32 Index, const FClothGridParams& Params = FClothGridParams())
	{
		return Params.Origin + FVector3f((float)(Index % Params.NumPerSide) * Params.Spacing, (float)(Index / Params.NumPerSide) * Params.Spacing, 0.f);
	}

	/** One cloth LOD: a square sim pattern bound to the root bone, optionally copied to the render mesh. */
	inline TSharedRef<FManagedArrayCollection> MakeClothGrid(const FClothGridParams& Params = FClothGridParams())
	{
		using namespace UE::Chaos::ClothAsset;

		const TSharedRef<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		FCollectionClothFacade Cloth(Collection);
		Cloth.DefineSchema();

		const int32 NumGridParticles = Params.NumPerSide * Params.NumPerSide;
		TArray<FVector2f> Positions2D;
		TArray<FVector3f> Positions3D;
		Positions2D.Reserve(NumGridParticles);
		Positions3D.Reserve(NumGridParticles);
		for (int32 Index = 0; Index < NumGridParticles; ++Index)
		{
			const FVector3f Position = GetGridStartPosition(Index, Params);
			Positions2D.Emplace(Position.X, Position.Y);
			Positions3D.Emplace(Position);
		}
		TArray<FIntVector3> Indices;
		for (int32 Y = 0; Y < Params.NumPerSide - 1; ++Y)
		{
			for (int32 X = 0; X < Params.NumPerSide - 1; ++X)
			{
				const int32 I0 = Y * Params.NumPerSide + X;
				Indices.Emplace(I0, I0 + 1, I0 + Params.NumPerSide + 1);
				Indices.Emplace(I0, I0 + Params.NumPerSide + 1, I0 + Params.NumPerSide);
			}
		}
		Cloth.AddGetSimPattern().Initialize(Positions2D, Positions3D, Indices);

		if (Params.bWithRenderMesh)
		{
			constexpr bool bSingleRenderPattern = true;
			FClothGeometryTools::CopySimMeshToRenderMesh(Collection, FSoftObjectPath(), bSingleRenderPattern);
		}
		FClothGeometryTools::BindMeshToRootBone(Collection, /*bBindSimMesh =*/ true, Params.bWithRenderMesh);

		if (Params.bDynamic)
		{
			::Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
			Properties.DefineSchema();
			Properties.AddValue(FName("MassMode"), (int32)::Chaos::FDeformableSimulationBase::EMassMode::UniformMass);
			Properties.AddWeightedFloatValue(FName("MassValue"), FVector2f(1.f));
			Properties.AddWeightedFloatValue(FName("MaxDistance"), FVector2f(UnlimitedMaxDistance));
		}
		return Collection;
	}

	/** Cloth asset with NumLODs identical grid LODs. */
	inline TStrongObjectPtr<UChaosClothAsset> MakeClothGridAsset(int32 NumLODs, const FClothGridParams& Params = FClothGridParams())
	{
		TArray<TSharedRef<const FManagedArrayCollection>> LODs;
		for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
		{
			LODs.Add(MakeClothGrid(Params));
		}
		TStrongObjectPtr<UChaosClothAsset> Cloth(NewObject<UChaosClothAsset>(GetTransientPackage()));
		Cloth->Build(LODs);
		return Cloth;
	}

	/** Cloth asset with one collection per LOD, for LODs carrying different properties. */
	inline TStrongObjectPtr<UChaosClothAsset> MakeClothAsset(const TArray<TSharedRef<FManagedArrayCollection>>& LODCollections)
	{
		TArray<TSharedRef<const FManagedArrayCollection>> LODs;
		LODs.Reserve(LODCollections.Num());
		for (const TSharedRef<FManagedArrayCollection>& Collection : LODCollections)
		{
			LODs.Add(Collection);
		}
		TStrongObjectPtr<UChaosClothAsset> Cloth(NewObject<UChaosClothAsset>(GetTransientPackage()));
		Cloth->Build(LODs);
		return Cloth;
	}

	inline TStrongObjectPtr<UDeformableAsset> MakeDeformableAsset(const TArray<UObject*>& Sources)
	{
		TStrongObjectPtr<UDeformableAsset> Asset(NewObject<UDeformableAsset>(GetTransientPackage()));
		TArray<TObjectPtr<UObject>> SourcePtrs;
		SourcePtrs.Reserve(Sources.Num());
		for (UObject* const Source : Sources)
		{
			SourcePtrs.Add(Source);
		}
		Asset->Build(SourcePtrs);
		return Asset;
	}

	/** LODInfo is protected, the deprecated accessor is the only public way to size it independently of the render data. */
	inline void SetNumLODInfos(UDeformableAsset& Asset, int32 NumLODs)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Asset.GetLODInfoArray().SetNum(NumLODs);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}

	/** Set (or add) an integer property, defining the property schema if needed. */
	inline void SetIntProperty(const TSharedRef<FManagedArrayCollection>& Collection, FName Key, int32 Value)
	{
		::Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		if (!Properties.IsValid())
		{
			Properties.DefineSchema();
		}
		const int32 KeyIndex = Properties.GetKeyNameIndex(Key);
		if (KeyIndex == INDEX_NONE)
		{
			Properties.AddValue(Key, Value);
		}
		else
		{
			Properties.SetValue(KeyIndex, Value);
		}
	}

	/** Integer property value, or Default when the key is missing. */
	inline int32 GetIntProperty(const TSharedRef<const FManagedArrayCollection>& Collection, FName Key, int32 Default = INDEX_NONE)
	{
		const ::Chaos::Softs::FCollectionPropertyConstFacade Properties(Collection.ToSharedPtr());
		return Properties.IsValid() ? Properties.GetValue<int32>(Key, Default) : Default;
	}

	inline bool HasProperty(const TSharedRef<const FManagedArrayCollection>& Collection, FName Key)
	{
		const ::Chaos::Softs::FCollectionPropertyConstFacade Properties(Collection.ToSharedPtr());
		return Properties.IsValid() && Properties.GetKeyNameIndex(Key) != INDEX_NONE;
	}

	struct FIntProperty
	{
		FName Key;
		int32 Value = 0;
	};

	/** Property-only collection, as authored per LOD on the deformable asset. */
	inline FManagedArrayCollection MakePropertyCollection(const TArray<FIntProperty>& IntProperties)
	{
		const TSharedRef<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		::Chaos::Softs::FCollectionPropertyMutableFacade(Collection).DefineSchema();
		for (const FIntProperty& Property : IntProperties)
		{
			SetIntProperty(Collection, Property.Key, Property.Value);
		}
		return *Collection;
	}

	/** The component's proxy, mutable for the cache calls (same cast as FDeformableComponentCacheAdapter::GetProxy). */
	inline FDeformableSimulationProxy* GetMutableDeformableProxy(UDeformableComponent& Component)
	{
		return static_cast<FDeformableSimulationProxy*>(Component.GetSimulationProxy());
	}

	/** Copy the simulation data positions of a simulation group, the aligned allocator doesn't convert to a view. */
	inline TArray<FVector3f> GetDeformablePositions(const UDeformableComponent& Component, int32 GroupId = 0)
	{
		if (const FDeformableSimulationProxy* const Proxy = Component.GetDeformableSimulationProxy())
		{
			if (const FClothSimulData* const Data = Proxy->GetCurrentSimulationData_AnyThread().Find(GroupId))
			{
				return TArray<FVector3f>(Data->Positions);
			}
		}
		return TArray<FVector3f>();
	}

	inline FVector3f GetPositionsCentroid(TConstArrayView<FVector3f> Positions)
	{
		FVector3f Sum(0.f);
		for (const FVector3f& Position : Positions)
		{
			Sum += Position;
		}
		return Positions.Num() ? Sum / (float)Positions.Num() : Sum;
	}

	inline bool ArePositionsFinite(TConstArrayView<FVector3f> Positions)
	{
		for (const FVector3f& Position : Positions)
		{
			if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y) || !FMath::IsFinite(Position.Z))
			{
				return false;
			}
		}
		return true;
	}

	/** Largest distance between matching positions, or the max float when the counts differ. */
	inline float GetMaxPositionDistance(TConstArrayView<FVector3f> Positions, TConstArrayView<FVector3f> OtherPositions)
	{
		if (Positions.Num() != OtherPositions.Num())
		{
			return TNumericLimits<float>::Max();
		}
		float MaxDistance = 0.f;
		for (int32 Index = 0; Index < Positions.Num(); ++Index)
		{
			MaxDistance = FMath::Max(MaxDistance, (Positions[Index] - OtherPositions[Index]).Size());
		}
		return MaxDistance;
	}

	struct FDeformableTestSceneSettings
	{
		// Run the parallel task on a worker thread like at runtime, otherwise force the game thread for deterministic steps
		bool bParallelSimulation = false;
		bool bAsyncInitialization = false;
	};

	/** Game test world simulating deformable components built from dynamic cloth grids. */
	class FDeformableTestScene
	{
	public:
		explicit FDeformableTestScene(const FDeformableTestSceneSettings& Settings = FDeformableTestSceneSettings())
		{
			CVars.Emplace(MakeUnique<FScopedCVar>(TEXT("p.ChaosDeformableAsset.EnableAsyncClothInitialization"), Settings.bAsyncInitialization ? TEXT("1") : TEXT("0")));
			if (Settings.bParallelSimulation)
			{
				CVars.Emplace(MakeUnique<FScopedCVar>(TEXT("p.ClothPhysics.UseTaskThread"), TEXT("1")));
				CVars.Emplace(MakeUnique<FScopedCVar>(TEXT("p.ClothPhysics.WaitForParallelClothTask"), TEXT("0")));
			}
			else
			{
				CVars.Emplace(MakeUnique<FScopedCVar>(TEXT("p.Dataflow.Simulation.ThreadingMode"), TEXT("0")));
			}
		}

		~FDeformableTestScene()
		{
			for (const TStrongObjectPtr<UDeformableComponent>& Component : Components)
			{
				if (Component.IsValid() && Component->IsRegistered())
				{
					Component->UnregisterComponent();
				}
			}
			Components.Reset();  // Before the world, the actor owned components go with it
		}

		FDeformableTestScene(const FDeformableTestScene&) = delete;
		FDeformableTestScene& operator=(const FDeformableTestScene&) = delete;

		bool CreateWorld(FAutomationTestBase& Test)
		{
			if (!WorldWrapper.CreateTestWorld(EWorldType::Game) || !WorldWrapper.BeginPlayInTestWorld())
			{
				WorldWrapper.ForwardErrorMessages(&Test);
				return false;
			}
			return true;
		}

		/** Build a deformable asset with one cloth grid piece per entry, NumLODs LODs each. */
		UDeformableAsset* AddAsset(FAutomationTestBase& Test, const TArray<FClothGridParams>& Pieces, int32 NumLODs = 1)
		{
			TArray<TObjectPtr<UObject>> Sources;
			for (const FClothGridParams& Piece : Pieces)
			{
				Sources.Add(Cloths.Add_GetRef(MakeClothGridAsset(NumLODs, Piece)).Get());
			}
			UDeformableAsset* const Asset = Assets.Emplace_GetRef(NewObject<UDeformableAsset>(GetTransientPackage())).Get();
			Asset->Build(Sources);
			return Test.TestTrue(TEXT("Deformable asset has simulation models"), Asset->HasValidSimulationModels()) ? Asset : nullptr;
		}

		/** Register a deformable component, ownerless or as the root of a new actor, at Location. */
		UDeformableComponent* AddComponent(FAutomationTestBase& Test, UDeformableAsset* Asset, const FVector& Location = FVector::ZeroVector, bool bWithOwnerActor = false)
		{
			AActor* const Owner = bWithOwnerActor ? GetWorld()->SpawnActor<AActor>() : nullptr;
			if (bWithOwnerActor && !Test.TestNotNull(TEXT("Spawned owner actor"), Owner))
			{
				return nullptr;
			}
			UObject* const Outer = Owner ? static_cast<UObject*>(Owner) : static_cast<UObject*>(GetTransientPackage());
			UDeformableComponent* const Component = Components.Emplace_GetRef(NewObject<UDeformableComponent>(Outer)).Get();
			Component->SetAsset(Asset);
			Component->SetRelativeLocation(Location);
			if (Owner)
			{
				Owner->SetRootComponent(Component);
			}
			return RegisterComponent(Test, *Component);
		}

		/** Register a deformable component attached to Parent, in Parent's owner when it has one. */
		UDeformableComponent* AddAttachedComponent(FAutomationTestBase& Test, UDeformableAsset* Asset, USceneComponent& Parent, bool bBindToLeaderComponent)
		{
			UObject* const Outer = Parent.GetOwner() ? static_cast<UObject*>(Parent.GetOwner()) : static_cast<UObject*>(GetTransientPackage());
			UDeformableComponent* const Component = Components.Emplace_GetRef(NewObject<UDeformableComponent>(Outer)).Get();
			Component->SetAsset(Asset);
			Component->SetBindToLeaderComponent(bBindToLeaderComponent);
			Component->SetupAttachment(&Parent);
			return RegisterComponent(Test, *Component);
		}

		/** Create the world with one ownerless component simulating a GridSize x GridSize cloth. */
		bool Initialize(FAutomationTestBase& Test)
		{
			if (!CreateWorld(Test))
			{
				return false;
			}
			UDeformableAsset* const Asset = AddAsset(Test, { FClothGridParams() });
			return Asset && AddComponent(Test, Asset);
		}

		/** Tick the world, waiting for the parallel simulations so that the frame results are written back. */
		void Tick(int32 NumFrames)
		{
			for (int32 Frame = 0; Frame < NumFrames; ++Frame)
			{
				WorldWrapper.TickTestWorld(DeltaTime);
				WaitForSimulations();
			}
		}

		void WaitForSimulations()
		{
			for (const TStrongObjectPtr<UDeformableComponent>& Component : Components)
			{
				if (Component.IsValid() && Component->IsRegistered())
				{
					Component->WaitForExistingParallelSimulation_GameThread();
				}
			}
		}

		UWorld* GetWorld() const { return WorldWrapper.GetTestWorld(); }
		UDeformableComponent& GetComponent(int32 Index = 0) const { return *Components[Index]; }
		TArray<FVector3f> GetPositions(int32 Index = 0) const { return GetDeformablePositions(GetComponent(Index)); }
		FVector3f GetCentroid(int32 Index = 0) const { return GetPositionsCentroid(GetPositions(Index)); }

	private:
		UDeformableComponent* RegisterComponent(FAutomationTestBase& Test, UDeformableComponent& Component)
		{
			if (Component.GetOwner())
			{
				Component.RegisterComponent();
			}
			else
			{
				Component.RegisterComponentWithWorld(GetWorld());
			}
			const bool bIsSimulating = Test.TestTrue(TEXT("Component is registered"), Component.IsRegistered())
				&& Test.TestNotNull(TEXT("Simulation proxy"), Component.GetDeformableSimulationProxy());
			return bIsSimulating ? &Component : nullptr;
		}

		TArray<TUniquePtr<FScopedCVar>> CVars;
		TArray<TStrongObjectPtr<UChaosClothAsset>> Cloths;
		TArray<TStrongObjectPtr<UDeformableAsset>> Assets;
		FTestWorldWrapper WorldWrapper;  // Destroyed before the assets, after the components are unregistered
		TArray<TStrongObjectPtr<UDeformableComponent>> Components;
	};
}

#endif  // WITH_DEV_AUTOMATION_TESTS
