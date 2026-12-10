// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "CookPackageSplitter.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "Streaming/EntityStreamingCellAsset.h"

#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/ArchiveCookData.h"
#include "Serialization/ArchiveProxy.h"
#include "Serialization/BasePackageWriter.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Tasks/TickingPipe.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/ObjectResource.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

#define TEST_NAME_ROOT "System.Engine.EntityStreaming"

namespace EntityStreamingTests
{

/** In-memory ICookedPackageWriter for cook-save unit tests; performs no disk I/O and is safe for concurrent saves. */
class FNullCookedPackageWriter final : public FBaseCookedPackageWriter
{
public:
	virtual void BeginPackage(const FBeginPackageInfo& Info) override {}
	virtual void CommitPackage(FCommitPackageInfo&& Info) override {}
	virtual void WritePackageData(const FPackageInfo& Info, FLargeMemoryWriter& ExportsArchive, const TArray<FFileRegion>& FileRegions) override
	{
		FScopeLock Lock(&BytesLock);
		SavedPackageBytes.Add(Info.PackageName, TArray64<uint8>(ExportsArchive.GetData(), ExportsArchive.TotalSize()));
	}
	virtual void WriteBulkDataPayloadInfo(FName PackageName, FBulkDataPayloadInfo&& PayloadInfo) override {}
	virtual void WriteAdditionalFile(const FAdditionalFileInfo& Info, const FIoBuffer& FileData) override {}
	virtual void WriteLinkerAdditionalData(const FLinkerAdditionalDataInfo& Info, const FIoBuffer& Data, const TArray<FFileRegion>& FileRegions) override {}
	virtual void WritePackageTrailer(const FPackageTrailerInfo& Info, const FIoBuffer& Data) override {}

	virtual void Initialize(const FCookInfo& Info) override {}
	virtual void SetCooker(UE::PackageWriter::Private::ICookerInterface* CookerInterface) override {}
	virtual void BeginCook(const FCookInfo& Info) override {}
	virtual void EndCook(const FCookInfo& Info) override {}
	virtual void PopulateOplog(const FAssetRegistryState& PreviousState, int32& OutNumPackagesInOplog) override { OutNumPackagesInOplog = 0; }
	virtual void UpdateLastReferenceDateAndPruneStaleOps(UE::Cook::Artifact::FUpdateOplogPackagesContext& OplogContext) override {}
	virtual TArray<FName> GetOplogPackageNames() override { return {}; }
	virtual FCbObject GetOplogAttachment(FName PackageName, FUtf8StringView AttachmentKey) override { return FCbObject(); }
	virtual void GetOplogAttachments(TArrayView<FName> PackageNames, TArrayView<FUtf8StringView> AttachmentKeys,
		TUniqueFunction<void(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)>&& Callback) override {}
	virtual void GetBaseGameOplogAttachments(TArrayView<FName> PackageNames, TArrayView<FUtf8StringView> AttachmentKeys,
		TUniqueFunction<void(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)>&& Callback) override {}
	virtual ECommitStatus GetCommitStatus(FName PackageName) override { return ECommitStatus::NotCommitted; }
	virtual void RemoveCookedPackages(TArrayView<const FName> PackageNamesToRemove) override {}
	virtual void RemoveCookedPackages() override {}
	virtual EPackageWriterResult BeginCacheForCookedPlatformData(FBeginCacheForCookedPlatformDataInfo& Info) override { return EPackageWriterResult::Success; }
	virtual TFuture<FCbObject> WriteMPCookMessageForPackage(FName PackageName) override { return MakeFulfilledPromise<FCbObject>(FCbObject()).GetFuture(); }
	virtual bool TryReadMPCookMessageForPackage(FName PackageName, FCbObjectView Message) override { return true; }
	virtual TMap<FName, TRefCountPtr<FPackageHashes>>& GetPackageHashes() override { return PackageHashes; }
	virtual EIoErrorCode TryGetOplogEntry(FUtf8StringView KeyName, FCbObject& OutEntry) override { OutEntry = FCbObject(); return EIoErrorCode::NotFound; }

