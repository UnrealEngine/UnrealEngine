// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCharacterKeyedTestVisualizationHandler.h"
#include "MassCharactersTestFixtures.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCharacterKeyedTestVisualizationHandler)

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/SkeletalMesh.h"
#include "Example/MassSimpleMovementTrait.h"
#include "Mass/Processor.h"
#include "MassCharacterFragments.h"
#include "MassCharacterProcessors.h"
#include "MassCharacterSubsystem.h"
#include "MassCharacterTraits.h"
#include "MassCharacterTypes.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityTemplate.h"
#include "MassNetClientSubsystem.h"
#include "MassNetProcessors.h"
#include "MassNetProfile.h"
#include "MassNetProfileBuilder.h"
#include "MassNetProxy.h"
#include "MassNetworkFragments.h"
#include "MassRepresentationFragments.h"
#include "MassRepresentationTypes.h"
#include "MassSkinnedMeshRepresentationTypes.h"
#include "UObject/Package.h"

UE_DISABLE_OPTIMIZATION_SHIP

/**
 * Client visualization binding: UMassCharacterVisInitProcessor binds tagged entities to the desc for their key, and
 * UMassCharacterSubsystem::RequestVisualizationInit tags entities again when a reference update changes their key.
 */
namespace UE::MassCharacters::Tests::VisInit
{

// Far above anything the process-wide NetID counter issues during a test run.
constexpr uint32 DisabledEntityNetID = 0xFFFFFF01;
constexpr uint32 EnabledEntityNetID = 0xFFFFFF02;
constexpr int32 ExpectedOnce = 1;
// Arbitrary non-zero id. Zero is InvalidMassNetSchemaId.
constexpr FMassNetSchemaId TestSchemaId = 0xC4C4C4C4;
constexpr uint32 TestTemplateId = 0;
constexpr int32 VisualizationKeySlot = 0;

/** Element groups FVisInitTestBase::CreateVisInitEntity adds. */
enum class EVisInitElements : uint8
{
	None = 0,
	/** FMassCharacterVisualizationFragment. */
	Visualization = 1 << 0,
	/** FMassRepresentationFragment. */
	Representation = 1 << 1,
	/** FMassCharacterInstancedVisualizationParameters. */
	VisualizationParameters = 1 << 2,
	/** FMassNetworkIDFragment. */
	NetID = 1 << 3,
	/** FMassCharacterClientVisInitTag. */
	VisInitTag = 1 << 4,

	/** What a client character template carries for visualization init. */
	ClientVisInit = Visualization | Representation | VisualizationParameters | NetID | VisInitTag,
};
ENUM_CLASS_FLAGS(EVisInitElements)

struct FVisInitEntityDesc
{
	EVisInitElements Elements = EVisInitElements::ClientVisInit;

	/** Supplies the entity's key and resolves it, as the visualization trait's handler does. */
	UMassCharacterVisualizationHandler* Handler = nullptr;

	/** Needs EVisInitElements::Visualization. False leaves the key unset, as before its reference replicates. */
	bool bApplyHandlerKey = true;

	/** Needs EVisInitElements::VisualizationParameters. False leaves the handler's key with no handler to resolve it. */
	bool bAssignHandler = true;

