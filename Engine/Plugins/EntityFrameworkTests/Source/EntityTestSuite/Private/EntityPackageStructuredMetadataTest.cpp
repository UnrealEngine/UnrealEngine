// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITORONLY_DATA

#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityTransformMetadata.h"
#include "HAL/IConsoleManager.h"
#include "Origin.h"
#include "Misc/ScopeExit.h"
#include "TransformEntityComponent.h"
#include "UObject/Package.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/PackageStructuredMetadataFormat.h"

namespace UE::EntityPackageStructuredMetadataTest
{
	/** Gathers what SavePackage would gather for Entity's export. */
	void Gather(verse::entity* Entity, UE::PackageStructuredMetadata::FBuilder& Builder)
	{
		FPackageStructuredMetadataContext Context(Entity, Entity->GetPackage(), Builder);
		Entity->GetClass()->CallGetPackageStructuredMetadata(Context);
	}

	const FInstancedStruct* FindPending(UE::PackageStructuredMetadata::FBuilder& Builder, const UObject* Object, const UScriptStruct* Struct)
	{
		for (const UE::PackageStructuredMetadata::FBuilder::FPending& Pending : Builder.GetPending())
		{
			if (Pending.Object == Object && Pending.Struct == Struct)
			{
				return &Pending.Value;
			}
		}
		return nullptr;
	}
}