	bool ContainsExportedObject(FName PackageName, FName ObjectName) const
	{
		FScopeLock Lock(&BytesLock);
		const TArray64<uint8>* Bytes = SavedPackageBytes.Find(PackageName);
		if (!Bytes || Bytes->IsEmpty())
		{
			return false;
		}

		FMemoryReaderView Reader(MakeMemoryView(Bytes->GetData(), Bytes->Num()));
		FPackageFileSummary Summary;
		Reader << Summary;
		if (Reader.IsError() || Summary.Tag != PACKAGE_FILE_TAG || Summary.NameCount < 0 || Summary.ExportCount < 0)
		{
			return false;
		}

		Reader.SetUEVer(Summary.GetFileVersionUE());
		Reader.SetLicenseeUEVer(Summary.GetFileVersionLicenseeUE());
		Reader.SetCustomVersions(Summary.GetCustomVersionContainer());
		Reader.SetFilterEditorOnly((Summary.GetPackageFlags() & PKG_FilterEditorOnly) != 0);

		class FNameMapReaderProxy final : public FArchiveProxy
		{
		public:
			explicit FNameMapReaderProxy(FArchive& InInner)
				: FArchiveProxy(InInner)
			{
			}

			bool ReadNameMap(const FPackageFileSummary& InSummary)
			{
				Seek(InSummary.NameOffset);
				NameMap.Reserve(InSummary.NameCount);
				FNameEntrySerialized NameEntry(ENAME_LinkerConstructor);
				for (int32 Index = 0; Index < InSummary.NameCount; ++Index)
				{
					*this << NameEntry;
					if (IsError())
					{
						return false;
					}
					NameMap.Emplace(FName(NameEntry).GetDisplayIndex());
				}
				return true;
			}

			virtual FArchive& operator<<(FName& OutName) override
			{
				int32 NameIndex = 0;
				int32 Number = 0;
				*this << NameIndex << Number;
				if (NameMap.IsValidIndex(NameIndex))
				{
					OutName = FName::CreateFromDisplayId(NameMap[NameIndex], Number);
				}
				else
				{
					OutName = NAME_None;
					SetCriticalError();
				}
				return *this;
			}

		private:
			TArray<FNameEntryId> NameMap;
		};

		FNameMapReaderProxy NameMapReader(Reader);
		if (!NameMapReader.ReadNameMap(Summary))
		{
			return false;
		}

		NameMapReader.Seek(Summary.ExportOffset);
		for (int32 ExportIndex = 0; ExportIndex < Summary.ExportCount; ++ExportIndex)
		{
			FObjectExport Export;
			NameMapReader << Export;
			if (NameMapReader.IsError())
			{
				return false;
			}
			if (Export.ObjectName == ObjectName)
			{
				return true;
			}
		}

		return false;
	}

private:
	mutable FCriticalSection BytesLock;
	TMap<FName, TArray64<uint8>> SavedPackageBytes;
	TMap<FName, TRefCountPtr<FPackageHashes>> PackageHashes;
};

/** Finds a target platform without editor-only data so PKG_EditorOnly external packages are excluded by PackageHarvester. */
static const ITargetPlatform* FindCookTargetPlatform()
{
	const TArray<ITargetPlatform*>& Platforms = GetTargetPlatformManagerRef().GetTargetPlatforms();
	for (const ITargetPlatform* Platform : Platforms)
	{
		if (Platform && !Platform->HasEditorOnlyData())
		{
			return Platform;
		}
	}
	return nullptr;
}

static FString MakeUniqueTestPackageName(const TCHAR* Prefix)
{
	return FString::Printf(TEXT("/Temp/%s_%s"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

static UPackage* CreateTestPackage(const TCHAR* Prefix)
{
	const FString PackageName = MakeUniqueTestPackageName(Prefix);
	UPackage* Package = CreatePackage(*PackageName);
	Package->SetLoadedPath(FPackagePath::FromPackageNameChecked(PackageName));
	Package->MarkAsFullyLoaded();
	return Package;
}

static verse::entity* CreateMapRootEntity(UPackage* MapPackage)
{
	// In a real map, LevelEntity lives under a concrete public UWorld; a top-level package object must be
	// concrete and RF_Public so subobjects marked with RF_GeneratePublicHash can be legally imported by cell packages.
	UObject* MapOuter = NewObject<UEntityStreamingCellAsset>(MapPackage, TEXT("MapOuter"), RF_Public);
	verse::entity* MapRoot = NewObject<verse::entity>(MapOuter, TEXT("MapRoot"));
	MapRoot->SetSaveOwnedEntitiesAsExternalFiles(true);
	return MapRoot;
}

static UEntityStreamingCellAsset* CreateCellAssetForEntities(UPackage* OwnerPackage, UPackage*& OutCellPackage, TArrayView<verse::entity* const> CellEntities)
{
	const FString GeneratedPackageName = ICookPackageSplitter::ConstructGeneratedPackageName(
		*OwnerPackage->GetName(), *FGuid::NewGuid().ToString(EGuidFormats::Base36Encoded));
	OutCellPackage = CreatePackage(*GeneratedPackageName);
	OutCellPackage->SetLoadedPath(FPackagePath::FromPackageNameChecked(GeneratedPackageName));
	OutCellPackage->SetPersistentGuid(OwnerPackage->GetPersistentGuid());
	OutCellPackage->SetPackageFlags(PKG_CookGenerated);
	OutCellPackage->MarkAsFullyLoaded();

	UEntityStreamingCellAsset* CellAsset = NewObject<UEntityStreamingCellAsset>(OutCellPackage, NAME_None, RF_Public);
	CellAsset->Entities.Reserve(CellEntities.Num());

	for (verse::entity* CellEntity : CellEntities)
	{
		CellEntity->SetExternalPackage(OutCellPackage);
		CellEntity->GetOuter()->SetFlags(RF_GeneratePublicHash);
		CellEntity->RemoveFromParent();
		CellAsset->Entities.Add(CellEntity);
	}

	return CellAsset;
}

static FSavePackageResultStruct CookSaveCellAsset(UEntityStreamingCellAsset* CellAsset, const ITargetPlatform* TargetPlatform, TArray<FName>* OutRequiredNamesPresent = nullptr, TArray<FName> RequiredNames = {})
{
	UPackage* Package = CellAsset->GetPackage();
	const FString Filename = FPaths::ProjectSavedDir() / TEXT("Temp/EntityStreamingCellCookTests") / FPaths::GetBaseFilename(Package->GetName()) + TEXT(".uasset");
	FArchiveCookContext ArchiveCookContext(Package, UE::Cook::ECookType::ByTheBook, UE::Cook::ECookingDLC::No, TargetPlatform, nullptr);
	FArchiveCookData CookData(*TargetPlatform, ArchiveCookContext);
	FNullCookedPackageWriter* PackageWriter = new FNullCookedPackageWriter();
	FSavePackageContext SavePackageContext(TargetPlatform, PackageWriter); // Owns and deletes PackageWriter.
	PackageWriter->BeginPackage(ICookedPackageWriter::FBeginPackageInfo{ Package->GetFName(), Filename });

	FSavePackageArgs SaveArgs;
	SaveArgs.ArchiveCookData = &CookData;
	SaveArgs.TopLevelFlags = RF_Public;
	SaveArgs.bWarnOfLongFilename = false;
	SaveArgs.bSlowTask = false;
	SaveArgs.SavePackageContext = &SavePackageContext;

	FSavePackageResultStruct Result = UPackage::Save(Package, CellAsset, *Filename, SaveArgs);
	if (OutRequiredNamesPresent)
	{
		for (FName Name : RequiredNames)
		{
			if (PackageWriter->ContainsExportedObject(Package->GetFName(), Name))
			{
				OutRequiredNamesPresent->Add(Name);
			}
		}
	}
	return Result;
}

/** Creates an OFPE UEntityPrefab with CDO children Door -> Handle and sibling Window, all externally packaged with PKG_EditorOnly. */
struct FTestOFPEPrefabFixture
{
	UPackage* PrefabPackage = nullptr;
	UEntityPrefab* Prefab = nullptr;
	UBlueprintGeneratedClass* PrefabClass = nullptr;
	verse::entity* CDO = nullptr;
	verse::entity* DoorTemplate = nullptr;
	verse::entity* HandleTemplate = nullptr;
	verse::entity* WindowTemplate = nullptr;

	~FTestOFPEPrefabFixture()
	{
		if (PrefabClass)
		{
			PrefabClass->ClearFlags(RF_Standalone);
		}
		if (Prefab)
		{
			Prefab->ClearFlags(RF_Standalone);
		}
	}

	bool Init(FAutomationTestBase& Test)
	{
		const FString UniqueSuffix = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
		const FString PrefabName = FString::Printf(TEXT("TestOFPEHouse_%s"), *UniqueSuffix);
		PrefabPackage = CreateTestPackage(*PrefabName);

		Prefab = NewObject<UEntityPrefab>(PrefabPackage, FName(*PrefabName), RF_Public | RF_Standalone);
		PrefabClass = NewObject<UBlueprintGeneratedClass>(PrefabPackage, FName(*(PrefabName + TEXT("_C"))), RF_Public | RF_Standalone);
		PrefabClass->SetSuperStruct(verse::entity::StaticClass());
		PrefabClass->ClassFlags |= (verse::entity::StaticClass()->ClassFlags & CLASS_Inherit) | CLASS_CompiledFromBlueprint | CLASS_HasInstancedReference;
		PrefabClass->ClassGeneratedBy = Prefab;
		PrefabClass->Bind();
		PrefabClass->StaticLink(true);
		PrefabClass->AssembleReferenceTokenStream();
		Prefab->GeneratedClass = PrefabClass;

		if (!Test.TestNotNull(TEXT("Created UEntityPrefab"), Prefab)
			|| !Test.TestNotNull(TEXT("Prefab GeneratedClass"), Prefab->GeneratedClass.Get()))
		{
			return false;
		}

		CDO = Cast<verse::entity>(Prefab->GeneratedClass->GetDefaultObject());
		if (!Test.TestNotNull(TEXT("Prefab entity CDO"), CDO))
		{
			return false;
		}

		CDO->SetSaveOwnedEntitiesAsExternalFiles(true);

		DoorTemplate = UE::SceneGraphAPI::CreateEntity(CDO, verse::entity::StaticClass(), TEXT("Door"));
		DoorTemplate->SetSaveOwnedEntitiesAsExternalFiles(true);
		HandleTemplate = UE::SceneGraphAPI::CreateEntity(DoorTemplate, verse::entity::StaticClass(), TEXT("Handle"));
		WindowTemplate = UE::SceneGraphAPI::CreateEntity(CDO, verse::entity::StaticClass(), TEXT("Window"));

		PrefabClass->UpdateCustomPropertyListForPostConstruction();

		return Test.TestTrue(TEXT("DoorTemplate is externally packaged"), DoorTemplate->IsPackageExternal())
			&& Test.TestTrue(TEXT("DoorTemplate external package is PKG_EditorOnly"), DoorTemplate->GetExternalPackage()->HasAnyPackageFlags(PKG_EditorOnly))
			&& Test.TestTrue(TEXT("HandleTemplate is externally packaged"), HandleTemplate->IsPackageExternal())
			&& Test.TestTrue(TEXT("WindowTemplate is externally packaged"), WindowTemplate->IsPackageExternal())
			&& Test.TestFalse(TEXT("DoorTemplate is not itself a CDO"), DoorTemplate->HasAnyFlags(RF_ClassDefaultObject));
	}
};

static verse::entity* FindChildByPrefix(verse::entity* Parent, const TCHAR* Prefix)
{
	for (TNonNullPtr<verse::entity> Child : Parent->GetEntities())
	{
		if (Child->GetName().StartsWith(Prefix))
		{
			return Child;
		}
	}
	return nullptr;
}

/**
 * Case 1: OFPE inner entities inside a streaming cell package must have their PKG_EditorOnly external packages
 * detached during cook save and reattached afterwards, while the cell root entity keeps its CookGeneratedPackage.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingCellAssetCookSaveInnerOFPETest,
	TEST_NAME_ROOT ".CellAsset.CookSaveDetachesInnerOFPEEntities",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingCellAssetCookSaveInnerOFPETest::RunTest(const FString& Parameters)
{
	const ITargetPlatform* TargetPlatform = FindCookTargetPlatform();
	if (!TestNotNull(TEXT("Non-editor cook target platform"), TargetPlatform))
	{
		return false;
	}

	UPackage* MapPackage = CreateTestPackage(TEXT("EntityStreamingMapOFPE"));
	verse::entity* MapRoot = CreateMapRootEntity(MapPackage);

	verse::entity* Parent = UE::SceneGraphAPI::CreateEntity(MapRoot, verse::entity::StaticClass(), TEXT("Parent"));
	Parent->SetSaveOwnedEntitiesAsExternalFiles(true);
	verse::entity* InnerChild = UE::SceneGraphAPI::CreateEntity(Parent, verse::entity::StaticClass(), TEXT("InnerChild"));
	InnerChild->SetSaveOwnedEntitiesAsExternalFiles(true);
	verse::entity* GrandChild = UE::SceneGraphAPI::CreateEntity(InnerChild, verse::entity::StaticClass(), TEXT("GrandChild"));

	UPackage* InnerChildExternalPackage = InnerChild->GetExternalPackage();
	UPackage* GrandChildExternalPackage = GrandChild->GetExternalPackage();
	if (!TestNotNull(TEXT("InnerChild external package"), InnerChildExternalPackage)
		|| !TestTrue(TEXT("InnerChild external package is PKG_EditorOnly"), InnerChildExternalPackage->HasAnyPackageFlags(PKG_EditorOnly))
		|| !TestNotNull(TEXT("GrandChild external package"), GrandChildExternalPackage))
	{
		return false;
	}

	UPackage* CellPackage = nullptr;
	UEntityStreamingCellAsset* CellAsset = CreateCellAssetForEntities(MapPackage, CellPackage, { Parent });

	// Verify PreSaveRoot / PostSaveRoot detachment state directly.
	{
		FObjectSaveContextData SaveContextData;
		SaveContextData.TargetPlatform = TargetPlatform;
		SaveContextData.CookType = UE::Cook::ECookType::ByTheBook;
		SaveContextData.CookingDLC = UE::Cook::ECookingDLC::No;

		CellAsset->PreSaveRoot(FObjectPreSaveRootContext(SaveContextData));
		TestTrue(TEXT("Cell root keeps its CookGeneratedPackage during PreSaveRoot"), Parent->IsPackageExternal() && Parent->GetExternalPackage() == CellPackage);
		TestFalse(TEXT("InnerChild external package is detached during PreSaveRoot"), InnerChild->IsPackageExternal());
		TestEqual(TEXT("InnerChild resolves to CellPackage while detached"), InnerChild->GetPackage(), CellPackage);
		TestFalse(TEXT("GrandChild external package is detached during PreSaveRoot"), GrandChild->IsPackageExternal());
		TestEqual(TEXT("GrandChild resolves to CellPackage while detached"), GrandChild->GetPackage(), CellPackage);

		CellAsset->PostSaveRoot(FObjectPostSaveRootContext(SaveContextData));
		TestTrue(TEXT("Cell root still has CookGeneratedPackage after PostSaveRoot"), Parent->IsPackageExternal() && Parent->GetExternalPackage() == CellPackage);
		TestTrue(TEXT("InnerChild external package is reattached after PostSaveRoot"), InnerChild->IsPackageExternal() && InnerChild->GetExternalPackage() == InnerChildExternalPackage);
		TestTrue(TEXT("GrandChild external package is reattached after PostSaveRoot"), GrandChild->IsPackageExternal() && GrandChild->GetExternalPackage() == GrandChildExternalPackage);
	}

	// Verify full cook save through UPackage::Save / PackageHarvester and confirm all 3 entities were written.
	TArray<FName> PresentNames;
	const FSavePackageResultStruct Result = CookSaveCellAsset(CellAsset, TargetPlatform, &PresentNames, { Parent->GetFName(), InnerChild->GetFName(), GrandChild->GetFName() });
	TestTrue(TEXT("Cook-saving cell package with OFPE inner entities succeeds"), Result.IsSuccessful());
	TestEqual(TEXT("Parent, InnerChild, and GrandChild were all serialized into the cell package"), PresentNames.Num(), 3);
	TestTrue(TEXT("Cell root still points to CellPackage after cook save"), Parent->IsPackageExternal() && Parent->GetExternalPackage() == CellPackage);
	TestTrue(TEXT("InnerChild external package is restored after cook save"), InnerChild->IsPackageExternal() && InnerChild->GetExternalPackage() == InnerChildExternalPackage);
	TestTrue(TEXT("GrandChild external package is restored after cook save"), GrandChild->IsPackageExternal() && GrandChild->GetExternalPackage() == GrandChildExternalPackage);

	return true;
}

/**
 * Case 2a & 2b: OFPE prefab archetypes referenced by cell entities (both prefab root instances and discrete prefab
 * children whose GetArchetype() is a non-CDO subobject of the prefab CDO) must be detached during cook save.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingCellAssetCookSavePrefabArchetypesTest,
	TEST_NAME_ROOT ".CellAsset.CookSaveDetachesOFPEPrefabArchetypes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingCellAssetCookSavePrefabArchetypesTest::RunTest(const FString& Parameters)
{
	const ITargetPlatform* TargetPlatform = FindCookTargetPlatform();
	if (!TestNotNull(TEXT("Non-editor cook target platform"), TargetPlatform))
	{
		return false;
	}

	FTestOFPEPrefabFixture PrefabFixture;
	if (!PrefabFixture.Init(*this))
	{
		return false;
	}

	UPackage* MapPackage = CreateTestPackage(TEXT("EntityStreamingMapPrefab"));
	verse::entity* MapRoot = CreateMapRootEntity(MapPackage);

	// Instantiate the prefab in the map; DoorInstance is an inherited child whose archetype is Default__House_C:Door.
	verse::entity* HouseInstance = UE::SceneGraphAPI::CreateEntity(MapRoot, PrefabFixture.Prefab->GeneratedClass.Get(), TEXT("HouseInstance"));
	verse::entity* DoorInstance = FindChildByPrefix(HouseInstance, TEXT("Door"));
	if (!TestNotNull(TEXT("Instantiated Door child on HouseInstance"), DoorInstance))
	{
		return false;
	}
	TestEqual(TEXT("DoorInstance outer is HouseInstance"), DoorInstance->GetOuter(), static_cast<UObject*>(HouseInstance));
	TestEqual(TEXT("DoorInstance archetype is DoorTemplate (non-CDO)"), DoorInstance->GetArchetype(), static_cast<UObject*>(PrefabFixture.DoorTemplate));

	// Also add a non-inherited level child under HouseInstance to test outer-chain prefab detachment.
	verse::entity* AddedLamp = UE::SceneGraphAPI::CreateEntity(HouseInstance, verse::entity::StaticClass(), TEXT("Lamp"));

	// Split HouseInstance into Cell 1, discrete prefab child DoorInstance into Cell 2, and AddedLamp into Cell 3.
	UPackage* Cell1Package = nullptr;
	UEntityStreamingCellAsset* Cell1Asset = CreateCellAssetForEntities(MapPackage, Cell1Package, { HouseInstance });

	UPackage* Cell2Package = nullptr;
	UEntityStreamingCellAsset* Cell2Asset = CreateCellAssetForEntities(MapPackage, Cell2Package, { DoorInstance });

	UPackage* Cell3Package = nullptr;
	UEntityStreamingCellAsset* Cell3Asset = CreateCellAssetForEntities(MapPackage, Cell3Package, { AddedLamp });

	// Sub-case 2a: Prefab root instance in Cell 1.
	{
		TArray<FName> PresentNames;
		const FSavePackageResultStruct Result = CookSaveCellAsset(Cell1Asset, TargetPlatform, &PresentNames, { HouseInstance->GetFName() });
		TestTrue(TEXT("Cook-saving Cell 1 (prefab root instance) succeeds"), Result.IsSuccessful());
		TestEqual(TEXT("HouseInstance was serialized into Cell 1"), PresentNames.Num(), 1);
		TestTrue(TEXT("DoorTemplate reattached after Cell 1 save"), PrefabFixture.DoorTemplate->IsPackageExternal());
		TestTrue(TEXT("HandleTemplate reattached after Cell 1 save"), PrefabFixture.HandleTemplate->IsPackageExternal());
		TestTrue(TEXT("WindowTemplate reattached after Cell 1 save"), PrefabFixture.WindowTemplate->IsPackageExternal());
	}

	// Sub-case 2b: Discrete prefab child in Cell 2 (GetArchetype() is Default__House_C:Door, NOT a CDO).
	{
		FObjectSaveContextData SaveContextData;
		SaveContextData.TargetPlatform = TargetPlatform;
		SaveContextData.CookType = UE::Cook::ECookType::ByTheBook;
		SaveContextData.CookingDLC = UE::Cook::ECookingDLC::No;

		Cell2Asset->PreSaveRoot(FObjectPreSaveRootContext(SaveContextData));
		TestFalse(TEXT("DoorTemplate detached during Cell 2 PreSaveRoot"), PrefabFixture.DoorTemplate->IsPackageExternal());
		TestFalse(TEXT("HandleTemplate detached during Cell 2 PreSaveRoot"), PrefabFixture.HandleTemplate->IsPackageExternal());
		TestFalse(TEXT("Sibling WindowTemplate detached during Cell 2 PreSaveRoot"), PrefabFixture.WindowTemplate->IsPackageExternal());
		Cell2Asset->PostSaveRoot(FObjectPostSaveRootContext(SaveContextData));

		TArray<FName> PresentNames;
		const FSavePackageResultStruct Result = CookSaveCellAsset(Cell2Asset, TargetPlatform, &PresentNames, { DoorInstance->GetFName() });
		TestTrue(TEXT("Cook-saving Cell 2 (discrete prefab child) succeeds"), Result.IsSuccessful());
		TestEqual(TEXT("DoorInstance was serialized into Cell 2"), PresentNames.Num(), 1);
		TestTrue(TEXT("DoorTemplate reattached after Cell 2 save"), PrefabFixture.DoorTemplate->IsPackageExternal());
		TestTrue(TEXT("HandleTemplate reattached after Cell 2 save"), PrefabFixture.HandleTemplate->IsPackageExternal());
		TestTrue(TEXT("WindowTemplate reattached after Cell 2 save"), PrefabFixture.WindowTemplate->IsPackageExternal());
	}

	// Sub-case 2c: Non-inherited level child whose outer is a prefab instance in Cell 3.
	{
		TArray<FName> PresentNames;
		const FSavePackageResultStruct Result = CookSaveCellAsset(Cell3Asset, TargetPlatform, &PresentNames, { AddedLamp->GetFName() });
		TestTrue(TEXT("Cook-saving Cell 3 (non-inherited child of prefab instance) succeeds"), Result.IsSuccessful());
		TestEqual(TEXT("AddedLamp was serialized into Cell 3"), PresentNames.Num(), 1);
		TestTrue(TEXT("DoorTemplate reattached after Cell 3 save"), PrefabFixture.DoorTemplate->IsPackageExternal());
	}

	return true;
}

/**
 * Case 1b: When a cell entity's outer is an OFPE inner entity of another cell (e.g. filter-split or discrete child
 * under an atomic parent), saving the child's cell imports that outer entity and must detach its PKG_EditorOnly
 * external package while leaving the ancestor cell root's CookGeneratedPackage intact.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingCellAssetCookSaveEditorOnlyOuterTest,
	TEST_NAME_ROOT ".CellAsset.CookSaveDetachesEditorOnlyOuterEntity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingCellAssetCookSaveEditorOnlyOuterTest::RunTest(const FString& Parameters)
{
	const ITargetPlatform* TargetPlatform = FindCookTargetPlatform();
	if (!TestNotNull(TEXT("Non-editor cook target platform"), TargetPlatform))
	{
		return false;
	}

	UPackage* MapPackage = CreateTestPackage(TEXT("EntityStreamingMapOuterOFPE"));
	verse::entity* MapRoot = CreateMapRootEntity(MapPackage);

	verse::entity* GrandParent = UE::SceneGraphAPI::CreateEntity(MapRoot, verse::entity::StaticClass(), TEXT("GrandParent"));
	GrandParent->SetSaveOwnedEntitiesAsExternalFiles(true);
	verse::entity* Parent = UE::SceneGraphAPI::CreateEntity(GrandParent, verse::entity::StaticClass(), TEXT("Parent"));
	Parent->SetSaveOwnedEntitiesAsExternalFiles(true);
	verse::entity* SplitChild = UE::SceneGraphAPI::CreateEntity(Parent, verse::entity::StaticClass(), TEXT("SplitChild"));

	UPackage* ParentExternalPackage = Parent->GetExternalPackage();
	if (!TestNotNull(TEXT("Parent OFPE external package"), ParentExternalPackage)
		|| !TestTrue(TEXT("Parent external package is PKG_EditorOnly"), ParentExternalPackage->HasAnyPackageFlags(PKG_EditorOnly)))
	{
		return false;
	}

	// GrandParent (with inner entity Parent) is in Cell 1; SplitChild is in Cell 2.
	UPackage* Cell1Package = nullptr;
	UEntityStreamingCellAsset* Cell1Asset = CreateCellAssetForEntities(MapPackage, Cell1Package, { GrandParent });

	UPackage* Cell2Package = nullptr;
	UEntityStreamingCellAsset* Cell2Asset = CreateCellAssetForEntities(MapPackage, Cell2Package, { SplitChild });

	TArray<FName> PresentNames;
	const FSavePackageResultStruct Result = CookSaveCellAsset(Cell2Asset, TargetPlatform, &PresentNames, { SplitChild->GetFName() });
	TestTrue(TEXT("Cook-saving Cell 2 whose outer is an OFPE inner entity of Cell 1 succeeds"), Result.IsSuccessful());
	TestEqual(TEXT("SplitChild was serialized into Cell 2"), PresentNames.Num(), 1);
	TestTrue(TEXT("GrandParent kept its Cell1Package"), GrandParent->IsPackageExternal() && GrandParent->GetExternalPackage() == Cell1Package);
	TestTrue(TEXT("Parent external package is restored after Cell 2 save"), Parent->IsPackageExternal() && Parent->GetExternalPackage() == ParentExternalPackage);
	TestTrue(TEXT("SplitChild kept its Cell2Package"), SplitChild->IsPackageExternal() && SplitChild->GetExternalPackage() == Cell2Package);

	(void)Cell1Asset;
	return true;
}

/**
 * Overlapping / concurrent saves of multiple cell packages sharing the same OFPE prefab CDO
 * (UPackage::SaveConcurrent and UPackage::SaveAsync) must keep the prefab's external packages detached
 * until the last overlapping save completes.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEntityStreamingCellAssetOverlappingCookSaveTest,
	TEST_NAME_ROOT ".CellAsset.OverlappingCookSavesKeepSharedPrefabDetached",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEntityStreamingCellAssetOverlappingCookSaveTest::RunTest(const FString& Parameters)
{
	const ITargetPlatform* TargetPlatform = FindCookTargetPlatform();
	if (!TestNotNull(TEXT("Non-editor cook target platform"), TargetPlatform))
	{
		return false;
	}

	FTestOFPEPrefabFixture PrefabFixture;
	if (!PrefabFixture.Init(*this))
	{
		return false;
	}

	UPackage* MapPackage = CreateTestPackage(TEXT("EntityStreamingMapOverlap"));
	verse::entity* MapRoot = CreateMapRootEntity(MapPackage);

	verse::entity* House1 = UE::SceneGraphAPI::CreateEntity(MapRoot, PrefabFixture.Prefab->GeneratedClass.Get(), TEXT("House1"));
	verse::entity* House2 = UE::SceneGraphAPI::CreateEntity(MapRoot, PrefabFixture.Prefab->GeneratedClass.Get(), TEXT("House2"));
	verse::entity* House2Door = FindChildByPrefix(House2, TEXT("Door"));
	if (!TestNotNull(TEXT("House2 Door child"), House2Door))
	{
		return false;
	}
	TestEqual(TEXT("House2Door outer is House2"), House2Door->GetOuter(), static_cast<UObject*>(House2));
	TestEqual(TEXT("House2Door archetype is DoorTemplate"), House2Door->GetArchetype(), static_cast<UObject*>(PrefabFixture.DoorTemplate));

	UPackage* Cell1Package = nullptr;
	UEntityStreamingCellAsset* Cell1Asset = CreateCellAssetForEntities(MapPackage, Cell1Package, { House1 });

	UPackage* Cell2Package = nullptr;
	UEntityStreamingCellAsset* Cell2Asset = CreateCellAssetForEntities(MapPackage, Cell2Package, { House2Door });

	// Part A: Interleaved PreSaveRoot / PostSaveRoot (as occurs during UPackage::SaveAsync when Cell 1 finishes before Cell 2).
	{
		FObjectSaveContextData Context1;
		Context1.TargetPlatform = TargetPlatform;
		Context1.CookType = UE::Cook::ECookType::ByTheBook;
		Context1.CookingDLC = UE::Cook::ECookingDLC::No;

		FObjectSaveContextData Context2;
		Context2.TargetPlatform = TargetPlatform;
		Context2.CookType = UE::Cook::ECookType::ByTheBook;
		Context2.CookingDLC = UE::Cook::ECookingDLC::No;

		Cell1Asset->PreSaveRoot(FObjectPreSaveRootContext(Context1));
		TestFalse(TEXT("DoorTemplate detached after Cell 1 PreSaveRoot"), PrefabFixture.DoorTemplate->IsPackageExternal());

		// An unmatched PostSaveRoot (as UPackage::SaveConcurrent emits when a package fails ValidatePackage before PreSaveRoot)
		// must not decrement Cell 1's active detachment count for the shared prefab CDO.
		Cell2Asset->PostSaveRoot(FObjectPostSaveRootContext(Context2));
		TestFalse(TEXT("DoorTemplate stays detached after unmatched Cell 2 PostSaveRoot"), PrefabFixture.DoorTemplate->IsPackageExternal());
		TestFalse(TEXT("WindowTemplate stays detached after unmatched Cell 2 PostSaveRoot"), PrefabFixture.WindowTemplate->IsPackageExternal());

		Cell2Asset->PreSaveRoot(FObjectPreSaveRootContext(Context2));
		TestFalse(TEXT("DoorTemplate still detached after Cell 2 PreSaveRoot"), PrefabFixture.DoorTemplate->IsPackageExternal());

		Cell1Asset->PostSaveRoot(FObjectPostSaveRootContext(Context1));
		TestFalse(TEXT("DoorTemplate stays detached after Cell 1 PostSaveRoot while Cell 2 is still active"), PrefabFixture.DoorTemplate->IsPackageExternal());
		TestFalse(TEXT("HandleTemplate stays detached after Cell 1 PostSaveRoot while Cell 2 is still active"), PrefabFixture.HandleTemplate->IsPackageExternal());
		TestFalse(TEXT("WindowTemplate stays detached after Cell 1 PostSaveRoot while Cell 2 is still active"), PrefabFixture.WindowTemplate->IsPackageExternal());

		Cell2Asset->PostSaveRoot(FObjectPostSaveRootContext(Context2));
		TestTrue(TEXT("DoorTemplate reattached after Cell 2 PostSaveRoot"), PrefabFixture.DoorTemplate->IsPackageExternal());
		TestTrue(TEXT("HandleTemplate reattached after Cell 2 PostSaveRoot"), PrefabFixture.HandleTemplate->IsPackageExternal());
		TestTrue(TEXT("WindowTemplate reattached after Cell 2 PostSaveRoot"), PrefabFixture.WindowTemplate->IsPackageExternal());
	}

	// Part B: Real UPackage::SaveConcurrent with both cells sharing the same OFPE prefab CDO.
	{
		const FString OutputDir = FPaths::ProjectSavedDir() / TEXT("Temp/EntityStreamingCellCookTests");
		const FString Filename1 = OutputDir / FPaths::GetBaseFilename(Cell1Package->GetName()) + TEXT(".uasset");
		const FString Filename2 = OutputDir / FPaths::GetBaseFilename(Cell2Package->GetName()) + TEXT(".uasset");

		FArchiveCookContext ArchiveCookContext(Cell1Package, UE::Cook::ECookType::ByTheBook, UE::Cook::ECookingDLC::No, TargetPlatform, nullptr);
		FArchiveCookData CookData(*TargetPlatform, ArchiveCookContext);
		FNullCookedPackageWriter* PackageWriter = new FNullCookedPackageWriter();
		FSavePackageContext SavePackageContext(TargetPlatform, PackageWriter);
		PackageWriter->BeginPackage(ICookedPackageWriter::FBeginPackageInfo{ Cell1Package->GetFName(), Filename1 });
		PackageWriter->BeginPackage(ICookedPackageWriter::FBeginPackageInfo{ Cell2Package->GetFName(), Filename2 });

		FSavePackageArgs SaveArgs;
		SaveArgs.ArchiveCookData = &CookData;
		SaveArgs.TopLevelFlags = RF_Public;
		SaveArgs.bWarnOfLongFilename = false;
		SaveArgs.bSlowTask = false;
		SaveArgs.SavePackageContext = &SavePackageContext;

		TArray<FPackageSaveInfo> PackagesToSave;
		PackagesToSave.Add({ Cell1Package, Cell1Asset, Filename1 });
		PackagesToSave.Add({ Cell2Package, Cell2Asset, Filename2 });

		TArray<FSavePackageResultStruct> Results;
		UPackage::SaveConcurrent(PackagesToSave, SaveArgs, Results);

		if (TestEqual(TEXT("SaveConcurrent produced 2 results"), Results.Num(), 2))
		{
			TestTrue(TEXT("SaveConcurrent Cell 1 succeeded"), Results[0].IsSuccessful());
			TestTrue(TEXT("SaveConcurrent Cell 2 succeeded"), Results[1].IsSuccessful());
		}
		TestTrue(TEXT("DoorTemplate reattached after SaveConcurrent"), PrefabFixture.DoorTemplate->IsPackageExternal());
		TestTrue(TEXT("HandleTemplate reattached after SaveConcurrent"), PrefabFixture.HandleTemplate->IsPackageExternal());
		TestTrue(TEXT("WindowTemplate reattached after SaveConcurrent"), PrefabFixture.WindowTemplate->IsPackageExternal());
	}

	// Part C: Real UPackage::SaveAsync overlapping both cells on worker threads.
	{
		const FString OutputDir = FPaths::ProjectSavedDir() / TEXT("Temp/EntityStreamingCellCookTests");
		const FString Filename1 = OutputDir / FPaths::GetBaseFilename(Cell1Package->GetName()) + TEXT(".uasset");
		const FString Filename2 = OutputDir / FPaths::GetBaseFilename(Cell2Package->GetName()) + TEXT(".uasset");

		FArchiveCookContext ArchiveCookContext1(Cell1Package, UE::Cook::ECookType::ByTheBook, UE::Cook::ECookingDLC::No, TargetPlatform, nullptr);
		FArchiveCookData CookData1(*TargetPlatform, ArchiveCookContext1);
		FArchiveCookContext ArchiveCookContext2(Cell2Package, UE::Cook::ECookType::ByTheBook, UE::Cook::ECookingDLC::No, TargetPlatform, nullptr);
		FArchiveCookData CookData2(*TargetPlatform, ArchiveCookContext2);

		FNullCookedPackageWriter* PackageWriter = new FNullCookedPackageWriter();
		FSavePackageContext SavePackageContext(TargetPlatform, PackageWriter);
		PackageWriter->BeginPackage(ICookedPackageWriter::FBeginPackageInfo{ Cell1Package->GetFName(), Filename1 });
		PackageWriter->BeginPackage(ICookedPackageWriter::FBeginPackageInfo{ Cell2Package->GetFName(), Filename2 });

		FSavePackageArgs SaveArgs1;
		SaveArgs1.ArchiveCookData = &CookData1;
		SaveArgs1.TopLevelFlags = RF_Public;
		SaveArgs1.bWarnOfLongFilename = false;
		SaveArgs1.bSlowTask = false;
		SaveArgs1.SavePackageContext = &SavePackageContext;

		FSavePackageArgs SaveArgs2 = SaveArgs1;
		SaveArgs2.ArchiveCookData = &CookData2;

		UE::Tasks::TTask<FSavePackageResultStruct> Task1 = UPackage::SaveAsync(Cell1Package, Cell1Asset, *Filename1, SaveArgs1);
		UE::Tasks::TTask<FSavePackageResultStruct> Task2 = UPackage::SaveAsync(Cell2Package, Cell2Asset, *Filename2, SaveArgs2);

		UE::Tasks::FTickingPipe& AsyncSavePipe = UPackage::GetAsyncSavePipe();
		while (!Task1.IsCompleted() || !Task2.IsCompleted())
		{
			AsyncSavePipe.PumpUntilIdle();
			FPlatformProcess::Sleep(0.001f);
		}

		TestTrue(TEXT("SaveAsync Cell 1 succeeded"), Task1.GetResult().IsSuccessful());
		TestTrue(TEXT("SaveAsync Cell 2 succeeded"), Task2.GetResult().IsSuccessful());
		TestTrue(TEXT("DoorTemplate reattached after SaveAsync"), PrefabFixture.DoorTemplate->IsPackageExternal());
		TestTrue(TEXT("HandleTemplate reattached after SaveAsync"), PrefabFixture.HandleTemplate->IsPackageExternal());
		TestTrue(TEXT("WindowTemplate reattached after SaveAsync"), PrefabFixture.WindowTemplate->IsPackageExternal());
	}

	return true;
}

} // namespace EntityStreamingTests

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