	/** Needs EVisInitElements::NetID. */
	FMassNetworkID NetID;
};

struct FVisInitTestBase : FCharacterTestBase
{
	virtual bool SetUp() override
	{
		if (!FCharacterTestBase::SetUp())
		{
			return false;
		}
		FallbackDescHandle = RegisterTestDesc();
		AITEST_TRUE("The fallback desc is expected to register", FallbackDescHandle.IsValid());
		return true;
	}

protected:
	FMassEntityHandle CreateVisInitEntity(const FVisInitEntityDesc& Desc)
	{
		const bool bHandlerWithoutFragment = Desc.Handler != nullptr
			&& !EnumHasAnyFlags(Desc.Elements, EVisInitElements::Visualization | EVisInitElements::VisualizationParameters);
		const bool bNetIDWithoutFragment = Desc.NetID.IsValid() && !EnumHasAnyFlags(Desc.Elements, EVisInitElements::NetID);
		if (bHandlerWithoutFragment || bNetIDWithoutFragment)
		{
			GetTestRunner().AddError(TEXT("FVisInitEntityDesc sets a handler or NetID without an element that holds it"));
			return FMassEntityHandle();
		}

		TArray<const UScriptStruct*> Types;
		TArray<FInstancedStruct> InitialFragments;
		FMassArchetypeSharedFragmentValues SharedFragments;
		if (EnumHasAnyFlags(Desc.Elements, EVisInitElements::Visualization))
		{
			FMassCharacterVisualizationFragment Visualization;
			if (Desc.Handler && Desc.bApplyHandlerKey)
			{
				Visualization.VisualizationData = Desc.Handler->GetVisualizationDataForActor(nullptr);
			}
			InitialFragments.Add(FInstancedStruct::Make(Visualization));
		}
		if (EnumHasAnyFlags(Desc.Elements, EVisInitElements::Representation))
		{
			FMassRepresentationFragment Representation;
			Representation.SkinnedMeshDescHandle = FallbackDescHandle;
			InitialFragments.Add(FInstancedStruct::Make(Representation));
		}
		if (EnumHasAnyFlags(Desc.Elements, EVisInitElements::VisualizationParameters))
		{
			FMassCharacterInstancedVisualizationParameters Parameters;
			Parameters.VisualizationLookupObject = Desc.bAssignHandler ? Desc.Handler : nullptr;
			SharedFragments.Add(EntityManager->GetOrCreateConstSharedFragment(Parameters));
		}
		if (EnumHasAnyFlags(Desc.Elements, EVisInitElements::NetID))
		{
			FMassNetworkIDFragment NetIDFragment;
			NetIDFragment.NetID = Desc.NetID;
			InitialFragments.Add(FInstancedStruct::Make(NetIDFragment));
		}
		if (EnumHasAnyFlags(Desc.Elements, EVisInitElements::VisInitTag))
		{
			Types.Add(FMassCharacterClientVisInitTag::StaticStruct());
		}
		return CreateEntity(Types, InitialFragments, SharedFragments);
	}

	FMassEntityHandle CreateClientCharacter(UMassCharacterVisualizationHandler* Handler)
	{
		FVisInitEntityDesc Desc;
		Desc.Handler = Handler;
		return CreateVisInitEntity(Desc);
	}

	UMassCharacterKeyedTestVisualizationHandler* MakeKeyedHandler(const UObject* Key)
	{
		UMassCharacterKeyedTestVisualizationHandler* const Handler = NewAutoDestroyObject<UMassCharacterKeyedTestVisualizationHandler>();
		Handler->Key = Key;
		return Handler;
	}

	/** Tags Entity and runs the processor. True when the entity ends up with a desc. */
	bool BindVisualization(const FMassEntityHandle Entity)
	{
		AddTag<FMassCharacterClientVisInitTag>(Entity);
		return RunVisInit() && GetBoundDesc(Entity).IsValid();
	}

	/** Invalid when the entity is unbound or has no visualization fragment. */
	FSkinnedMeshInstanceVisualizationDescHandle GetBoundDesc(const FMassEntityHandle Entity) const
	{
		const FMassCharacterVisualizationFragment* const Visualization = GetFragment<FMassCharacterVisualizationFragment>(Entity);
		return Visualization ? Visualization->VisualizationHandle : FSkinnedMeshInstanceVisualizationDescHandle();
	}

	/** Invalid when the entity renders nothing or has no representation fragment. */
	FSkinnedMeshInstanceVisualizationDescHandle GetRenderedDesc(const FMassEntityHandle Entity) const
	{
		const FMassRepresentationFragment* const Representation = GetFragment<FMassRepresentationFragment>(Entity);
		return Representation ? Representation->SkinnedMeshDescHandle : FSkinnedMeshInstanceVisualizationDescHandle();
	}

	/** Changes the key Handler supplies and applies it to Entity, as the server would replicate it. */
	bool SetHandlerKey(UMassCharacterKeyedTestVisualizationHandler& Handler, const FMassEntityHandle Entity, const UObject* Key)
	{
		FMassCharacterVisualizationFragment* const Visualization = GetFragment<FMassCharacterVisualizationFragment>(Entity);
		if (Visualization == nullptr)
		{
			return false;
		}
		Handler.Key = Key;
		Visualization->VisualizationData = Handler.GetVisualizationDataForActor(nullptr);
		return true;
	}

	bool HasVisInitTag(const FMassEntityHandle Entity) const
	{
		return HasTag<FMassCharacterClientVisInitTag>(Entity);
	}

	bool RunVisInit()
	{
		return RunProcessor<UMassCharacterVisInitProcessor>();
	}

	USkeletalMesh* MakeTransientMesh()
	{
		return NewAutoDestroyObject<USkeletalMesh>();
	}

	/** A transient data asset with one valid mesh entry. */
	UMassCharacterISKMDataAsset* MakeISKMDataAsset()
	{
		FMassCharacterISKMMeshEntry MeshEntry;
		MeshEntry.SkinnedAsset = MakeTransientMesh();
		return MakeISKMDataAsset(MakeArrayView(&MeshEntry, ExpectedOnce));
	}