/**
 * An entity gathers what its components contribute to the package structured metadata through the hook SavePackage calls, and only
 * while Entity.PackageStructuredMetadataEnabled is set. The transform component contributes the entity's local transform, and the entity
 * it is relative to when an entity_origin is set, as an FEntityTransformMetadata. An entity saved before it is initialized contributes
 * once per component the loaded entity keeps.
 * Serializing and reading the payloads back is covered by the CoreUObject and AssetRegistry PackageStructuredMetadata tests.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityPackageStructuredMetadataTest, "SceneGraph.Entity.PackageStructuredMetadata",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FEntityPackageStructuredMetadataTest::RunTest(const FString& Parameters)
{
	using namespace UE::PackageStructuredMetadata;
	using namespace UE::EntityPackageStructuredMetadataTest;

	FEntityTestHelpers::FEntityTestContext TestContext;
	UWorld* World = TestContext.TestWorld;

	// The metadata is gated off by default. The test writes the cvar at SetByCode and unsets that level on exit, so the cvar
	// falls back to what was set before. A higher priority write (e.g. from the console) wins over the test's: fail rather than test the wrong state.
	IConsoleVariable* MetadataEnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Entity.PackageStructuredMetadataEnabled"));
	UTEST_NOT_NULL("Entity.PackageStructuredMetadataEnabled is registered", MetadataEnabledCVar);
	ON_SCOPE_EXIT
	{
		MetadataEnabledCVar->Unset(ECVF_SetByCode);
	};
	MetadataEnabledCVar->Set(false, ECVF_SetByCode);
	UTEST_FALSE("Entity.PackageStructuredMetadataEnabled accepted the test's SetByCode write (not set at a higher priority)", MetadataEnabledCVar->GetBool());

	UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);

	verse::entity* Entity = NewObject<verse::entity>(World);
	ON_SCOPE_EXIT
	{
		FEntityTestHelpers::RemoveTedsEntityData(Entity);
		FEntityAutomationAccess::Shutdown(Entity, World);
		UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
	};

	verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity);
	TArray<TNotNull<verse::component*>, TInlineAllocator<1>> ComponentsToAdd;
	ComponentsToAdd.Add(TransformComponent);
	Entity->AddComponentsNative(ComponentsToAdd);

	// A root entity, so local equals global; the metadata stores the local transform (see transform_component::GetEntityPackageStructuredMetadata)
	const FTransform LocalTransform(FRotator(0.0, 90.0, 0.0), FVector(100.0, 200.0, 300.0), FVector(2.0));
	TransformComponent->SetGlobalFTransform(LocalTransform);
	UTEST_TRUE("Root entity: local transform equals the one set", TransformComponent->GetLocalFTransformDirect().Equals(LocalTransform));

	// With the cvar off, saving the entity contributes nothing
	{
		FBuilder DisabledBuilder;
		Gather(Entity, DisabledBuilder);
		UTEST_EQUAL("No metadata is contributed while Entity.PackageStructuredMetadataEnabled is off", DisabledBuilder.Num(), 0);
	}

	MetadataEnabledCVar->Set(true, ECVF_SetByCode);
	UTEST_TRUE("Entity.PackageStructuredMetadataEnabled accepted the test's SetByCode write", MetadataEnabledCVar->GetBool());

	// The builder rejects, with an ensure, a struct type added twice for the entity or a struct with a native Serialize,
	// so every metadata struct reaching it is a valid payload
	{
		FBuilder Builder;
		Gather(Entity, Builder);
		UTEST_EQUAL("Only the transform metadata was contributed", Builder.Num(), 1);

		const FInstancedStruct* Transform = FindPending(Builder, Entity, FEntityTransformMetadata::StaticStruct());
		UTEST_NOT_NULL("Transform metadata entry", Transform);
		UTEST_TRUE("Transform metadata holds the local transform", Transform->Get<FEntityTransformMetadata>().LocalTransform.Equals(LocalTransform));
		UTEST_NULL("Without an origin, the transform is relative to the parent", Transform->Get<FEntityTransformMetadata>().Origin.Get());
	}

	// With an entity_origin, the local transform is relative to that entity, which the metadata references
	{
		verse::entity* Followed = NewObject<verse::entity>(World);
		ON_SCOPE_EXIT
		{
			FEntityTestHelpers::RemoveTedsEntityData(Followed);
			FEntityAutomationAccess::Shutdown(Followed, World);
		};
		verse::transform_component* FollowedTransform = NewObject<verse::transform_component>(Followed);
		TArray<TNotNull<verse::component*>, TInlineAllocator<1>> FollowedComponents;
		FollowedComponents.Add(FollowedTransform);
		Followed->AddComponentsNative(FollowedComponents);
		FollowedTransform->SetGlobalFTransform(FTransform(FVector(1000.0, 0.0, 0.0)));

		// Not transient: only a saved origin is recorded
		verse::entity_origin* Origin = NewObject<verse::entity_origin>(TransformComponent);
		Origin->SetEntityNative(Followed);
		TransformComponent->SetOrigin(TInterfaceInstance<verse::origin>(Origin));
		// Declared after Followed's scope exit, so it runs first: the entity must not follow an entity that is shut down
		ON_SCOPE_EXIT
		{
			TransformComponent->ResetOrigin();
		};
		const FTransform OriginLocalTransform(FVector(10.0, 20.0, 30.0));
		TransformComponent->SetLocalFTransform(OriginLocalTransform);

		FBuilder Builder;
		Gather(Entity, Builder);
		const FInstancedStruct* Transform = FindPending(Builder, Entity, FEntityTransformMetadata::StaticStruct());
		UTEST_NOT_NULL("Transform metadata entry with an origin", Transform);
		UTEST_TRUE("The metadata references the origin entity", Transform->Get<FEntityTransformMetadata>().Origin.Get() == Followed);
		UTEST_TRUE("The local transform is the one set relative to the origin, not baked",
			Transform->Get<FEntityTransformMetadata>().LocalTransform.Equals(OriginLocalTransform));

		// A transient origin is not saved: the loaded entity has no origin and applies its local transform to the parent
		verse::entity_origin* TransientOrigin = NewObject<verse::entity_origin>(TransformComponent, NAME_None, RF_Transient);
		TransientOrigin->SetEntityNative(Followed);
		TransformComponent->SetOrigin(TInterfaceInstance<verse::origin>(TransientOrigin));
		TransformComponent->SetLocalFTransform(OriginLocalTransform);

		FBuilder TransientBuilder;
		Gather(Entity, TransientBuilder);
		const FInstancedStruct* TransientEntry = FindPending(TransientBuilder, Entity, FEntityTransformMetadata::StaticStruct());
		UTEST_NOT_NULL("Transform metadata entry with a transient origin", TransientEntry);
		UTEST_NULL("A transient origin is not recorded", TransientEntry->Get<FEntityTransformMetadata>().Origin.Get());
		UTEST_TRUE("The local transform is stored as is, relative to the parent once loaded",
			TransientEntry->Get<FEntityTransformMetadata>().LocalTransform.Equals(OriginLocalTransform));
	}

	// An entity saved before it is initialized (prefab CDOs, archetypes) still holds what entity::Initialize removes: a null entry,
	// and two components of one key type, of which Initialize keeps the last. The gather skips the null and contributes the last one only.
	// A transient component after them is not saved, so it neither contributes nor replaces the last saved one.
	{
		verse::entity* Uninitialized = NewObject<verse::entity>(World);
		ON_SCOPE_EXIT
		{
			FEntityAutomationAccess::ResetSerializedComponentsUnchecked(Uninitialized);
			FEntityTestHelpers::RemoveTedsEntityData(Uninitialized);
		};
		UTEST_EQUAL("The entity is not initialized", FEntityAutomationAccess::GetNotificationState(Uninitialized), EEntityNotificationState::Created);

		verse::transform_component* First = NewObject<verse::transform_component>(Uninitialized);
		verse::transform_component* Last = NewObject<verse::transform_component>(Uninitialized);
		const FTransform FirstTransform(FVector(1.0, 2.0, 3.0));
		const FTransform LastTransform(FVector(4.0, 5.0, 6.0));
		First->SetLocalFTransform(FirstTransform);
		Last->SetLocalFTransform(LastTransform);
		UTEST_TRUE("The kept component holds its own local transform", Last->GetLocalFTransformDirect().Equals(LastTransform));

		FEntityAutomationAccess::AddSerializedComponentUnchecked(Uninitialized, nullptr);
		FEntityAutomationAccess::AddSerializedComponentUnchecked(Uninitialized, First);
		FEntityAutomationAccess::AddSerializedComponentUnchecked(Uninitialized, Last);
		verse::transform_component* Transient = NewObject<verse::transform_component>(Uninitialized, NAME_None, RF_Transient);
		Transient->SetLocalFTransform(FTransform(FVector(7.0, 8.0, 9.0)));
		FEntityAutomationAccess::AddSerializedComponentUnchecked(Uninitialized, Transient);

		FBuilder Builder;
		Gather(Uninitialized, Builder);
		UTEST_EQUAL("One transform metadata struct for the transform components", Builder.Num(), 1);

		const FInstancedStruct* Transform = FindPending(Builder, Uninitialized, FEntityTransformMetadata::StaticStruct());
		UTEST_NOT_NULL("Transform metadata entry of the uninitialized entity", Transform);
		UTEST_TRUE("The last transform component contributed, as Initialize keeps it", Transform->Get<FEntityTransformMetadata>().LocalTransform.Equals(LastTransform));
	}

	return true;
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITORONLY_DATA
