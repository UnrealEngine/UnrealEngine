// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITORONLY_DATA

#include "Entity.h"
#include "EntityTestUtils.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"
#include "MetaData/Compose/EntityMetaDataComposeEntityRecordLevel.h"
#include "MetaData/EntityMetaDataIssue.h"
#include "MetaData/Read/TransformComponentMetaData.h"
#include "MetaData/Tests/EntityMetaDataSimulatedSave.h"
#include "Async/Async.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "Origin.h"
#include "TransformEntityComponent.h"
#include "UObject/Package.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/PackageStructuredMetadataFormat.h"
#include "UObject/UObjectGlobals.h"

namespace UE::EntityPackageStructuredMetadataTest
{
	/**
	 * Gathers what SavePackage would gather for InEntity's export. InNotSaved: objects (and their inner objects) the simulated save leaves
	 * out, as a real save leaves out a transient object.
	 */
	void Gather(verse::entity* InEntity, UE::PackageStructuredMetadata::FBuilder& InOutBuilder, TArray<const UObject*> InNotSaved = TArray<const UObject*>())
	{
		// Called outside a save: the tests' simulated save says what is saved
		const FPackageStructuredMetadataSaveQueries SaveQueries = UE::EntityMetaData::Tests::Hooks::MakeSaveQueries(MoveTemp(InNotSaved));
		FPackageStructuredMetadataContext Context(InEntity, InEntity->GetPackage(), InOutBuilder, SaveQueries);
		InEntity->GetClass()->CallGetPackageStructuredMetadata(Context);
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

	/** How many of InBuilder's entries hold a struct of type InStruct, whatever the object. */
	int32 CountPending(UE::PackageStructuredMetadata::FBuilder& InBuilder, const UScriptStruct* InStruct)
	{
		int32 Count = 0;
		for (const UE::PackageStructuredMetadata::FBuilder::FPending& Pending : InBuilder.GetPending())
		{
			Count += Pending.Struct == InStruct ? 1 : 0;
		}
		return Count;
	}
}

/**
 * An entity gathers its package structured metadata through the hook SavePackage calls, only while Entity.PackageStructuredMetadataEnabled
 * is set: its override record (FEntityMetaDataSavedRecord), plus the package marker (FEntityMetaDataPackageMarker) when it is the outermost
 * entity of its package; nothing else, initialized or not (components add no entries of their own). For an entity saved before it is
 * initialized (still holding a null entry and two components of one key type), the record skips a component the save does not write (a
 * transient one), and composing it keeps the last of the two components, as entity::Initialize does. Off the game thread it writes nothing
 * and warns, naming the package. An origin set on the transform component, saved or transient, is recorded only as set (bOriginSet).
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

	// A root entity, so local equals global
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
		const int32 NumRecords = CountPending(Builder, FEntityMetaDataSavedRecord::StaticStruct());
		UTEST_EQUAL("The entity's override record was contributed, once", NumRecords, 1);
		UTEST_NOT_NULL("The override record is the entity's", FindPending(Builder, Entity, FEntityMetaDataSavedRecord::StaticStruct()));
		UTEST_EQUAL("The package marker was contributed, once: the entity is the outermost entity of its package", CountPending(Builder, FEntityMetaDataPackageMarker::StaticStruct()), 1);
		UTEST_EQUAL("Only the override record and the package marker were contributed", Builder.Num(), NumRecords + CountPending(Builder, FEntityMetaDataPackageMarker::StaticStruct()));
	}

	// Off the game thread the entity writes nothing, not even the package marker, and warns, naming the package. A dedicated thread is used
	// rather than a task: a task waited on from the game thread can be retracted and run on the game thread.
	{
		UPackage* SkippedPackage = NewObject<UPackage>(nullptr, MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("EntityMetaDataOffGameThreadSave")), RF_Transient);
		AddExpectedMessagePlain(FString::Printf(TEXT("Package '%s' was saved off the game thread"), *SkippedPackage->GetName()), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const FPackageStructuredMetadataSaveQueries SaveQueries = UE::EntityMetaData::Tests::Hooks::MakeSaveQueries();
		FBuilder Builder;
		bool bRanOffGameThread = false;
		Async(EAsyncExecution::Thread, [Entity, SkippedPackage, &Builder, &SaveQueries, &bRanOffGameThread]()
		{
			bRanOffGameThread = !IsInGameThread();
			FPackageStructuredMetadataContext Context(Entity, SkippedPackage, Builder, SaveQueries);
			Entity->GetClass()->CallGetPackageStructuredMetadata(Context);
		}).Wait();
		GLog->Flush();
		UTEST_TRUE("The hook ran off the game thread", bRanOffGameThread);
		UTEST_EQUAL("No override record is written off the game thread", CountPending(Builder, FEntityMetaDataSavedRecord::StaticStruct()), 0);
		UTEST_EQUAL("No package marker is written off the game thread", CountPending(Builder, FEntityMetaDataPackageMarker::StaticStruct()), 0);
		UTEST_EQUAL("Nothing is written off the game thread", Builder.Num(), 0);
	}

	// An entity saved before it is initialized (prefab CDOs, archetypes) still holds what entity::Initialize removes: a null entry,
	// and two components of one key type, of which Initialize keeps the last, plus a transient component after them. The gather skips the
	// null; the components add no entries of their own. The record skips the transient component, which a real save (and the test's)
	// leaves out, and composing keeps the last transform component, as Initialize does.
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
		Gather(Uninitialized, Builder, { Transient });
		const int32 NumRecords = CountPending(Builder, FEntityMetaDataSavedRecord::StaticStruct());
		UTEST_EQUAL("The uninitialized entity's override record was contributed, once", NumRecords, 1);
		UTEST_EQUAL("The package marker was contributed, once: the uninitialized entity is the outermost entity of its package", CountPending(Builder, FEntityMetaDataPackageMarker::StaticStruct()), 1);
		UTEST_EQUAL("Only the override record and the package marker were contributed", Builder.Num(), NumRecords + CountPending(Builder, FEntityMetaDataPackageMarker::StaticStruct()));

		const FInstancedStruct* Pending = FindPending(Builder, Uninitialized, FEntityMetaDataSavedRecord::StaticStruct());
		const FEntityMetaDataSavedRecord* Contributed = Pending != nullptr ? Pending->GetPtr<FEntityMetaDataSavedRecord>() : nullptr;
		UTEST_NOT_NULL("The uninitialized entity's override record", Contributed);
		UTEST_FALSE("The contributed record holds no classes: the save writes none, a reader takes them from the export table", Contributed->Decoded.ExportClasses.IsSet());

		// The classes a scan of the saved package would give the record, from the same simulated save
		FEntityMetaDataSavedRecord WithClasses = *Contributed;
		const FEntityMetaDataSavedRecord* Record = &WithClasses;
		{
			UE::EntityMetaData::Tests::Hooks::FSimulatedSave Save(Uninitialized, { Transient });
			UE::EntityMetaData::Record::CollectLiveExportClasses(Save.GetContext(), *Uninitialized, WithClasses.Decoded.ExportClasses.Emplace());
		}
		const FEntityMetaDataExportClasses& ExportClasses = Record->Decoded.ExportClasses.GetValue();
		UTEST_NOT_NULL("The first transform component is saved, so listed", ExportClasses.FindComponentClass(First->GetFName()));
		UTEST_NOT_NULL("The last transform component is saved, so listed", ExportClasses.FindComponentClass(Last->GetFName()));
		UTEST_NULL("The transient component is skipped: the save does not write it", ExportClasses.FindComponentClass(Transient->GetFName()));

		// The package saves both transform components; once loaded, the entity keeps the last one (Initialize), and composing mirrors that
		FEntityMetaDataComposedRecord Composed;
		UTEST_TRUE("The record composes", UE::EntityMetaData::Compose::ComposeEntityRecordLevel(nullptr, *Record, Composed));
		UTEST_TRUE("Composing keeps the last transform component, as Initialize does", Composed.Components.Contains(Last->GetFName()));
		UTEST_FALSE("Composing drops the first transform component", Composed.Components.Contains(First->GetFName()));
		UTEST_FALSE("The transient component is not composed", Composed.Components.Contains(Transient->GetFName()));
		UTEST_FALSE("The record is representable", Record->bNotRepresentable);
		UTEST_TRUE("Composing raised no issue", Composed.Issues == UE::EntityMetaData::EIssue::None);

		// The kept component's recorded value: the local transform the last transform component holds
		FEntityMetaDataTransformComponentValues Values;
		UTEST_TRUE("The composed record holds the transform component's values", UE::EntityMetaData::Read::BuildTransformComponentValues(Composed, Values));
		UTEST_TRUE(*FString::Printf(TEXT("The composed local transform is the kept component's (%s, expected %s)"), *Values.LocalTransform.ToString(), *LastTransform.ToString()), Values.LocalTransform.Equals(LastTransform));
	}

	// An origin set on the transform component, saved (an entity_origin following another entity) or left out by the save (a transient
	// entity_origin): the record does not hold the origin, only that the level set the origin property (bOriginSet), so the world transform
	// reads Unavailable.
	// @todo_sg_metadata record the entity an entity_origin follows (an object reference table in the record), then compose the world transform across it
	{
		verse::entity* Followed = NewObject<verse::entity>(World);
		ON_SCOPE_EXIT
		{
			FEntityTestHelpers::RemoveTedsEntityData(Followed);
			FEntityAutomationAccess::Shutdown(Followed, World);
		};
		for (const bool bTransientOrigin : { false, true })
		{
			const TCHAR* const Case = bTransientOrigin ? TEXT("Transient entity_origin") : TEXT("Saved entity_origin");
			verse::entity_origin* Origin = NewObject<verse::entity_origin>(TransformComponent, NAME_None, bTransientOrigin ? RF_Transient : RF_NoFlags);
			Origin->SetEntityNative(Followed);
			TransformComponent->SetOrigin(TInterfaceInstance<verse::origin>(Origin));
			ON_SCOPE_EXIT
			{
				TransformComponent->ResetOrigin();
			};
			FEntityMetaDataSavedRecord Record;
			{
				UE::EntityMetaData::Tests::Hooks::FSimulatedSave Save(Entity, bTransientOrigin ? TArray<const UObject*>{ Origin } : TArray<const UObject*>());
				// The return says whether the level has a metadata base: none, the entity is no prefab instance
				UE::EntityMetaData::Tests::Hooks::BuildEntityRecordWithClasses(Save.GetContext(), *Entity, Record);
			}
			FEntityMetaDataComposedRecord Composed;
			UTEST_TRUE(*FString::Printf(TEXT("%s: the record composes"), Case), UE::EntityMetaData::Compose::ComposeEntityRecordLevel(nullptr, Record, Composed));
			FEntityMetaDataTransformComponentValues Values;
			UTEST_TRUE(*FString::Printf(TEXT("%s: the composed record holds the transform component's values"), Case), UE::EntityMetaData::Read::BuildTransformComponentValues(Composed, Values));
			UTEST_TRUE(*FString::Printf(TEXT("%s: the record says an origin is set"), Case), Values.bOriginSet);
		}
	}

	return true;
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITORONLY_DATA