	/** A transient data asset holding Entries. */
	UMassCharacterISKMDataAsset* MakeISKMDataAsset(TConstArrayView<FMassCharacterISKMMeshEntry> Entries)
	{
		UMassCharacterISKMDataAsset* const DataAsset = NewAutoDestroyObject<UMassCharacterISKMDataAsset>();
		DataAsset->SetMeshEntriesForTest(TArray<FMassCharacterISKMMeshEntry>(Entries));
		return DataAsset;
	}

	/** Registers a desc for a fresh transient mesh with the character subsystem. */
	FSkinnedMeshInstanceVisualizationDescHandle RegisterTestDesc()
	{
		FSkinnedMeshInstanceVisualizationDesc Desc;
		Desc.Meshes.AddDefaulted_GetRef().Asset = MakeTransientMesh();
		return CharacterSubsystem->FindOrAddSkinnedMeshVisualizationDesc(Desc);
	}

	/** Stands in for the visualization trait's static desc, which new entities render until they bind. */
	FSkinnedMeshInstanceVisualizationDescHandle FallbackDescHandle;
};

struct FVisInitTemplateTestBase : FCharacterTestBase
{
protected:
	/** The elements of a template built from UMassCharacterVisualizationTrait, plus a trait supplying the transform it requires. */
	FMassElementBitSet BuildVisualizationTraitTemplateElements()
	{
		UMassEntityConfigAsset* const ConfigAsset = NewAutoDestroyObject<UMassEntityConfigAsset>();
		ConfigAsset->AddTrait(UMassSimpleMovementTrait::StaticClass());
		ConfigAsset->AddTrait(UMassCharacterVisualizationTrait::StaticClass());
		return ConfigAsset->GetOrCreateEntityTemplate(*World).GetCompositionDescriptor().GetElementsBitSet();
	}
};


struct FVisInitBindsDataAssetKeyTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		UMassCharacterKeyedTestVisualizationHandler* const Handler = MakeKeyedHandler(MakeISKMDataAsset());
		const FMassEntityHandle Entity = CreateClientCharacter(Handler);
		const FMassEntityHandle SharingEntity = CreateClientCharacter(Handler);

		AITEST_TRUE("The processor is expected to run", RunVisInit());

		const FSkinnedMeshInstanceVisualizationDescHandle BoundHandle = GetBoundDesc(Entity);
		AITEST_TRUE("An ISKM data asset key is expected to bind a desc", BoundHandle.IsValid());
		AITEST_TRUE("The bound desc is expected to differ from the fallback", BoundHandle != FallbackDescHandle);
		AITEST_TRUE("The representation is expected to render the bound desc", GetRenderedDesc(Entity) == BoundHandle);
		AITEST_TRUE("Entities keyed to one data asset are expected to share its desc"
			, GetBoundDesc(SharingEntity) == BoundHandle);
		AITEST_FALSE("The tag is expected to be removed once bound", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitBindsDataAssetKeyTest, "System.Mass.Characters.VisInit.BindsDataAssetKey", WorldTestFlags);


struct FVisInitNullKeyKeepsFallbackTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = CreateClientCharacter(MakeKeyedHandler(nullptr));

		AITEST_TRUE("The processor is expected to run", RunVisInit());

		AITEST_FALSE("A null key is expected to leave the entity unbound", GetBoundDesc(Entity).IsValid());
		AITEST_TRUE("A null key is expected to keep the fallback desc", GetRenderedDesc(Entity) == FallbackDescHandle);
		AITEST_FALSE("The tag is expected to be removed whatever the outcome", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitNullKeyKeepsFallbackTest, "System.Mass.Characters.VisInit.NullKeyKeepsFallback", WorldTestFlags);


struct FVisInitBoundEntityKeepsDescTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		UMassCharacterKeyedTestVisualizationHandler* const Handler = MakeKeyedHandler(MakeISKMDataAsset());
		const FMassEntityHandle Entity = CreateClientCharacter(Handler);
		AITEST_TRUE("The processor is expected to run", RunVisInit());
		const FSkinnedMeshInstanceVisualizationDescHandle BoundHandle = GetBoundDesc(Entity);
		AITEST_TRUE("Setup: the first pass is expected to bind", BoundHandle.IsValid());

		AITEST_TRUE("Setup: the key is expected to be set", SetHandlerKey(*Handler, Entity, MakeISKMDataAsset()));
		AITEST_TRUE("A second pass is expected to leave a bound entity bound", BindVisualization(Entity));

