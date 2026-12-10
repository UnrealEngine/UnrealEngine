// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "Entity.h"
#include "HAL/IConsoleManager.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"
#include "EntityTestUtils.h"
#include "Mass/EntityFragments.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "MetaData/MeshComponentMetaData.h"
#include "MeshEntityComponent.h"
#include "MeshMassVisualization.h"
#include "Misc/EngineVersion.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "MetaData/Read/TransformComponentMetaData.h"
#include "MetaData/Compose/EntityMetaDataComposeEntityRecordLevel.h"
#include "MetaData/MeshComponentMetaDataReaders.h"
#include "MetaData/Record/EntityMetaDataRecordFormat.h"
#include "MetaData/Tests/EntityMetaDataSimulatedSave.h"
#include "TransformEntityComponent.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/PackageStructuredMetadataFormat.h"

namespace UE::EntityMetaData::Tests::MeshPackageStructuredMetadata
{
	/** The console variable that makes saving an entity write entity metadata (registered by the Entity module). */
	static const TCHAR* const PackageStructuredMetadataName = TEXT("Entity.PackageStructuredMetadataEnabled");

	/**
	 * Sets a boolean console variable for its scope (at code priority) and puts the previous value and priority back at the end. A value set
	 * with a higher priority (from the console) is left alone.
	 */
	struct FScopedBoolCVar
	{
		IConsoleVariable* Variable = nullptr;
		bool bPrevious = false;
		EConsoleVariableFlags PreviousSetBy = ECVF_SetByConstructor;

		FScopedBoolCVar(const TCHAR* InName, bool bInValue)
			: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
		{
			if (Variable != nullptr)
			{
				bPrevious = Variable->GetBool();
				PreviousSetBy = (EConsoleVariableFlags)(Variable->GetFlags() & ECVF_SetByMask);
				if (PreviousSetBy <= ECVF_SetByCode)
				{
					Variable->Set(bInValue, ECVF_SetByCode);
				}
			}
		}

		~FScopedBoolCVar()
		{
			if (Variable == nullptr)
			{
				return;
			}
			if (PreviousSetBy < ECVF_SetByCode)
			{
				// Removing the code priority value gives the variable back the value and priority of the highest one remaining
				Variable->Unset(ECVF_SetByCode);
				// A variable without priority history (a delegated one) ignores Unset: put the value back at code priority instead
				if ((Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByCode)
				{
					Variable->Set(bPrevious, ECVF_SetByCode);
				}
			}
			else if (PreviousSetBy == ECVF_SetByCode)
			{
				// Code priority holds a single value, which the constructor replaced: put it back
				Variable->Set(bPrevious, ECVF_SetByCode);
			}
		}
	};

	/**
	 * Import, export, name and soft object path tables built from live objects, standing in for a package's, to write and read
	 * structured metadata outside SavePackage. Objects inside the export package become exports, everything else imports;
	 * outers are added on demand.
	 */
	class FStandaloneTables : public FLinkerTables
	{
	public:
		explicit FStandaloneTables(const UPackage* InExportPackage)
			: ExportPackage(InExportPackage)
		{
		}

		/** Index of InObject, adding it and its outers to the tables on first use. Null for null and for the export package itself. */
		FPackageIndex MapObject(const UObject* InObject)
		{
			if (!InObject || InObject == ExportPackage)
			{
				return FPackageIndex();
			}
			if (const FPackageIndex* Found = Indices.Find(InObject))
			{
				return *Found;
			}

			const FPackageIndex OuterIndex = MapObject(InObject->GetOuter());
			FPackageIndex Result;
			if (InObject->GetPackage() == ExportPackage && !InObject->IsA<UPackage>())
			{
				FObjectExport& Export = ExportMap.AddDefaulted_GetRef();
				Export.ObjectName = InObject->GetFName();
				Export.OuterIndex = OuterIndex;
				Result = FPackageIndex::FromExport(ExportMap.Num() - 1);
			}
			else
			{
				FObjectImport& Import = ImportMap.AddDefaulted_GetRef();
				Import.ObjectName = InObject->GetFName();
				Import.OuterIndex = OuterIndex;
				Import.ClassName = InObject->GetClass()->GetFName();
				Import.ClassPackage = InObject->GetClass()->GetOutermost()->GetFName();
				Result = FPackageIndex::FromImport(ImportMap.Num() - 1);
			}
			Indices.Add(InObject, Result);
			return Result;
		}

