// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PrefabTestBase.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AutoRTFM.h"
#include "AssetRegistry/PackageReader.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "ISolarisModule.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/PackageSegment.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "EntityPrefabConcreteSpecifierTests"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

namespace FPrefabTests
{

// The Verse asset manifest emits the <concrete> specifier from the prefab metadata tag on FAssetData that comes either
// from the package header on disk or from the loaded UEntityPrefab. Both sources have to agree or the manifest changes
// with load order.
BEGIN_DEFINE_DERIVED_SPEC(FEntityPrefabConcreteSpecifierTestsFixture, FPrefabTestsBaseFixture,
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// A byte copy of MaterialsTest/Prefab_MaterialsTest as saved by an engine older than bIsConcreteAtLastSave, so the
	// asset inside keeps that name. A resave would store the property and write a newer engine changelist, and the
	// restore specs have to fail instead of silently covering nothing.
	static constexpr uint32 PreFixEngineChangelist = 58106155;
	static constexpr const TCHAR* LegacyConcretePrefabPackage = TEXT("/EntityFrameworkTests/ConcreteSpecifier/Prefab_LegacyConcrete_DoNotResave");
	static constexpr const TCHAR* LegacyConcretePrefabAssetName = TEXT("Prefab_MaterialsTest");

	static constexpr const TCHAR* TempPackageRoot = TEXT("/Temp/EntityPrefabConcreteSpecifierTests/");

	FString SavedPackageName;
	FString SavedPackageFilename;
	TArray<FString> TempPackageFilenames;

	// What the asset registry reports for a prefab that is loaded
	static bool ReadIsConcreteFromLoadedPrefab(const UEntityPrefab* Prefab, bool& bOutIsConcrete)
	{
		const FAssetData AssetData = IAssetRegistry::Get()->GetAssetByObjectPath(FSoftObjectPath(Prefab), /*bIncludeOnlyOnDiskAssets*/ false);

		FEntityPrefabMetaData MetaData;
		if (!AssetData.IsValid() || !FEntityPrefabMetaData::TryReadFromAssetData(AssetData, MetaData))
		{
			return false;
		}
		bOutIsConcrete = MetaData.bIsConcrete;
		return true;
	}

	// What the asset registry reports for a prefab that is not loaded
	static bool ReadIsConcreteFromPackageFile(const FString& PackageFilename, bool& bOutIsConcrete)
	{
		IAssetRegistry::FLoadPackageRegistryData Header;
		IAssetRegistry::Get()->LoadPackageRegistryData(PackageFilename, Header);

		const FAssetData* PrefabAssetData = Header.Data.FindByPredicate([](const FAssetData& AssetData) { return AssetData.AssetClassPath == UEntityPrefab::StaticClass()->GetClassPathName(); });
		FEntityPrefabMetaData MetaData;
		if (!PrefabAssetData || !FEntityPrefabMetaData::TryReadFromAssetData(*PrefabAssetData, MetaData))
		{
			return false;
		}
		bOutIsConcrete = MetaData.bIsConcrete;
		return true;
	}

	static uint32 ReadSavedByEngineChangelist(const FString& PackageFilename)
	{
		FPackageReader Reader;
		return Reader.OpenPackageFile(PackageFilename) ? Reader.GetPackageFileSummary().SavedByEngineVersion.GetChangelist() : 0;
	}

	bool ReadIsConcreteFromSavedPackage(bool& bOutIsConcrete) const
	{
		return ReadIsConcreteFromPackageFile(SavedPackageFilename, bOutIsConcrete);
	}

	bool SavePrefab() const
	{
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		SaveArgs.bWarnOfLongFilename = false;
		SaveArgs.bSlowTask = false;
		return UPackage::SavePackage(BasePrefab->GetOutermost(), BasePrefab, *SavedPackageFilename, SaveArgs);
	}

	// Loads a package file under the temp root, which the asset registry never scans, so PostLoad runs on a prefab
	// that came from disk
	UEntityPrefab* LoadTempPackage(const FString& PackageName, const FString& PrefabName)
	{
		UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_None);
		UEntityPrefab* Prefab = Package ? FindObject<UEntityPrefab>(Package, *PrefabName) : nullptr;
		if (Prefab)
		{
			CreatedPrefabs.Add(Prefab);
		}
		return Prefab;
	}