		AITEST_TRUE("A bound entity is expected to keep its desc when its key changes"
			, GetBoundDesc(Entity) == BoundHandle);
		AITEST_TRUE("A bound entity is expected to keep rendering its desc", GetRenderedDesc(Entity) == BoundHandle);
		AITEST_FALSE("The tag is expected to be removed from a bound entity", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitBoundEntityKeepsDescTest, "System.Mass.Characters.VisInit.BoundEntityKeepsDesc", WorldTestFlags);


struct FVisInitLocalVisualizationDisabledSkipsBindingTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		FVisInitEntityDesc DisabledDesc;
		DisabledDesc.Handler = MakeKeyedHandler(MakeISKMDataAsset());
		DisabledDesc.NetID = FMassNetworkID(DisabledEntityNetID);
		FVisInitEntityDesc EnabledDesc = DisabledDesc;
		EnabledDesc.NetID = FMassNetworkID(EnabledEntityNetID);
		const FMassEntityHandle DisabledEntity = CreateVisInitEntity(DisabledDesc);
		const FMassEntityHandle EnabledEntity = CreateVisInitEntity(EnabledDesc);
		const bool bDisabled = true;
		CharacterSubsystem->SetLocalVisualizationDisabledForEntity(DisabledDesc.NetID, bDisabled);

		AITEST_TRUE("The processor is expected to run", RunVisInit());

		AITEST_FALSE("An entity with local visualization disabled is expected to stay unbound"
			, GetBoundDesc(DisabledEntity).IsValid());
		AITEST_TRUE("An entity with local visualization disabled is expected to keep the fallback desc"
			, GetRenderedDesc(DisabledEntity) == FallbackDescHandle);
		AITEST_FALSE("The tag is expected to be removed from a skipped entity", HasVisInitTag(DisabledEntity));
		AITEST_TRUE("An entity with another NetID is expected to bind", GetBoundDesc(EnabledEntity).IsValid());

		CharacterSubsystem->SetLocalVisualizationDisabledForEntity(DisabledDesc.NetID, !bDisabled);
		AITEST_TRUE("A re-enabled entity is expected to bind once tagged again", BindVisualization(DisabledEntity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitLocalVisualizationDisabledSkipsBindingTest
	, "System.Mass.Characters.VisInit.LocalVisualizationDisabledSkipsBinding", WorldTestFlags);


struct FVisInitBindsEntityWithoutNetIDTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		FVisInitEntityDesc Desc;
		Desc.Elements &= ~EVisInitElements::NetID;
		Desc.Handler = MakeKeyedHandler(MakeISKMDataAsset());
		const FMassEntityHandle Entity = CreateVisInitEntity(Desc);

		AITEST_TRUE("The processor is expected to run", RunVisInit());

		AITEST_TRUE("An entity without a NetID is expected to bind", GetBoundDesc(Entity).IsValid());
		AITEST_FALSE("The tag is expected to be removed", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitBindsEntityWithoutNetIDTest, "System.Mass.Characters.VisInit.BindsEntityWithoutNetID", WorldTestFlags);


struct FVisInitNonDataAssetKeyWarnsOnceTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("could not resolve visualization object")
			, EAutomationExpectedErrorFlags::Contains, ExpectedOnce);

		// Two entities and two passes resolve the same wrong-class key three times. The default handler resolves only data assets.
		UMassCharacterKeyedTestVisualizationHandler* const Handler = MakeKeyedHandler(GetTransientPackage());
		const FMassEntityHandle Entity = CreateClientCharacter(Handler);
		const FMassEntityHandle SharingEntity = CreateClientCharacter(Handler);
		AITEST_TRUE("The processor is expected to run", RunVisInit());
		AITEST_FALSE("A second pass is expected to leave the entity unbound", BindVisualization(Entity));

		AITEST_FALSE("A key of the wrong class is expected to leave every entity using it unbound"
			, GetBoundDesc(SharingEntity).IsValid());
		AITEST_TRUE("A key of the wrong class is expected to keep the fallback desc", GetRenderedDesc(Entity) == FallbackDescHandle);
		AITEST_FALSE("The tag is expected to be removed", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitNonDataAssetKeyWarnsOnceTest, "System.Mass.Characters.VisInit.NonDataAssetKeyWarnsOnce", WorldTestFlags);


struct FVisInitKeyWithoutHandlerKeepsFallbackTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("could not resolve visualization object")
			, EAutomationExpectedErrorFlags::Contains, ExpectedOnce);

		FVisInitEntityDesc Desc;
		Desc.Handler = MakeKeyedHandler(MakeISKMDataAsset());
		Desc.bAssignHandler = false;
		const FMassEntityHandle Entity = CreateVisInitEntity(Desc);

		AITEST_TRUE("The processor is expected to run", RunVisInit());

		AITEST_FALSE("A data asset key without a handler is expected to leave the entity unbound", GetBoundDesc(Entity).IsValid());
		AITEST_TRUE("A data asset key without a handler is expected to keep the fallback desc"
			, GetRenderedDesc(Entity) == FallbackDescHandle);
		AITEST_FALSE("The tag is expected to be removed", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitKeyWithoutHandlerKeepsFallbackTest
	, "System.Mass.Characters.VisInit.KeyWithoutHandlerKeepsFallback", WorldTestFlags);