		int32 MapSoftObjectPath(const FSoftObjectPath& InPath)
		{
			return SoftObjectPaths.AddUnique(InPath);
		}

		/** The instance number is not part of the name map. */
		int32 MapName(FName InName)
		{
			return Names.AddUnique(FName::CreateFromDisplayId(InName.GetDisplayIndex(), 0));
		}

		FName GetPackageName() const
		{
			return ExportPackage ? ExportPackage->GetFName() : NAME_None;
		}

		TArray<FSoftObjectPath> SoftObjectPaths;
		TArray<FName> Names;

	private:
		const UPackage* ExportPackage = nullptr;
		TMap<const UObject*, FPackageIndex> Indices;
	};

	/** The entry the export at InObjectPath added for InStruct, matched by object path and saved struct path; null if there is none. */
	const UE::PackageStructuredMetadata::FEntry* FindEntry(const UE::PackageStructuredMetadata::FIndex& InIndex, const FString& InObjectPath, const UScriptStruct* InStruct)
	{
		const FString StructPath = InStruct->GetStructPathName().ToString();
		return InIndex.Entries.FindByPredicate([&InIndex, &InObjectPath, &StructPath](const UE::PackageStructuredMetadata::FEntry& Entry)
		{
			return InIndex.GetObjectPathName(Entry.ObjectIndex) == InObjectPath && InIndex.GetStructPath(Entry) == StructPath;
		});
	}

	/**
	 * The composed record of InEntity, a live entity of a test world, as a reader gets it: its structured metadata gathered and built as a save
	 * would (outside a save), written and read back as a package reader reads it, and its record composed over nothing (its components over
	 * their class defaults), as composing a record with no parent level does. False, with an error added to InTest, when a step fails.
	 */
	static bool ComposeLiveEntityRecord(FAutomationTestBase& InTest, verse::entity& InEntity, FEntityMetaDataComposedRecord& OutComposed)
	{
		using namespace UE::PackageStructuredMetadata;
		FBuilder Builder;
		{
			// Called outside a save: the tests' simulated save says what is saved
			const FPackageStructuredMetadataSaveQueries SaveQueries = UE::EntityMetaData::Tests::Hooks::MakeSaveQueries();
			FPackageStructuredMetadataContext Context(&InEntity, InEntity.GetPackage(), Builder, SaveQueries);
			InEntity.GetClass()->CallGetPackageStructuredMetadata(Context);
		}
		FStandaloneTables Tables(InEntity.GetPackage());
		Builder.Build([&Tables](const UObject* Object) { return Tables.MapObject(Object); }, [&Tables](const FSoftObjectPath& Path) { return Tables.MapSoftObjectPath(Path); }, [&Tables](FName Name) { return Tables.MapName(Name); });
		TArray<uint8> Bytes;
		int64 SectionOffset = 0;
		{
			FMemoryWriter Ar(Bytes, /*bIsPersistent*/ true);
			int32 Preamble = 0;
			Ar << Preamble;
			SectionOffset = Builder.WriteTo(Ar);
		}
		FPackageFileSummary Summary;
		Summary.Tag = PACKAGE_FILE_TAG;
		Summary.SetFileVersions(GPackageFileUEVersion.FileVersionUE4, GPackageFileUEVersion.FileVersionUE5, GPackageFileLicenseeUEVersion);
		Summary.SavedByEngineVersion = FEngineVersion::Current();
		Summary.SetCustomVersionContainer(Builder.GetCustomVersions());
		FMemoryReader Reader(Bytes, /*bIsPersistent*/ true);
		FIndex Index;
		Index.Summary = &Summary;
		Index.SetTables(Tables);
		Index.SoftObjectPaths = Tables.SoftObjectPaths;
		Index.Names = Tables.Names;
		Index.PackageName = Tables.GetPackageName();
		const FEntry* RecordEntry = SectionOffset > 0 && ReadIndexAt(Reader, SectionOffset, Index) ? FindEntry(Index, InEntity.GetPathName(), FEntityMetaDataSavedRecord::StaticStruct()) : nullptr;
		FEntityMetaDataSavedRecord Record;
		if (RecordEntry == nullptr || !ReadPayload(Reader, Index, *RecordEntry, Record) || !UE::EntityMetaData::Record::PrepareLoadedRecord(Record))
		{
			InTest.AddError(FString::Printf(TEXT("The record of '%s' could not be written and read back"), *InEntity.GetPathName()));
			return false;
		}
		{
			UE::EntityMetaData::Tests::Hooks::FSimulatedSave Save(&InEntity);
			UE::EntityMetaData::Record::CollectLiveExportClasses(Save.GetContext(), InEntity, Record.Decoded.ExportClasses.Emplace());
		}
		if (!UE::EntityMetaData::Compose::ComposeEntityRecordLevel(nullptr, Record, OutComposed))
		{
			InTest.AddError(FString::Printf(TEXT("The record of '%s' does not compose"), *InEntity.GetPathName()));
			return false;
		}
		return true;
	}

