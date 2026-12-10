// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AITestsCommon.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "InstancedActorsInjectedTestTypes.h"
#include "InstancedActorsRuntimeRemovalProcessor.h"
#include "Mass/EntityManager.h"
#include "Mass/Executor.h"
#include "Mass/ProcessingContext.h"
#include "Misc/AssertionMacros.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/AutomationCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::Private
{
	FGameplayTag GetInjectedTestTag(FName TagName);
	inline FGameplayTag GetInjectedTestTagOne() { return GetInjectedTestTag(TEXT("Test.InstancedActors.Injected.One")); }
	inline FGameplayTag GetInjectedTestTagTwo() { return GetInjectedTestTag(TEXT("Test.InstancedActors.Injected.Two")); }
	inline FGameplayTag GetInjectedTestTagSource() { return GetInjectedTestTag(TEXT("Test.InstancedActors.Injected.Source")); }
	inline FGameplayTag GetInjectedTestTagReplacement() { return GetInjectedTestTag(TEXT("Test.InstancedActors.Injected.Replacement")); }
	inline FGameplayTag GetInjectedTestTagAdditional() { return GetInjectedTestTag(TEXT("Test.InstancedActors.Injected.Additional")); }

	// RAII test world that always tears down and forwards errors to the active automation test
	struct FInjectedTestWorld
	{
		explicit FInjectedTestWorld(FAutomationTestBase& InTest, bool bInPerformGCOnDestroy = false)
			: Test(InTest), bPerformGCOnDestroy(bInPerformGCOnDestroy)
		{
		}

		~FInjectedTestWorld()
		{
			if (Wrapper.GetTestWorld())
			{
				Wrapper.DestroyTestWorld(bPerformGCOnDestroy);
			}
			Wrapper.ForwardErrorMessages(&Test);
		}

		bool Create(EWorldType::Type WorldType = EWorldType::Game)
		{
			if (!Wrapper.CreateTestWorld(WorldType))
			{
				return false;
			}
			// Override the world's GameMode to plain AGameModeBase so tests do not depend on a project's custom GameMode or GameInstance
			if (UWorld* World = Wrapper.GetTestWorld(); World && WorldType == EWorldType::Game)
			{
				if (AWorldSettings* WorldSettings = World->GetWorldSettings())
				{
					WorldSettings->DefaultGameMode = AGameModeBase::StaticClass();
				}
			}
			return true;
		}
		bool BeginPlay() { return Wrapper.BeginPlayInTestWorld(); }
		UWorld* GetWorld() const { return Wrapper.GetTestWorld(); }

		FAutomationTestBase& Test;
		FTestWorldWrapper Wrapper;
		bool bPerformGCOnDestroy = false;
	};

	// Scoped ensure interceptor that always chains unmatched ensures to the previous handler
	struct FScopedEnsureHandler
	{
		explicit FScopedEnsureHandler(TFunction<bool(const FEnsureHandlerArgs&)> InHandler)
		{
			ResetEnsureState();
			PreviousHandler = GetEnsureHandler();
			SetEnsureHandler([Handler = MoveTemp(InHandler), Previous = PreviousHandler](const FEnsureHandlerArgs& Args)
			{
				if (Handler && Handler(Args))
				{
					return true;
				}
				return Previous ? Previous(Args) : false;
			});
		}

		~FScopedEnsureHandler()
		{
			SetEnsureHandler(MoveTemp(PreviousHandler));
		}

		TFunction<bool(const FEnsureHandlerArgs&)> PreviousHandler;
	};

	inline void SetSubsystemManagerClass(UInstancedActorsSubsystem& Subsystem, TSubclassOf<AInstancedActorsManager> ManagerClass)
	{
		FindFieldChecked<FClassProperty>(UInstancedActorsSubsystem::StaticClass(), TEXT("InstancedActorsManagerClass"))->SetObjectPropertyValue_InContainer(&Subsystem, ManagerClass.Get());
	}

	inline void RestartManager(AInstancedActorsManager& Manager)
	{
		Manager.InitializeComponents();
		Manager.PostInitializeComponents();
		Manager.DispatchBeginPlay();
		Manager.RequestRegistration();
	}

	inline void RunRemovalProcessor(AInstancedActorsManager& Manager)
	{
		FMassEntityManager& Mass = Manager.GetMassEntityManagerChecked();
		TStrongObjectPtr<UInstancedActorsRuntimeRemovalProcessor> Processor(NewObject<UInstancedActorsRuntimeRemovalProcessor>(Manager.GetWorld()));
		Processor->CallInitialize(TNotNull<UObject*>(Manager.GetWorld()), Mass.AsShared());
		{
			UE::Mass::FProcessingContext Context(Mass);
			UE::Mass::Executor::Run(*Processor, Context);
		}
		Mass.FlushCommands();
	}

	inline FStructProperty* GetInjectedSourceProperty()
	{
		return CastFieldChecked<FStructProperty>(UInstancedActorsData::StaticClass()->FindPropertyByName(TEXT("InjectedSource")));
	}

	inline FStructProperty* GetReplicatedInjectedTransformsProperty()
	{
		return CastFieldChecked<FStructProperty>(UInstancedActorsData::StaticClass()->FindPropertyByName(TEXT("ReplicatedInjectedTransforms")));
	}

	inline FInstancedActorsInjectedTransformList& GetMutableReplicatedInjectedTransforms(UInstancedActorsData& Data)
	{
		return *GetReplicatedInjectedTransformsProperty()->ContainerPtrToValuePtr<FInstancedActorsInjectedTransformList>(&Data);
	}

	inline TArray<FInstancedActorsInjectedTransformChunk>& GetMutableReplicatedInjectedTransformChunks(UInstancedActorsData& Data)
	{
		static FArrayProperty* ChunksProperty = CastFieldChecked<FArrayProperty>(FInstancedActorsInjectedTransformList::StaticStruct()->FindPropertyByName(TEXT("Chunks")));
		return *ChunksProperty->ContainerPtrToValuePtr<TArray<FInstancedActorsInjectedTransformChunk>>(&GetMutableReplicatedInjectedTransforms(Data));
	}

	inline void DeliverInjectedSource(UInstancedActorsData& Data, const FInstancedActorsInjectedSource& Source)
	{
		FStructProperty* Property = GetInjectedSourceProperty();
		Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(&Data), &Source);
		Data.ProcessEvent(Data.FindFunctionChecked(TEXT("OnRep_InjectedSource")), nullptr);
	}

	inline void DeliverInjectedSource(UInstancedActorsData& Data, int32 Slot, uint16 ID, TSubclassOf<AActor> Class = AInstancedActorsInjectedTestSourceActor::StaticClass(),
		const FInstancedActorsTagSet& Tags = FInstancedActorsTagSet())
	{
		FInstancedActorsInjectedSource Source;
		Source.SourceActorClass = Class;
		Source.AdditionalTags = Tags;
		Source.InstanceDataSlot = Slot;
		Source.InstanceDataID = ID;
		DeliverInjectedSource(Data, Source);
	}

	inline void CopyAndDeliverInjectedSource(UInstancedActorsData& Dest, const UInstancedActorsData& Source)
	{
		FStructProperty* Property = GetInjectedSourceProperty();
		Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(&Dest), Property->ContainerPtrToValuePtr<void>(&Source));
		Dest.ProcessEvent(Dest.FindFunctionChecked(TEXT("OnRep_InjectedSource")), nullptr);
	}

	inline void NotifyReplicatedInjectedTransforms(UInstancedActorsData& Data)
	{
		Data.ProcessEvent(Data.FindFunctionChecked(TEXT("OnRep_ReplicatedInjectedTransforms")), nullptr);
	}

	inline void DeliverInjectedTransforms(UInstancedActorsData& Data, int32 FirstIndex, TConstArrayView<FTransform> Transforms)
	{
		GetMutableReplicatedInjectedTransforms(Data).Append(FirstIndex, Transforms);
		NotifyReplicatedInjectedTransforms(Data);
	}

	inline void CopyAndDeliverInjectedTransforms(UInstancedActorsData& Dest, const UInstancedActorsData& Source)
	{
		GetMutableReplicatedInjectedTransformChunks(Dest) = GetMutableReplicatedInjectedTransformChunks(const_cast<UInstancedActorsData&>(Source));
		NotifyReplicatedInjectedTransforms(Dest);
	}

	inline bool TestInjectedTransformReplication(FAutomationTestBase& Test, const FTransform& Actual, const FTransform& Expected)
	{
		const bool bValid = Test.TestTrue(TEXT("The received transform is valid"), Actual.IsValid());
		const bool bPosition = Test.TestTrue(TEXT("Local position stays within wire quantization error"), FVector::Distance(Actual.GetLocation(), Expected.GetLocation()) <= 0.11);
		const bool bRotation = Test.TestTrue(TEXT("Rotation stays within wire quantization error"), FMath::RadiansToDegrees(Actual.GetRotation().AngularDistance(Expected.GetRotation())) <= 0.01);
		const bool bScale = Test.TestTrue(TEXT("Scale is preserved exactly"), Actual.GetScale3D() == Expected.GetScale3D());
		return bValid && bPosition && bRotation && bScale;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