struct FVisInitRejectsInvalidMeshEntriesTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		GetTestRunner().AddExpectedErrorPlain(TEXT("Null SkinnedAsset at Meshes[0]"), EAutomationExpectedErrorFlags::Contains, ExpectedOnce);
		GetTestRunner().AddExpectedErrorPlain(TEXT("is out of range"), EAutomationExpectedErrorFlags::Contains, ExpectedOnce);
		GetTestRunner().AddExpectedErrorPlain(TEXT("references itself"), EAutomationExpectedErrorFlags::Contains, ExpectedOnce);
		// The handler then fails to resolve each of the three assets, which warns once per asset.
		const int32 NumInvalidAssets = 3;
		GetTestRunner().AddExpectedErrorPlain(TEXT("could not resolve visualization object"), EAutomationExpectedErrorFlags::Contains, NumInvalidAssets);

		const int32 OutOfRangeParentIndex = 5;
		const int32 SelfParentIndex = 0;

		FMassCharacterISKMMeshEntry NullMeshEntry;

		FMassCharacterISKMMeshEntry OutOfRangeParentEntry;
		OutOfRangeParentEntry.SkinnedAsset = MakeTransientMesh();
		OutOfRangeParentEntry.AttachParentMeshIndex = OutOfRangeParentIndex;

		FMassCharacterISKMMeshEntry SelfParentEntry;
		SelfParentEntry.SkinnedAsset = MakeTransientMesh();
		SelfParentEntry.AttachParentMeshIndex = SelfParentIndex;

		const FMassEntityHandle Entities[] =
		{
			CreateClientCharacter(MakeKeyedHandler(MakeISKMDataAsset(MakeArrayView(&NullMeshEntry, 1)))),
			CreateClientCharacter(MakeKeyedHandler(MakeISKMDataAsset(MakeArrayView(&OutOfRangeParentEntry, 1)))),
			CreateClientCharacter(MakeKeyedHandler(MakeISKMDataAsset(MakeArrayView(&SelfParentEntry, 1))))
		};

		// The second pass resolves the same assets again, which reads the cached invalid handle.
		AITEST_TRUE("The processor is expected to run", RunVisInit());
		for (const FMassEntityHandle Entity : Entities)
		{
			AITEST_FALSE("A second pass is expected to leave an entity with invalid mesh entries unbound", BindVisualization(Entity));
			AITEST_TRUE("An entity with invalid mesh entries is expected to keep the fallback desc", GetRenderedDesc(Entity) == FallbackDescHandle);
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitRejectsInvalidMeshEntriesTest
	, "System.Mass.Characters.VisInit.RejectsInvalidMeshEntries", WorldTestFlags);