	/** Every field of a Mass visualization fragment, one "Name=Value" each, for comparing two fragments whole. */
	static FString DescribeFragment(const FMassVisualizationMeshFragment& InFragment)
	{
		TArray<FString> Fields;
		for (TFieldIterator<FProperty> It(FMassVisualizationMeshFragment::StaticStruct()); It; ++It)
		{
			FString Value;
			It->ExportText_InContainer(0, Value, &InFragment, nullptr, nullptr, PPF_None);
			Fields.Add(It->GetName() + TEXT("=") + Value);
		}
		return FString::Join(Fields, TEXT(" "));
	}
}

/**
 * An entity with a transform and a static mesh component contributes its override record -- which holds the transform
 * component's local transform and the mesh component's visualization settings -- and, as the entity is the outermost of its package, the
 * package marker (FEntityMetaDataPackageMarker), and nothing else, even with custom primitive data staged: that data is set at runtime and never
 * saved with the component, so loading would not bring it back either. The record round-trips through the structured metadata
 * format with the values the mesh visualization is built from.
 *
 * Automatic tier of the entity metadata tests (root name and flags written out: their definition, UE_ENTITY_METADATA_AUTOMATIC_TESTS in
 * EntityMetaDataTestUtils.h, is in a module this one cannot include).
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPackageStructuredMetadataTest, "SceneGraph.EditorWorkflows.EntityMetaData.MeshPackageStructuredMetadata", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPackageStructuredMetadataTest::RunTest(const FString& Parameters)
{
	using namespace UE::PackageStructuredMetadata;

	// Saving an entity writes entity metadata only while the console variable Entity.PackageStructuredMetadataEnabled is on
	const UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::FScopedBoolCVar PackageStructuredMetadata{ UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::PackageStructuredMetadataName, true };

	FEntityTestHelpers::FEntityTestContext TestContext;
	UWorld* World = TestContext.TestWorld;

	UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
	UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

	verse::entity* Entity = NewObject<verse::entity>(World);
	ON_SCOPE_EXIT
	{
		FEntityTestHelpers::RemoveTedsEntityData(Entity);
		FEntityAutomationAccess::Shutdown(Entity, World);
		UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
		UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
	};

	// Components are constructed detached and configured before the batched add, like the Mass transform stress does, but not
	// transient: the record holds no component its package's save would leave out
	verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None);
	verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(Entity, NAME_None);
	verse::mesh* MeshAsset = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transient);
	MeshAsset->SetAssetPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
	MeshComponent->Mesh.Init(MeshAsset, MeshComponent);
	MeshComponent->SetCastShadow(false);
	MeshComponent->SetTranslucencySortPriority(7);
	MeshComponent->GetCustomPrimitiveDataForWrite()->Data = { 0.25f, 0.5f, 0.75f, 1.0f };

	TArray<TNotNull<verse::component*>, TInlineAllocator<2>> ComponentsToAdd;
	ComponentsToAdd.Add(TransformComponent);
	ComponentsToAdd.Add(MeshComponent);
	Entity->AddComponentsNative(ComponentsToAdd);

	// A root entity, so local equals global; the record stores the local transform (see transform_component::GetLocalTransformVerseName)
	const FTransform LocalTransform(FRotator(0.0, 90.0, 0.0), FVector(100.0, 200.0, 300.0), FVector(2.0));
	TransformComponent->SetGlobalFTransform(LocalTransform);
	UTEST_TRUE("Root entity: local transform equals the one set", TransformComponent->GetLocalFTransformDirect().Equals(LocalTransform));

	const UStaticMesh* CubeMesh = Cast<UStaticMesh>(MeshComponent->GetUEAsset());
	UTEST_NOT_NULL("The mesh component resolved its static mesh", CubeMesh);

	// Gather what SavePackage would gather for this export
	FBuilder Builder;
	{
		// Called outside a save: the tests' simulated save says what is saved
		const FPackageStructuredMetadataSaveQueries SaveQueries = UE::EntityMetaData::Tests::Hooks::MakeSaveQueries();
		FPackageStructuredMetadataContext Context(Entity, Entity->GetPackage(), Builder, SaveQueries);
		Entity->GetClass()->CallGetPackageStructuredMetadata(Context);
	}
	UTEST_EQUAL("Only the override record and the package marker were contributed", Builder.Num(), 2);

	// Map objects, soft paths and names to table indices the way SavePackage's linker would, then write the structured metadata
	// behind a preamble and read it back the way a package reader would
	UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::FStandaloneTables Tables(Entity->GetPackage());
	const int32 NumBuilt = Builder.Build([&Tables](const UObject* Object) { return Tables.MapObject(Object); }, [&Tables](const FSoftObjectPath& Path) { return Tables.MapSoftObjectPath(Path); }, [&Tables](FName Name) { return Tables.MapName(Name); });
	UTEST_EQUAL("Both map to an export", NumBuilt, 2);
	TArray<uint8> Bytes;
	int64 SectionOffset = 0;
	{
		FMemoryWriter Ar(Bytes, /*bIsPersistent*/ true);
		int32 Preamble = 0;
		Ar << Preamble;
		SectionOffset = Builder.WriteTo(Ar);
	}
	UTEST_TRUE("The structured metadata was written", SectionOffset > 0);

	FPackageFileSummary Summary;
	Summary.Tag = PACKAGE_FILE_TAG;
	Summary.SetFileVersions(GPackageFileUEVersion.FileVersionUE4, GPackageFileUEVersion.FileVersionUE5, GPackageFileLicenseeUEVersion);
	Summary.SavedByEngineVersion = FEngineVersion::Current();
	Summary.SetCustomVersionContainer(Builder.GetCustomVersions());

	FMemoryReader Reader(Bytes, /*bIsPersistent*/ true);
	FIndex Index;
	Index.Summary = &Summary;
	Index.SetTables(Tables);
	Index.SoftObjectPaths = Tables.SoftObjectPaths;
	Index.Names = Tables.Names;
	Index.PackageName = Tables.GetPackageName();
	UTEST_TRUE("The index was read", ReadIndexAt(Reader, SectionOffset, Index));
	UTEST_EQUAL("The index holds every payload", Index.Entries.Num(), 2);
	UTEST_NOT_NULL("Package marker entry", UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::FindEntry(Index, Entity->GetPathName(), FEntityMetaDataPackageMarker::StaticStruct()));

	const FString EntityPath = Entity->GetPathName();

	// Read the record as a reader reads it: a record with no parent level is resolved over nothing (the record's components over their
	// class defaults), as composing such a record does.
	FEntityMetaDataSavedRecord ReadGenerated;
	FEntityMetaDataComposedRecord ComposedGenerated;
	const FEntry* RecordEntry = UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::FindEntry(Index, EntityPath, FEntityMetaDataSavedRecord::StaticStruct());
	UTEST_NOT_NULL("Override record entry", RecordEntry);
	UTEST_TRUE("Override record payload read", ReadPayload(Reader, Index, *RecordEntry, ReadGenerated));
	UTEST_TRUE("The record is in the current format", UE::EntityMetaData::Record::PrepareLoadedRecord(ReadGenerated));
	// The classes of what the record lists are not in its bytes: the scan takes them from the package's export table, here from the objects
	// the package would save
	{
		UE::EntityMetaData::Tests::Hooks::FSimulatedSave Save(Entity);
		UE::EntityMetaData::Record::CollectLiveExportClasses(Save.GetContext(), *Entity, ReadGenerated.Decoded.ExportClasses.Emplace());
	}
	UTEST_TRUE("Every component of the record resolves", UE::EntityMetaData::Compose::ComposeEntityRecordLevel(nullptr, ReadGenerated, ComposedGenerated));

	FEntityMetaDataTransformComponentValues ReadTransform;
	UTEST_TRUE("The record holds the transform component", UE::EntityMetaData::Read::BuildTransformComponentValues(ComposedGenerated, ReadTransform));
	UTEST_TRUE("The record holds the local transform", ReadTransform.LocalTransform.Equals(LocalTransform));
	UTEST_FALSE("No origin is set", ReadTransform.bOriginSet);

	FEntityMetaDataMeshComponentValues ReadVisualization;
	UTEST_TRUE("The record holds the mesh component", UE::EntityMetaData::Read::BuildMeshComponentValues(ComposedGenerated, ReadVisualization));
	UTEST_TRUE("The values built from the record are visible", ReadVisualization.IsVisible());
	UTEST_FALSE("The values built from the record carry the authored CastShadow", ReadVisualization.CastShadow);
	UTEST_EQUAL("The values built from the record carry the authored sort priority", ReadVisualization.TranslucencySortPriority, int64(7));

	// The mesh follows from the component's class in content, where Verse generates one class per mesh asset. This plain
	// mesh_component has its mesh set at runtime, which content cannot do (Mesh is not a var), so the metadata names the
	// class default's mesh instead.
	// A plain mesh_component's class default names a mesh of its own, so the comparison is not of two empty paths; when that mesh is not the
	// cube set at runtime, the record must not name the cube either
	const FSoftObjectPath ClassDefaultMesh(GetDefault<verse::mesh_component>()->GetUEAsset());
	AddInfo(FString::Printf(TEXT("A plain mesh_component's class default names the mesh '%s'."), *ClassDefaultMesh.ToString()));
	UTEST_FALSE("A plain mesh_component's class default names a mesh", ClassDefaultMesh.IsNull());
	UTEST_EQUAL("A plain mesh_component's mesh from the record is its class default's", UE::EntityMetaData::Read::GetMeshAssetPathFromRecord(ComposedGenerated), ClassDefaultMesh);
	if (ClassDefaultMesh != FSoftObjectPath(CubeMesh))
	{
		UTEST_NOT_EQUAL("The record does not name the mesh set at runtime", UE::EntityMetaData::Read::GetMeshAssetPathFromRecord(ComposedGenerated), FSoftObjectPath(CubeMesh));
	}

	UTEST_NULL("No custom primitive data fragment entry", UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::FindEntry(Index, EntityPath, FMassCustomPrimitiveDataFragment::StaticStruct()));


	return true;
}