	FString MakeTempPackageName(const FString& Name)
	{
		const FString PackageName = TempPackageRoot + Name + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		TempPackageFilenames.Add(FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()));
		return PackageName;
	}

	void DeleteTempPackageFiles()
	{
		for (const FString& Filename : TempPackageFilenames)
		{
			IFileManager::Get().Delete(*Filename, false, false, true);
		}
		TempPackageFilenames.Empty();
	}

	static FString LegacyPrefabFilename(const TCHAR* PackageName)
	{
		return FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	}

	// Adds a component whose RequiredInt has no value, which makes the generated class stop being concrete
	static void AddComponentWithUnsetProperty(verse::entity* CDO)
	{
		UE::SceneGraphAPI::AddComponent(CDO, NewObject<verse::unset_property_component>(CDO, TEXT("UnsetPropertyComponent"), RF_Transactional | RF_Public | RF_ArchetypeObject));
	}

END_DEFINE_DERIVED_SPEC(FEntityPrefabConcreteSpecifierTestsFixture)

void FEntityPrefabConcreteSpecifierTestsFixture::Define()
{
	Describe("Entity", [this]()
	{
		Describe("Concrete specifier", [this]()
		{
			AfterEach([this]()
			{
				DeleteTempPackageFiles();
				ObjectTools::ForceDeleteObjects(CreatedPrefabs, false);
				CreatedPrefabs.Empty();
			});

			Describe("of a new prefab", [this]()
			{
				BeforeEach([this]()
				{
					GCObject = MakeUnique<FPrefabTestsGCObject>(this);

					TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
					World = TestContext->TestWorld;

					verse::entity* LocalInstance = nullptr;
					CreateSimplePrefab(BasePrefab, LocalInstance);
					CreatedPrefabs.Add(BasePrefab);

					SavedPackageName = MakeTempPackageName(BasePrefab->GetName());
					SavedPackageFilename = TempPackageFilenames.Last();
				});

				AfterEach([this]()
				{
					SavedPackageFilename.Empty();
					SavedPackageName.Empty();

					World = nullptr;
					TestContext.Reset();
					BasePrefab = nullptr;

					GCObject->AddReferencedObjectsOrConfirmNull(nullptr);
					GCObject.Reset();
				});

				It("is reported from the generated class until the first save", [this]()
				{
					bool bIsConcreteBeforeSave = false;
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag on a never-saved prefab."), ReadIsConcreteFromLoadedPrefab(BasePrefab, bIsConcreteBeforeSave));

					ENTITY_TEST_TRUE(TEXT("Expecting the prefab to save."), SavePrefab());

					bool bIsConcreteOnDisk = false;
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag in the saved package."), ReadIsConcreteFromSavedPackage(bIsConcreteOnDisk));
					ENTITY_TEST_TRUE(TEXT("Expecting a prefab with every property set to be concrete."), bIsConcreteOnDisk);
					ENTITY_TEST_EQUAL(TEXT("Expecting the never-saved prefab to have reported the value its first save wrote."), bIsConcreteBeforeSave, bIsConcreteOnDisk);
				});

				It("is reported the same from the saved package and from the loaded prefab", [this]()
				{
					ENTITY_TEST_TRUE(TEXT("Expecting the prefab to save."), SavePrefab());

					bool bIsConcreteOnDisk = false;
					bool bIsConcreteInMemory = false;
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag in the saved package."), ReadIsConcreteFromSavedPackage(bIsConcreteOnDisk));
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag on the loaded prefab."), ReadIsConcreteFromLoadedPrefab(BasePrefab, bIsConcreteInMemory));
					ENTITY_TEST_TRUE(TEXT("Expecting a prefab with every property set to be saved as concrete."), bIsConcreteOnDisk);
					ENTITY_TEST_EQUAL(TEXT("Expecting the loaded prefab to report the saved value."), bIsConcreteInMemory, bIsConcreteOnDisk);
				});

				It("keeps the saved value until the prefab is saved again", [this]()
				{
					ENTITY_TEST_TRUE(TEXT("Expecting the prefab to save."), SavePrefab());

					MutatePrefab(BasePrefab, &AddComponentWithUnsetProperty);

					bool bIsConcreteInMemory = false;
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag on the loaded prefab."), ReadIsConcreteFromLoadedPrefab(BasePrefab, bIsConcreteInMemory));
					ENTITY_TEST_TRUE(TEXT("Expecting the modified prefab to keep reporting the saved value."), bIsConcreteInMemory);

					ENTITY_TEST_TRUE(TEXT("Expecting the prefab to save again."), SavePrefab());

					bool bIsConcreteOnDisk = true;
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag in the saved package."), ReadIsConcreteFromSavedPackage(bIsConcreteOnDisk));
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag on the loaded prefab."), ReadIsConcreteFromLoadedPrefab(BasePrefab, bIsConcreteInMemory));
					ENTITY_TEST_FALSE(TEXT("Expecting a prefab with an unset property to be saved as not concrete."), bIsConcreteOnDisk);
					ENTITY_TEST_EQUAL(TEXT("Expecting the loaded prefab to report the saved value."), bIsConcreteInMemory, bIsConcreteOnDisk);
				});

				It("survives saving and loading the prefab", [this]()
				{
					ENTITY_TEST_TRUE(TEXT("Expecting the prefab to save."), SavePrefab());

					UEntityPrefab* Reloaded = LoadTempPackage(SavedPackageName, BasePrefab->GetName());
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the saved prefab to load as its own package."), Reloaded);

					bool bIsConcreteOnDisk = false;
					bool bIsConcreteReloaded = false;
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag in the saved package."), ReadIsConcreteFromSavedPackage(bIsConcreteOnDisk));
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag on the reloaded prefab."), ReadIsConcreteFromLoadedPrefab(Reloaded, bIsConcreteReloaded));
					ENTITY_TEST_TRUE(TEXT("Expecting a prefab with every property set to be saved as concrete."), bIsConcreteOnDisk);
					ENTITY_TEST_EQUAL(TEXT("Expecting the reloaded prefab to report the saved value."), bIsConcreteReloaded, bIsConcreteOnDisk);
					ENTITY_TEST_EQUAL(TEXT("Expecting the reloaded prefab to hold the saved value."), Reloaded->IsConcrete(), bIsConcreteOnDisk);
				});

				It("survives a change, a second save and a load", [this]()
				{
					ENTITY_TEST_TRUE(TEXT("Expecting the prefab to save."), SavePrefab());
					MutatePrefab(BasePrefab, &AddComponentWithUnsetProperty);
					ENTITY_TEST_TRUE(TEXT("Expecting the prefab to save again."), SavePrefab());

					UEntityPrefab* Reloaded = LoadTempPackage(SavedPackageName, BasePrefab->GetName());
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the saved prefab to load as its own package."), Reloaded);

					bool bIsConcreteOnDisk = true;
					bool bIsConcreteReloaded = true;
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag in the saved package."), ReadIsConcreteFromSavedPackage(bIsConcreteOnDisk));
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag on the reloaded prefab."), ReadIsConcreteFromLoadedPrefab(Reloaded, bIsConcreteReloaded));
					ENTITY_TEST_FALSE(TEXT("Expecting a prefab with an unset property to be saved as not concrete."), bIsConcreteOnDisk);
					ENTITY_TEST_EQUAL(TEXT("Expecting the reloaded prefab to report the saved value."), bIsConcreteReloaded, bIsConcreteOnDisk);
					ENTITY_TEST_EQUAL(TEXT("Expecting the reloaded prefab to hold the saved value."), Reloaded->IsConcrete(), bIsConcreteOnDisk);
				});
			});

			Describe("of a prefab saved before the value was stored", [this]()
			{
				It("is restored from the header the asset registry scanned", [this]()
				{
					const FString LegacyPrefabPath = FString(LegacyConcretePrefabPackage) + TEXT(".") + LegacyConcretePrefabAssetName;
					UEntityPrefab* LegacyPrefab = LoadObject<UEntityPrefab>(nullptr, *LegacyPrefabPath);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the legacy prefab to load."), LegacyPrefab);

					bool bIsConcreteOnDisk = false;
					bool bIsConcreteInMemory = false;
					const uint32 SavedByEngineChangelist = ReadSavedByEngineChangelist(LegacyPrefabFilename(LegacyConcretePrefabPackage));
					ENTITY_TEST_TRUE(TEXT("Expecting Prefab_LegacyConcrete_DoNotResave to be saved by an engine older than bIsConcreteAtLastSave. It was resaved, so restore it from Perforce."),
						SavedByEngineChangelist != 0 && SavedByEngineChangelist < PreFixEngineChangelist);
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag in the legacy package."), ReadIsConcreteFromPackageFile(LegacyPrefabFilename(LegacyConcretePrefabPackage), bIsConcreteOnDisk));
					ENTITY_TEST_TRUE(TEXT("Expecting the legacy header to say concrete so the restore has something to prove."), bIsConcreteOnDisk);
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag on the loaded legacy prefab."), ReadIsConcreteFromLoadedPrefab(LegacyPrefab, bIsConcreteInMemory));
					ENTITY_TEST_EQUAL(TEXT("Expecting the loaded legacy prefab to report the header value."), bIsConcreteInMemory, bIsConcreteOnDisk);
				});

				It("is restored from the header of a package the asset registry has not scanned", [this]()
				{
					const FString PrefabName = LegacyConcretePrefabAssetName;
					const FString CopyPackageName = MakeTempPackageName(FPackageName::GetShortName(LegacyConcretePrefabPackage));
					ENTITY_TEST_EQUAL(TEXT("Expecting the legacy package file to copy under the temp root."), IFileManager::Get().Copy(*TempPackageFilenames.Last(), *LegacyPrefabFilename(LegacyConcretePrefabPackage)), (uint32)COPY_OK);

					bool bIsConcreteOnDisk = false;
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag in the copied package."), ReadIsConcreteFromPackageFile(TempPackageFilenames.Last(), bIsConcreteOnDisk));
					ENTITY_TEST_TRUE(TEXT("Expecting the copied header to say concrete so the restore has something to prove."), bIsConcreteOnDisk);

					UEntityPrefab* CopiedPrefab = LoadTempPackage(CopyPackageName, PrefabName);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the copied legacy prefab to load."), CopiedPrefab);

					bool bIsConcreteInMemory = false;
					ENTITY_TEST_TRUE(TEXT("Expecting the metadata tag on the loaded copy."), ReadIsConcreteFromLoadedPrefab(CopiedPrefab, bIsConcreteInMemory));
					ENTITY_TEST_EQUAL(TEXT("Expecting the loaded copy to report the header value."), bIsConcreteInMemory, bIsConcreteOnDisk);
				});

#if WITH_VERSE_COMPILER
				// The prefab class line only appears in the manifest of a plugin with scene graph reflection enabled.
				// BaseEntityPrefab lives in one, and its header predates bIsConcreteAtLastSave with bIsConcrete=True.
				It("gives the same asset manifest before and after the prefab is loaded", [this]()
				{
					const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("VerseAssetTests"));
					if (!Plugin || !Plugin->IsEnabled())
					{
						AddInfo(TEXT("VerseAssetTests is not enabled in this project, so there is no scene graph prefab manifest to compare."));
						return;
					}

					const TCHAR* PrefabPackage = TEXT("/VerseAssetTests/Prefabs/BaseEntityPrefab");
					const FSoftObjectPath PrefabPath(FTopLevelAssetPath(PrefabPackage, *FPackageName::GetShortName(PrefabPackage)));

					IAssetRegistry& AssetRegistry = *IAssetRegistry::Get();
					AssetRegistry.ScanPathsSynchronous({ FPackageName::GetLongPackagePath(PrefabPackage) });
					ISolarisModule& Solaris = ISolarisModule::Get();

					// What the manifest sees while the prefab is still unloaded. Manifest generation cannot run inside a
					// transaction, so it runs in the open.
					const FAssetData ScannedAssetData = AssetRegistry.GetAssetByObjectPath(PrefabPath, /*bIncludeOnlyOnDiskAssets*/ true);
					ENTITY_TEST_TRUE(TEXT("Expecting the asset registry to have scanned the legacy prefab."), ScannedAssetData.IsValid());
					TOptional<ISolarisModule::FAssetManifestResult> ScannedManifest;
					UE_AUTORTFM_OPEN
					{
						ScannedManifest = Solaris.GenerateAssetManifest(ScannedAssetData);
					};
					ENTITY_TEST_TRUE(TEXT("Expecting a manifest for the unloaded legacy prefab."), ScannedManifest.IsSet());
					ENTITY_TEST_TRUE(TEXT("Expecting the unloaded legacy prefab's manifest to declare the class <concrete> like its header."), FCStringAnsi::Strstr(ScannedManifest->Manifest.AsCString(), "<concrete>") != nullptr);

					// What the manifest sees once the prefab is loaded
					UObject* LoadedPrefab = ScannedAssetData.GetAsset();
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the legacy prefab to load."), LoadedPrefab);
					TOptional<ISolarisModule::FAssetManifestResult> LoadedManifest;
					UE_AUTORTFM_OPEN
					{
						LoadedManifest = Solaris.GenerateAssetManifest(FAssetData(LoadedPrefab));
					};
					ENTITY_TEST_TRUE(TEXT("Expecting a manifest for the loaded legacy prefab."), LoadedManifest.IsSet());
					ENTITY_TEST_TRUE(TEXT("Expecting the same manifest for the legacy prefab whether it is loaded or not."), FCStringAnsi::Strcmp(LoadedManifest->Manifest.AsCString(), ScannedManifest->Manifest.AsCString()) == 0);
				});
#endif // WITH_VERSE_COMPILER
			});
		});
	});
}

} // namespace FPrefabTests

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR

#undef LOCTEXT_NAMESPACE