struct FVisInitLateReferenceBindsEndToEndTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		FVisInitEntityDesc Desc;
		Desc.Elements &= ~EVisInitElements::VisInitTag;
		Desc.Handler = MakeKeyedHandler(MakeISKMDataAsset());
		Desc.bApplyHandlerKey = false;
		const FMassEntityHandle Entity = CreateVisInitEntity(Desc);

		AITEST_TRUE("The processor is expected to run", RunVisInit());
		AITEST_FALSE("Before its reference arrives the entity is expected to stay untagged", HasVisInitTag(Entity));

		const TSharedRef<FMassNetReplicationProfile> Profile = MakeShared<FMassNetReplicationProfile>();
		Profile->SchemaId = TestSchemaId;
		Profile->Fragments.Add(FMassNetProfileBuilder::ScanFragment(*FMassCharacterVisualizationFragment::StaticStruct()
			, FMassNetResolvedExclusions(), EMassNetScanLogging::Silent));
		Profile->NumObjectRefs = Profile->Fragments.Last().ObjectRefFields.Num();
		AITEST_EQUAL("The visualization key is expected to be the fragment's only object reference", Profile->NumObjectRefs, ExpectedOnce);

		UMassNetGenericProxy* const Proxy = MakeClientProxy(Entity);
		AITEST_NOT_NULL("Setup: the client proxy is expected to be created", Proxy);
		Proxy->InitForSchema(Profile, TestTemplateId);
		Proxy->ClientEntityHandle = Entity;
		// The server extracts the key with the same handler and replicates it as an object reference.
		const UObject* const DataAsset = Desc.Handler->GetVisualizationDataForActor(nullptr).GetKeyData();
		Proxy->ReplicatedObjectRefs[VisualizationKeySlot] = DataAsset;
		Proxy->bReplicatedObjectRefsDirty = true;

		ClientSubsystem->RegisterClientProxy(Proxy);
		ClientSubsystem->TickClientProxies();
		ClientSubsystem->UnregisterClientProxy(Proxy);
		FlushCommands();

		const FMassCharacterVisualizationFragment* const Visualization = GetFragment<FMassCharacterVisualizationFragment>(Entity);
		AITEST_TRUE("The replicated reference is expected to land as the key"
			, Visualization != nullptr && Visualization->VisualizationData.GetKeyData() == DataAsset);
		AITEST_TRUE("A late reference is expected to tag the entity", HasVisInitTag(Entity));

		AITEST_TRUE("The processor is expected to run", RunVisInit());
		const FSkinnedMeshInstanceVisualizationDescHandle BoundHandle = GetBoundDesc(Entity);
		AITEST_TRUE("A late reference is expected to bind on the next pass", BoundHandle.IsValid());
		AITEST_TRUE("The late binding is expected to replace the fallback"
			, GetRenderedDesc(Entity) == BoundHandle && BoundHandle != FallbackDescHandle);
		AITEST_FALSE("The tag is expected to be removed once bound", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitLateReferenceBindsEndToEndTest
	, "System.Mass.Characters.VisInit.LateReferenceBindsEndToEnd", WorldTestFlags);


struct FVisInitRequestTagsUnboundEntityTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		FVisInitEntityDesc Desc;
		Desc.Elements &= ~EVisInitElements::VisInitTag;
		Desc.Handler = MakeKeyedHandler(MakeISKMDataAsset());
		const FMassEntityHandle Entity = CreateVisInitEntity(Desc);

		AITEST_TRUE("The reference update is expected to broadcast", BroadcastObjectRefsApplied(MakeClientProxy(Entity)));
		AITEST_FALSE("The tag is expected to wait for the next command flush", HasVisInitTag(Entity));
		FlushCommands();

		AITEST_TRUE("An unbound entity is expected to be tagged", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitRequestTagsUnboundEntityTest, "System.Mass.Characters.VisInit.RequestTagsUnboundEntity", WorldTestFlags);


struct FVisInitRequestSkipsEntityBoundToCurrentKeyTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = CreateClientCharacter(MakeKeyedHandler(MakeISKMDataAsset()));
		AITEST_TRUE("Setup: the entity is expected to bind", BindVisualization(Entity));

		AITEST_TRUE("The reference update is expected to broadcast", BroadcastObjectRefsApplied(MakeClientProxy(Entity)));

		AITEST_FALSE("An entity bound to its current key is expected to defer nothing", HasPendingCommands());
		AITEST_FALSE("An entity bound to its current key is expected to stay untagged", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitRequestSkipsEntityBoundToCurrentKeyTest
	, "System.Mass.Characters.VisInit.RequestSkipsEntityBoundToCurrentKey", WorldTestFlags);