/**
 * UE::SceneGraph::MeshVisualization::BuildMassVisualization, the one conversion to the Mass fragment of the live path and of the metadata,
 * against expected values: on an FEntityMetaDataMeshComponentValues with every field away from its default, every fragment field the template sets
 * comes from its property, LightingChannels from the three channel bools, HiddenInGame is set by an invisible mesh, and every other
 * fragment field keeps the default fragment's value. A side-by-side comparison of the live path and the metadata cannot see a fault inside
 * the template, which both run.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassVisualizationTemplateTest, "SceneGraph.EditorWorkflows.EntityMetaData.MassVisualization.ExpectedValues", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMassVisualizationTemplateTest::RunTest(const FString& Parameters)
{
	FEntityMetaDataMeshComponentValues Values;
	Values.TranslucencySortPriority = 7;
	Values.HiddenInGame = true;
	Values.CastShadow = false;
	Values.CastShadowAsTwoSided = true;
	Values.CastHiddenShadow = true;
	Values.CastFarShadow = true;
	Values.CastInsetShadow = true;
	Values.CastContactShadow = false;
	Values.AffectDynamicIndirectLighting = false;
	Values.AffectIndirectLightingWhileHidden = true;
	Values.ReceivesDecals = false;
	Values.NeverDistanceCull = true;
	Values.MaxDrawDistance = 5000.0;
	Values.RenderCustomDepth = true;
	Values.CustomDepthStencilValue = 42;
	Values.AffectedByLightingChannel0 = false;
	Values.AffectedByLightingChannel1 = true;
	Values.AffectedByLightingChannel2 = true;
	Values.VisibleInReflections = false;
	Values.VisibleInRayTracing = false;
	Values.EvaluateWorldPositionOffset = false;
	Values.WorldPositionOffsetDisableDistanceInternal = 1500;

	const FMassVisualizationMeshFragment Default;
	FMassVisualizationMeshFragment Fragment;
	UE::SceneGraph::MeshVisualization::BuildMassVisualization(Values, Fragment);
	TestTrue(TEXT("HiddenInGame"), Fragment.HiddenInGame);
	TestFalse(TEXT("CastShadow"), Fragment.CastShadow);
	TestTrue(TEXT("CastShadowAsTwoSided"), Fragment.CastShadowAsTwoSided);
	TestTrue(TEXT("CastHiddenShadow"), Fragment.CastHiddenShadow);
	TestFalse(TEXT("AffectDynamicIndirectLighting"), Fragment.AffectDynamicIndirectLighting);
	TestTrue(TEXT("AffectIndirectLightingWhileHidden"), Fragment.AffectIndirectLightingWhileHidden);
	TestFalse(TEXT("ReceivesDecals"), Fragment.ReceivesDecals);
	TestEqual(TEXT("TranslucencySortPriority"), Fragment.TranslucencySortPriority, 7);
	TestTrue(TEXT("NeverDistanceCull"), Fragment.NeverDistanceCull);
	TestEqual(TEXT("MaxDrawDistance is 0 under NeverDistanceCull"), Fragment.MaxDrawDistance, 0.0f);
	TestTrue(TEXT("CastFarShadow"), Fragment.CastFarShadow);
	TestTrue(TEXT("CastInsetShadow"), Fragment.CastInsetShadow);
	TestFalse(TEXT("CastContactShadow"), Fragment.CastContactShadow);
	TestTrue(TEXT("RenderCustomDepth"), Fragment.RenderCustomDepth);
	TestEqual(TEXT("CustomDepthStencilValue"), Fragment.CustomDepthStencilValue, int64(42));
	TestTrue(TEXT("LightingChannels from the three channels"), !Fragment.LightingChannels.bChannel0 && Fragment.LightingChannels.bChannel1 && Fragment.LightingChannels.bChannel2);
	TestFalse(TEXT("VisibleInReflections"), Fragment.VisibleInReflections);
	TestFalse(TEXT("VisibleInRayTracing"), Fragment.VisibleInRayTracing);
	TestFalse(TEXT("EvaluateWorldPositionOffset"), Fragment.EvaluateWorldPositionOffset);
	TestEqual(TEXT("WorldPositionOffsetDisableDistance is 0 when EvaluateWorldPositionOffset is false"), Fragment.WorldPositionOffsetDisableDistance, 0);

	// Every other field keeps the default fragment's value
	static const TSet<FName> SetByTheTemplate = { TEXT("HiddenInGame"), TEXT("CastShadow"), TEXT("CastShadowAsTwoSided"), TEXT("CastHiddenShadow"), TEXT("AffectDynamicIndirectLighting"), TEXT("AffectIndirectLightingWhileHidden"), TEXT("ReceivesDecals"), TEXT("TranslucencySortPriority"), TEXT("NeverDistanceCull"), TEXT("MaxDrawDistance"), TEXT("CastFarShadow"), TEXT("CastInsetShadow"), TEXT("CastContactShadow"), TEXT("RenderCustomDepth"), TEXT("CustomDepthStencilValue"), TEXT("LightingChannels"), TEXT("VisibleInReflections"), TEXT("VisibleInRayTracing"), TEXT("EvaluateWorldPositionOffset"), TEXT("WorldPositionOffsetDisableDistance") };
	for (TFieldIterator<FProperty> It(FMassVisualizationMeshFragment::StaticStruct()); It; ++It)
	{
		if (!SetByTheTemplate.Contains(It->GetFName()))
		{
			TestTrue(*FString::Printf(TEXT("%s keeps the default fragment's value"), *It->GetName()), It->Identical_InContainer(&Fragment, &Default));
		}
	}

	// An invisible mesh is not drawn: the fragment's HiddenInGame is set although the HiddenInGame property is off
	Values.HiddenInGame = false;
	Values.VisibleInternal = false;
	FMassVisualizationMeshFragment Invisible;
	UE::SceneGraph::MeshVisualization::BuildMassVisualization(Values, Invisible);
	TestTrue(TEXT("An invisible mesh: HiddenInGame"), Invisible.HiddenInGame);

	// A sort priority out of int32's range wraps
	Values.TranslucencySortPriority = int64(MAX_int32) + 5;
	FMassVisualizationMeshFragment Wrapped;
	UE::SceneGraph::MeshVisualization::BuildMassVisualization(Values, Wrapped);
	TestEqual(TEXT("A sort priority out of range wraps"), Wrapped.TranslucencySortPriority, static_cast<int32>(int64(MAX_int32) + 5));

	// Without NeverDistanceCull the fragment takes MaxDrawDistance, and a negative value sets no limit
	Values.NeverDistanceCull = false;
	FMassVisualizationMeshFragment Culled;
	UE::SceneGraph::MeshVisualization::BuildMassVisualization(Values, Culled);
	TestEqual(TEXT("MaxDrawDistance"), Culled.MaxDrawDistance, 5000.0f);
	Values.MaxDrawDistance = -100.0;
	FMassVisualizationMeshFragment Negative;
	UE::SceneGraph::MeshVisualization::BuildMassVisualization(Values, Negative);
	TestEqual(TEXT("A negative MaxDrawDistance sets no limit"), Negative.MaxDrawDistance, 0.0f);

	// With EvaluateWorldPositionOffset enabled, WorldPositionOffsetDisableDistance passes through and clamps to [0, MAX_int32]
	Values.EvaluateWorldPositionOffset = true;
	Values.WorldPositionOffsetDisableDistanceInternal = 1500;
	FMassVisualizationMeshFragment EnabledWpoDist;
	UE::SceneGraph::MeshVisualization::BuildMassVisualization(Values, EnabledWpoDist);
	TestEqual(TEXT("WorldPositionOffsetDisableDistance when EvaluateWorldPositionOffset is true"), EnabledWpoDist.WorldPositionOffsetDisableDistance, 1500);
	Values.WorldPositionOffsetDisableDistanceInternal = -250;
	FMassVisualizationMeshFragment NegativeWpoDist;
	UE::SceneGraph::MeshVisualization::BuildMassVisualization(Values, NegativeWpoDist);
	TestEqual(TEXT("A negative WorldPositionOffsetDisableDistance sets no limit"), NegativeWpoDist.WorldPositionOffsetDisableDistance, 0);
	Values.WorldPositionOffsetDisableDistanceInternal = int64(MAX_int32) + 100;
	FMassVisualizationMeshFragment ClampedWpoDist;
	UE::SceneGraph::MeshVisualization::BuildMassVisualization(Values, ClampedWpoDist);
	TestEqual(TEXT("An oversized WorldPositionOffsetDisableDistance saturates to MAX_int32"), ClampedWpoDist.WorldPositionOffsetDisableDistance, MAX_int32);
	return true;
}

/**
 * The Mass fragment a consumer builds from metadata (BuildMassVisualization of BuildMeshComponentValues) equals the one the live Mass path
 * builds from the live component (BuildMassVisualization of the component), field by field over the whole fragment:
 *   - a mesh with every recorded visualization property away from its class default (so that a getter that stops returning its property
 *     shows), channel 0 cleared and channels 1 and 2 set, a sort priority out of int32's range;
 *   - an invisible mesh (HiddenInGame set by the visibility);
 *   - a mesh with no override at all (the values the readers start from, the class defaults).
 * And the metadata's values are the live component's (ReadLiveMeshComponentValues), MeshAsset aside.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMassVisualizationMatchesLivePathTest, "SceneGraph.EditorWorkflows.EntityMetaData.MassVisualization.MatchesLivePath", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMassVisualizationMatchesLivePathTest::RunTest(const FString& Parameters)
{
	const UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::FScopedBoolCVar PackageStructuredMetadata{ UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::PackageStructuredMetadataName, true };
	FEntityTestHelpers::FEntityTestContext TestContext;
	UWorld* World = TestContext.TestWorld;
	UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
	UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);
	TArray<verse::entity*> Entities;
	ON_SCOPE_EXIT
	{
		for (verse::entity* Entity : Entities)
		{
			FEntityTestHelpers::RemoveTedsEntityData(Entity);
			FEntityAutomationAccess::Shutdown(Entity, World);
		}
		UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
		UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
	};

	enum class ECase : uint8 { EveryProperty, Invisible, DrawDistance, NoOverride };
	for (const ECase Case : { ECase::EveryProperty, ECase::Invisible, ECase::DrawDistance, ECase::NoOverride })
	{
		const TCHAR* Label = Case == ECase::EveryProperty ? TEXT("Every property") : Case == ECase::Invisible ? TEXT("Invisible") : Case == ECase::DrawDistance ? TEXT("Draw distance") : TEXT("No override");
		verse::entity* Entity = NewObject<verse::entity>(World);
		Entities.Add(Entity);
		verse::transform_component* TransformComponent = NewObject<verse::transform_component>(Entity, NAME_None);
		verse::mesh_component* Mesh = NewObject<verse::mesh_component>(Entity, NAME_None);
		verse::mesh* MeshAsset = NewObject<verse::mesh>(Mesh, NAME_None, RF_Transient);
		MeshAsset->SetAssetPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
		Mesh->Mesh.Init(MeshAsset, Mesh);
		const verse::mesh_component& Defaults = *GetDefault<verse::mesh_component>();
		if (Case == ECase::EveryProperty)
		{
			Mesh->SetTranslucencySortPriority(int64(MAX_int32) + 9);
			Mesh->SetAffectDynamicIndirectLighting(!Defaults.GetAffectDynamicIndirectLighting());
			Mesh->SetAffectIndirectLightingWhileHidden(!Defaults.GetAffectIndirectLightingWhileHidden());
			Mesh->SetCastShadow(!Defaults.GetCastShadow());
			Mesh->SetCastShadowAsTwoSided(!Defaults.GetCastShadowAsTwoSided());
			Mesh->SetCastHiddenShadow(!Defaults.GetCastHiddenShadow());
			Mesh->SetCastFarShadow(!Defaults.GetCastFarShadow());
			Mesh->SetCastInsetShadow(!Defaults.GetCastInsetShadow());
			Mesh->SetCastContactShadow(!Defaults.GetCastContactShadow());
			Mesh->SetHiddenInGame(!Defaults.GetHiddenInGame());
			Mesh->SetNeverDistanceCull(!Defaults.GetNeverDistanceCull());
			Mesh->SetMaxDrawDistance(Defaults.GetMaxDrawDistance() + 2500.0);
			Mesh->SetReceivesDecals(!Defaults.GetReceivesDecals());
			Mesh->SetRenderCustomDepth(!Defaults.GetRenderCustomDepth());
			Mesh->SetCustomDepthStencilValue(Defaults.GetCustomDepthStencilValue() + 3);
			Mesh->SetAffectedByLightingChannel0(false);
			Mesh->SetAffectedByLightingChannel1(true);
			Mesh->SetAffectedByLightingChannel2(true);
			Mesh->SetVisibleInReflections(!Defaults.GetVisibleInReflections());
			Mesh->SetVisibleInRayTracing(!Defaults.GetVisibleInRayTracing());
			Mesh->SetEvaluateWorldPositionOffset(!Defaults.GetEvaluateWorldPositionOffset());
			Mesh->SetWorldPositionOffsetDisableDistance(Defaults.GetWorldPositionOffsetDisableDistance() + 1500);
		}
		else if (Case == ECase::Invisible)
		{
			Mesh->SetIsVisible(Eaccessor{}, false);
		}
		else if (Case == ECase::DrawDistance)
		{
			// NeverDistanceCull stays off and EvaluateWorldPositionOffset stays on, so the fragments hold the nonzero distances
			Mesh->SetMaxDrawDistance(Defaults.GetMaxDrawDistance() + 2500.0);
			Mesh->SetWorldPositionOffsetDisableDistance(Defaults.GetWorldPositionOffsetDisableDistance() + 1500);
		}
		TArray<TNotNull<verse::component*>, TInlineAllocator<2>> ComponentsToAdd;
		ComponentsToAdd.Add(TransformComponent);
		ComponentsToAdd.Add(Mesh);
		Entity->AddComponentsNative(ComponentsToAdd);

		FEntityMetaDataComposedRecord Composed;
		if (!UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::ComposeLiveEntityRecord(*this, *Entity, Composed))
		{
			continue;
		}
		FEntityMetaDataMeshComponentValues MetaData;
		if (!TestTrue(*FString::Printf(TEXT("%s: the metadata has the mesh component's values"), Label), UE::EntityMetaData::Read::BuildMeshComponentValues(Composed, MetaData)))
		{
			continue;
		}
		FEntityMetaDataMeshComponentValues Live;
		UE::EntityMetaData::Read::ReadLiveMeshComponentValues(*Mesh, Live);
		Live.MeshAsset = MetaData.MeshAsset;
		TestTrue(*FString::Printf(TEXT("%s: the metadata's values are the live component's"), Label), FEntityMetaDataMeshComponentValues::StaticStruct()->CompareScriptStruct(&MetaData, &Live, PPF_None));

		FMassVisualizationMeshFragment FromMetaData;
		UE::SceneGraph::MeshVisualization::BuildMassVisualization(MetaData, FromMetaData);
		FMassVisualizationMeshFragment FromLive;
		UE::SceneGraph::MeshVisualization::BuildMassVisualization(*Mesh, FromLive);
		TestEqual(*FString::Printf(TEXT("%s: the fragment from metadata is the live path's"), Label), UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::DescribeFragment(FromMetaData), UE::EntityMetaData::Tests::MeshPackageStructuredMetadata::DescribeFragment(FromLive));
		if (Case == ECase::Invisible)
		{
			TestTrue(TEXT("Invisible: the fragment is hidden"), FromMetaData.HiddenInGame);
		}
	}
	return true;
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
