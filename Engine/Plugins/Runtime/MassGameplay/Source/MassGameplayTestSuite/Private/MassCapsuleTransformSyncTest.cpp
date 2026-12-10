// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Mass/EntityManager.h"
#include "Mass/Executor.h"
#include "Mass/ProcessingContext.h"
#include "MassCommonFragments.h"
#include "MassEntityTestTypes.h"
#include "Translators/MassCapsuleComponentTranslators.h"
#include "Translators/MassSceneComponentLocationTranslator.h"
#include "Translators/MassTransformHeightAboveFeetFragment.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::CapsuleTransformSync::Tests
{

constexpr float CapsuleHalfHeight = 88.f;
constexpr double FeetHeight = 100.;
const FVector FeetLocation(10., 20., FeetHeight);
const FVector CapsuleCenter = FeetLocation + FVector(0., 0., CapsuleHalfHeight);

/** Tests which translator owns the entity's location with capsule sync, and that the height above the feet stays in step with it. */
struct FCapsuleTransformSyncTestBase : FExecutionTestBase
{
	AActor* Actor = nullptr;
	UCapsuleComponent* Capsule = nullptr;

	virtual bool SetUp() override
	{
		if (!FExecutionTestBase::SetUp())
		{
			return false;
		}
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient;
		Actor = GetWorld().SpawnActor<AActor>(SpawnParameters);
		if (Actor == nullptr)
		{
			return false;
		}
		Capsule = NewObject<UCapsuleComponent>(Actor);
		Capsule->InitCapsuleSize(34.f, CapsuleHalfHeight);
		Actor->SetRootComponent(Capsule);
		Capsule->RegisterComponent();
		Actor->SetActorLocationAndRotation(CapsuleCenter, FRotator(0., 90., 0.));
		return true;
	}

	virtual void TearDown() override
	{
		if (IsValid(Actor))
		{
			Actor->Destroy();
		}
		FExecutionTestBase::TearDown();
	}

	/** An entity with capsule sync from the actor, and with feet sync from it too when bWithFeetSync. */
	FMassEntityHandle CreateEntity(const bool bWithFeetSync)
	{
		TArray<const UScriptStruct*> Elements = { FCapsuleComponentWrapperFragment::StaticStruct(), FTransformFragment::StaticStruct(),
			FMassTransformHeightAboveFeetFragment::StaticStruct(), FMassCapsuleTransformCopyToMassTag::StaticStruct(),
			FMassCapsuleTransformCopyToActorTag::StaticStruct() };
		if (bWithFeetSync)
		{
			Elements.Append({ FMassSceneComponentWrapperFragment::StaticStruct(), FMassSceneComponentLocationCopyToMassTag::StaticStruct(),
				FMassSceneComponentLocationCopyToActorTag::StaticStruct(), FMassFeetLocationSyncTag::StaticStruct() });
		}
		const FMassEntityHandle Entity = EntityManager->CreateEntity(EntityManager->CreateArchetype(Elements));
		EntityManager->GetFragmentDataChecked<FCapsuleComponentWrapperFragment>(Entity).Component = Capsule;
		if (bWithFeetSync)
		{
			EntityManager->GetFragmentDataChecked<FMassSceneComponentWrapperFragment>(Entity).Component = Capsule;
		}
		return Entity;
	}

	template<typename TTranslator>
	void Run()
	{
		TTranslator* Translator = NewObject<TTranslator>();
		Translator->CallInitialize(GetTransientPackage(), EntityManager.ToSharedRef());
		FMassProcessingContext ProcessingContext(*EntityManager, /*DeltaSeconds*/0.f);
		UE::Mass::Executor::Run(*Translator, ProcessingContext);
	}

	const FTransform& GetTransform(const FMassEntityHandle Entity) const
	{
		return EntityManager->GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform();
	}

	float GetHeightAboveFeet(const FMassEntityHandle Entity) const
	{
		return EntityManager->GetFragmentDataChecked<FMassTransformHeightAboveFeetFragment>(Entity).Height;
	}
};

struct FCapsuleTransformSync_WithFeetSync : FCapsuleTransformSyncTestBase
{
	virtual bool InstantTest() override
	{
		// The two translators to Mass run in no set order, so both are tried.
		for (const bool bCapsuleFirst : { true, false })
		{
			const FMassEntityHandle Entity = CreateEntity(/*bWithFeetSync*/true);
			if (bCapsuleFirst)
			{
				Run<UMassCapsuleTransformToMassTranslator>();
				Run<UMassSceneComponentLocationToMassTranslator>();
			}
			else
			{
				Run<UMassSceneComponentLocationToMassTranslator>();
				Run<UMassCapsuleTransformToMassTranslator>();
			}
			AITEST_TRUE("With feet sync, the transform is expected to be at the feet", GetTransform(Entity).GetLocation().Equals(FeetLocation));
			AITEST_EQUAL("With feet sync, the height above the feet is expected to be 0", GetHeightAboveFeet(Entity), 0.f);
			AITEST_TRUE("With feet sync, the rotation is still expected to be the capsule's",
				GetTransform(Entity).GetRotation().Equals(Capsule->GetComponentQuat()));
			EntityManager->DestroyEntity(Entity);
		}

		// And both translators to the actor, which put the capsule, the root here, where it is: it mustn't climb.
		for (const bool bCapsuleFirst : { true, false })
		{
			const FMassEntityHandle Entity = CreateEntity(/*bWithFeetSync*/true);
			Run<UMassCapsuleTransformToMassTranslator>();
			Run<UMassSceneComponentLocationToMassTranslator>();
			// Moved away, so that the translators to the actor have to move it back.
			Capsule->SetWorldLocation(FVector::ZeroVector);
			if (bCapsuleFirst)
			{
				Run<UMassTransformToActorCapsuleTranslator>();
				Run<UMassSceneComponentLocationToActorTranslator>();
			}
			else
			{
				Run<UMassSceneComponentLocationToActorTranslator>();
				Run<UMassTransformToActorCapsuleTranslator>();
			}
			AITEST_TRUE("Synced back to the actor, the capsule's center is expected to be its half height above the feet",
				Capsule->GetComponentLocation().Equals(CapsuleCenter));
			EntityManager->DestroyEntity(Entity);
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCapsuleTransformSync_WithFeetSync, "System.Mass.Actors.CapsuleTransformSync.WithFeetSync");

struct FCapsuleTransformSync_CapsuleOnly : FCapsuleTransformSyncTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = CreateEntity(/*bWithFeetSync*/false);
		Run<UMassCapsuleTransformToMassTranslator>();
		AITEST_TRUE("With only capsule sync, the transform is expected to be at the capsule's center",
			GetTransform(Entity).GetLocation().Equals(CapsuleCenter));
		AITEST_TRUE("With only capsule sync, the rotation is expected to be the capsule's",
			GetTransform(Entity).GetRotation().Equals(Capsule->GetComponentQuat()));
		AITEST_EQUAL("With only capsule sync, the height above the feet is expected to be the capsule's half height", GetHeightAboveFeet(Entity),
			CapsuleHalfHeight);

		Capsule->SetWorldLocation(FVector::ZeroVector);
		Run<UMassTransformToActorCapsuleTranslator>();
		AITEST_TRUE("Synced back to the actor, the capsule is expected to be at the transform", Capsule->GetComponentLocation().Equals(CapsuleCenter));

		Capsule->DestroyComponent();
		Run<UMassCapsuleTransformToMassTranslator>();
		AITEST_TRUE("Once the capsule is gone, the transform is expected to be back at the feet", GetTransform(Entity).GetLocation().Equals(FeetLocation));
		AITEST_EQUAL("Once the capsule is gone, the height above the feet is expected to be 0", GetHeightAboveFeet(Entity), 0.f);
		Run<UMassCapsuleTransformToMassTranslator>();
		AITEST_TRUE("The transform is expected to be moved down to the feet only once", GetTransform(Entity).GetLocation().Equals(FeetLocation));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCapsuleTransformSync_CapsuleOnly, "System.Mass.Actors.CapsuleTransformSync.CapsuleOnly");

} // namespace UE::Mass::CapsuleTransformSync::Tests

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