struct FVisInitRequestRetagsEntityWhoseKeyChangedTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		UMassCharacterKeyedTestVisualizationHandler* const ChangedHandler = MakeKeyedHandler(MakeISKMDataAsset());
		UMassCharacterKeyedTestVisualizationHandler* const ClearedHandler = MakeKeyedHandler(MakeISKMDataAsset());
		const FMassEntityHandle ChangedEntity = CreateClientCharacter(ChangedHandler);
		const FMassEntityHandle ClearedEntity = CreateClientCharacter(ClearedHandler);
		AITEST_TRUE("The processor is expected to run", RunVisInit());
		const FSkinnedMeshInstanceVisualizationDescHandle ChangedHandle = GetBoundDesc(ChangedEntity);
		const FSkinnedMeshInstanceVisualizationDescHandle ClearedHandle = GetBoundDesc(ClearedEntity);
		AITEST_TRUE("Setup: the first entity is expected to bind", ChangedHandle.IsValid());
		AITEST_TRUE("Setup: the second entity is expected to bind", ClearedHandle.IsValid());

		AITEST_TRUE("Setup: the key is expected to be set", SetHandlerKey(*ChangedHandler, ChangedEntity, MakeISKMDataAsset()));
		AITEST_TRUE("Setup: the key is expected to be set", SetHandlerKey(*ClearedHandler, ClearedEntity, nullptr));
		AITEST_TRUE("The reference update is expected to broadcast", BroadcastObjectRefsApplied(MakeClientProxy(ChangedEntity)));
		AITEST_TRUE("The reference update is expected to broadcast", BroadcastObjectRefsApplied(MakeClientProxy(ClearedEntity)));
		FlushCommands();

		AITEST_TRUE("A bound entity whose key changed is expected to be tagged", HasVisInitTag(ChangedEntity));
		AITEST_TRUE("A bound entity whose key was cleared is expected to be tagged", HasVisInitTag(ClearedEntity));

		AITEST_TRUE("The processor is expected to run", RunVisInit());
		AITEST_TRUE("A retagged bound entity is expected to keep its original desc"
			, GetBoundDesc(ChangedEntity) == ChangedHandle);
		AITEST_TRUE("A retagged entity whose key was cleared is expected to keep its original desc"
			, GetBoundDesc(ClearedEntity) == ClearedHandle);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitRequestRetagsEntityWhoseKeyChangedTest
	, "System.Mass.Characters.VisInit.RequestRetagsEntityWhoseKeyChanged", WorldTestFlags);


struct FVisInitRequestIgnoresEntityMissingBindingRequirementsTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		UMassCharacterKeyedTestVisualizationHandler* const Handler = MakeKeyedHandler(MakeISKMDataAsset());
		const EVisInitElements UntaggedClient = EVisInitElements::ClientVisInit & ~EVisInitElements::VisInitTag;

		FVisInitEntityDesc MissingParametersDesc;
		MissingParametersDesc.Elements = UntaggedClient & ~EVisInitElements::VisualizationParameters;
		MissingParametersDesc.Handler = Handler;

		FVisInitEntityDesc MissingRepresentationDesc;
		MissingRepresentationDesc.Elements = UntaggedClient & ~EVisInitElements::Representation;
		MissingRepresentationDesc.Handler = Handler;

		FVisInitEntityDesc MissingVisualizationDesc;
		MissingVisualizationDesc.Elements = UntaggedClient & ~EVisInitElements::Visualization;

		const FMassEntityHandle Entities[] =
		{
			CreateVisInitEntity(MissingParametersDesc),
			CreateVisInitEntity(MissingRepresentationDesc),
			CreateVisInitEntity(MissingVisualizationDesc)
		};

		for (const FMassEntityHandle Entity : Entities)
		{
			AITEST_TRUE("The reference update is expected to broadcast", BroadcastObjectRefsApplied(MakeClientProxy(Entity)));
			AITEST_FALSE("An entity the processor cannot bind is expected to defer nothing", HasPendingCommands());
			AITEST_FALSE("An entity the processor cannot bind is expected to stay untagged", HasVisInitTag(Entity));
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitRequestIgnoresEntityMissingBindingRequirementsTest
	, "System.Mass.Characters.VisInit.RequestIgnoresEntityMissingBindingRequirements", WorldTestFlags);


struct FVisInitRequestIgnoresAlreadyTaggedEntityTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		const FMassEntityHandle Entity = CreateClientCharacter(MakeKeyedHandler(MakeISKMDataAsset()));

		AITEST_TRUE("The reference update is expected to broadcast", BroadcastObjectRefsApplied(MakeClientProxy(Entity)));

		AITEST_FALSE("An entity already tagged is expected to defer nothing", HasPendingCommands());
		AITEST_TRUE("An entity already tagged is expected to keep its tag", HasVisInitTag(Entity));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitRequestIgnoresAlreadyTaggedEntityTest
	, "System.Mass.Characters.VisInit.RequestIgnoresAlreadyTaggedEntity", WorldTestFlags);


struct FVisInitRequestIgnoresNullProxyTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		UMassNetGenericProxy* const NullProxy = nullptr;
		AITEST_TRUE("The reference update is expected to broadcast", BroadcastObjectRefsApplied(NullProxy));
		AITEST_FALSE("A null proxy is expected to defer nothing", HasPendingCommands());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitRequestIgnoresNullProxyTest, "System.Mass.Characters.VisInit.RequestIgnoresNullProxy", WorldTestFlags);


struct FVisInitRequestIgnoresProxyWithoutEntityTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		AITEST_TRUE("The reference update is expected to broadcast", BroadcastObjectRefsApplied(MakeClientProxy(FMassEntityHandle())));
		AITEST_FALSE("A proxy without a client entity is expected to defer nothing", HasPendingCommands());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitRequestIgnoresProxyWithoutEntityTest
	, "System.Mass.Characters.VisInit.RequestIgnoresProxyWithoutEntity", WorldTestFlags);


struct FVisInitRequestIgnoresDestroyedEntityTest : FVisInitTestBase
{
	virtual bool InstantTest() override
	{
		FVisInitEntityDesc Desc;
		Desc.Elements &= ~EVisInitElements::VisInitTag;
		Desc.Handler = MakeKeyedHandler(MakeISKMDataAsset());
		const FMassEntityHandle DestroyedEntity = CreateVisInitEntity(Desc);
		EntityManager->DestroyEntity(DestroyedEntity);

		AITEST_TRUE("The reference update is expected to broadcast", BroadcastObjectRefsApplied(MakeClientProxy(DestroyedEntity)));

		AITEST_FALSE("A proxy whose entity was destroyed is expected to defer nothing", HasPendingCommands());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitRequestIgnoresDestroyedEntityTest
	, "System.Mass.Characters.VisInit.RequestIgnoresDestroyedEntity", WorldTestFlags);


struct FVisInitTemplateAddsTagOnClientTest : FVisInitTemplateTestBase
{
	virtual bool InstantTest() override
	{
		// The trait has no fallback mesh configured.
		GetTestRunner().AddExpectedErrorPlain(TEXT("needs a fallback SKM asset set up"), EAutomationExpectedErrorFlags::Contains, ExpectedOnce);

		const FMassElementBitSet Elements = BuildVisualizationTraitTemplateElements();

		AITEST_TRUE("Setup: the template is expected to carry the visualization fragment"
			, Elements.Contains<FMassCharacterVisualizationFragment>());
		AITEST_TRUE("A client template is expected to carry the visualization init tag", Elements.Contains<FMassCharacterClientVisInitTag>());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitTemplateAddsTagOnClientTest, "System.Mass.Characters.VisInit.TemplateAddsTagOnClient", WorldTestFlags);


struct FVisInitTemplateOmitsTagOnServerTest : FVisInitTemplateTestBase
{
	FVisInitTemplateOmitsTagOnServerTest()
	{
		WorldNetMode = NM_DedicatedServer;
	}

	virtual bool InstantTest() override
	{
		const FMassElementBitSet Elements = BuildVisualizationTraitTemplateElements();

		AITEST_TRUE("Setup: the template is expected to carry the visualization fragment"
			, Elements.Contains<FMassCharacterVisualizationFragment>());
		AITEST_FALSE("A server template is expected to omit the visualization init tag", Elements.Contains<FMassCharacterClientVisInitTag>());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisInitTemplateOmitsTagOnServerTest, "System.Mass.Characters.VisInit.TemplateOmitsTagOnServer", WorldTestFlags);


struct FVisInitProcessorRegistrationTest : FAITestBase
{
	virtual bool InstantTest() override
	{
		const UMassCharacterVisInitProcessor* const Processor = GetDefault<UMassCharacterVisInitProcessor>();
		const FMassProcessorExecutionOrder& ExecutionOrder = Processor->GetExecutionOrder();

		AITEST_TRUE("The processor is expected to run on clients"
			, EnumHasAnyFlags(Processor->GetExecutionFlags(GetTransientPackage()), EProcessorExecutionFlags::Client));
		AITEST_TRUE("The processor is expected to run in PrePhysics", Processor->GetProcessingPhase() == EMassProcessingPhase::PrePhysics);
		AITEST_TRUE("The processor is expected to register itself", Processor->ShouldAutoAddToGlobalList());
		AITEST_TRUE("The processor is expected to run on the game thread", Processor->DoesRequireGameThreadExecution());
		AITEST_TRUE("The processor is expected to run in the character visualization group"
			, ExecutionOrder.ExecuteInGroup == UE::Mass::ProcessorGroupNames::CharacterVisualization);
		AITEST_TRUE("The processor is expected to run after references are applied"
			, ExecutionOrder.ExecuteAfter.Contains(UMassNetClientApplyProcessor::StaticClass()->GetFName()));
		AITEST_TRUE("The processor is expected to run before the instance processor"
			, ExecutionOrder.ExecuteBefore.Contains(UMassCharacterInstanceProcessor::StaticClass()->GetFName()));
		AITEST_TRUE("The processor is expected to run before representation"
			, ExecutionOrder.ExecuteBefore.Contains(UE::Mass::ProcessorGroupNames::Representation));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FVisInitProcessorRegistrationTest, "System.Mass.Characters.VisInit.ProcessorRegistration");

} // namespace UE::MassCharacters::Tests::VisInit

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
