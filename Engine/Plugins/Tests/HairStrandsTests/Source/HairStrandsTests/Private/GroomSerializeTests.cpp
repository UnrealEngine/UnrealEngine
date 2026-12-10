// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "Engine/Texture2D.h"
#include "GroomAsset.h"
#include "GroomGolden.h"
#include "GroomTestUtils.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/ScopedCVar.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace UE::Groom::Test
{
	static TArray<uint8> SerializeDescription(FHairDescription Description)
	{
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		Description.Serialize(Writer);
		return Bytes;
	}

	/** Loads without async PostLoad (r.HairStrands.AsyncLoad would return before the build); deletes the files it saves and frees its packages. */
	struct FSerializeFixture
	{
		TOptional<FScopedCVar<int32>> AsyncLoad;
		TArray<FString> SavedPackageNames;
		/** Created, detached and loaded: their standalone grooms would otherwise never be collected. */
		TArray<TWeakObjectPtr<UPackage>> Packages;

		void SetUp(FAutomationTestBase& Test)
		{
			AsyncLoad.Emplace(TEXT("r.HairStrands.AsyncLoad"), 0, CVarTag);
			if (!HasCVarValue(TEXT("r.HairStrands.AsyncLoad"), 0))
			{
				Test.AddError(TEXT("r.HairStrands.AsyncLoad could not be set to 0"));
			}
		}

		void TearDown()
		{
			for (const TWeakObjectPtr<UPackage>& WeakPackage : Packages)
			{
				if (UPackage* Package = WeakPackage.Get())
				{
					// An open linker keeps the file locked on Windows
					ResetLoaders(Package);
					ForEachObjectWithPackage(Package, [](UObject* Object)
					{
						Object->ClearFlags(RF_Standalone);
						Object->MarkAsGarbage();
						return true;
					});
					Package->MarkAsGarbage();
				}
			}
			Packages.Reset();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			for (const FString& PackageName : SavedPackageNames)
			{
				IFileManager::Get().Delete(*FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()), false, true, true);
			}
			SavedPackageNames.Reset();
			AsyncLoad.Reset();
		}

		UPackage* CreateTempPackage(const TCHAR* Prefix)
		{
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/HairStrandsTests/%s_%s"), Prefix, *FGuid::NewGuid().ToString()));
			Packages.Add(Package);
			return Package;
		}

		/** Saves Groom's package, moves the in-memory package out of the way and loads the file back. Null on failure. */
		UGroomAsset* SaveAndReload(UGroomAsset& Groom)
		{
			UPackage* Package = Groom.GetPackage();
			const FString PackageName = Package->GetName();
			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
			if (!UPackage::SavePackage(Package, &Groom, *FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension()), SaveArgs))
			{
				return nullptr;
			}
			SavedPackageNames.AddUnique(PackageName);

			ResetLoaders(Package);
			Package->Rename(*FString::Printf(TEXT("/Temp/HairStrandsTests/Detached_%s"), *FGuid::NewGuid().ToString()), nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
			UPackage* Loaded = LoadPackage(nullptr, *PackageName, LOAD_None);
			Packages.Add(Loaded);
			return Loaded ? FindObject<UGroomAsset>(Loaded, *Groom.GetName()) : nullptr;
		}
	};

	TEST_CLASS_WITH_FLAGS(Serialize, "Editor.Groom", GroomTestFlags)
	{
		FSerializeFixture Fixture;

		BEFORE_EACH()
		{
			Fixture.SetUp(*TestRunner);
		}

		AFTER_EACH()
		{
			Fixture.TearDown();
		}

		void CheckSameProperties(const UGroomAsset& Expected, const UGroomAsset& Actual)
		{
			// Holds the groom's own object path, which moves when the previous copy is detached
			const FName DataflowSettings(TEXT("DataflowSettings"));
			for (TFieldIterator<FProperty> It(UGroomAsset::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
			{
				if (!It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated) && It->GetFName() != DataflowSettings && !It->Identical_InContainer(&Expected, &Actual, 0, PPF_DeepComparison))
				{
					FString ExpectedText;
					FString ActualText;
					It->ExportText_InContainer(0, ExpectedText, &Expected, nullptr, const_cast<UGroomAsset*>(&Expected), PPF_None);
					It->ExportText_InContainer(0, ActualText, &Actual, nullptr, const_cast<UGroomAsset*>(&Actual), PPF_None);
					int32 First = 0;
					while (First < ExpectedText.Len() && First < ActualText.Len() && ExpectedText[First] == ActualText[First])
					{
						++First;
					}
					const int32 Start = FMath::Max(0, First - 60);
					TestRunner->AddError(FString::Printf(TEXT("%s differs after reload at char %d: expected '...%s' actual '...%s'"), *It->GetName(), First, *ExpectedText.Mid(Start, 160), *ActualText.Mid(Start, 160)));
				}
			}
		}

		/** Save -> load -> save -> load: the second save writes a description loaded from disk (FHairDescriptionBulkData resave path). */
		void CheckRoundTrip(bool bWithEdit)
		{
			// Generated guides at half density: both values change the build, and differ from what PostLoad would fill in
			UGroomAsset* Groom = CreateGroomAsset(MakeAttributeHairDescription(true), [](UGroomAsset& Asset)
			{
				FHairInterpolationSettings& Settings = Asset.GetHairGroupsInterpolation()[0].InterpolationSettings;
				Settings.GuideType = EGroomGuideType::Generated;
				Settings.HairToGuideDensity = 0.5f;
			}, Fixture.CreateTempPackage(TEXT("RoundTrip")), RF_Public | RF_Standalone);
			ASSERT_THAT(IsNotNull(Groom));

			const TArray<uint8> Source = SerializeDescription(Groom->LoadHairDescription(EHairDescriptionType::Source));
			TArray<uint8> Edit;
			if (bWithEdit)
			{
				// Also makes Edit the current type (HairDescriptionType UPROPERTY, checked by CheckSameProperties)
				Groom->CommitHairDescription(MakeHairDescription({ 4, 4, 4 }, MakeDDCSalt()), EHairDescriptionType::Edit);
				Edit = SerializeDescription(Groom->LoadHairDescription(EHairDescriptionType::Edit));
				ASSERT_THAT(IsTrue(Edit != Source, TEXT("Edit differs from Source, so swapped slots fail")));
			}
			FString Fingerprint;
			ASSERT_THAT(IsTrue(FingerprintStrandsBuild(*Groom, 0, Fingerprint)));

			UGroomAsset* Previous = Groom;
			for (int32 Cycle = 0; Cycle < 2; ++Cycle)
			{
				UGroomAsset* Reloaded = Fixture.SaveAndReload(*Previous);
				ASSERT_THAT(IsNotNull(Reloaded));
				ASSERT_THAT(IsTrue(Reloaded != Previous && Reloaded->GetLinker() != nullptr, TEXT("Reloaded from disk")));
				ASSERT_THAT(IsTrue(SerializeDescription(Reloaded->LoadHairDescription(EHairDescriptionType::Source)) == Source, TEXT("Source description")));
				if (bWithEdit)
				{
					ASSERT_THAT(IsTrue(SerializeDescription(Reloaded->LoadHairDescription(EHairDescriptionType::Edit)) == Edit, TEXT("Edit description")));
				}
				// PostLoad fills defaults (e.g. the solver system) a never-loaded groom lacks: full comparison between loaded copies only
				if (Previous != Groom)
				{
					CheckSameProperties(*Previous, *Reloaded);
				}
				const FHairInterpolationSettings& Settings = Reloaded->GetHairGroupsInterpolation()[0].InterpolationSettings;
				ASSERT_THAT(AreEqual(int32(Settings.GuideType), int32(EGroomGuideType::Generated), TEXT("Configured guide type saved")));
				ASSERT_THAT(IsTrue(Settings.HairToGuideDensity == 0.5f, TEXT("Configured density saved")));

				FString ReloadedFingerprint;
				ASSERT_THAT(IsTrue(FingerprintStrandsBuild(*Reloaded, 0, ReloadedFingerprint)));
				ASSERT_THAT(IsTrue(ReloadedFingerprint == Fingerprint, TEXT("Strands build")));
				Previous = Reloaded;
			}
		}

		TEST_METHOD(RoundTripSource)
		{
			CheckRoundTrip(false);
		}

		TEST_METHOD(RoundTripEdit)
		{
			CheckRoundTrip(true);
		}

		/** Assets saved by older engines (bytes unchanged), golden with post-load settings; resaved then reloaded, the summary must not move. */
		void CheckLegacy(const TCHAR* Version, const TCHAR* AssetName)
		{
			UGroomAsset* Groom = LoadObject<UGroomAsset>(nullptr, *FString::Printf(TEXT("/HairStrandsTests/Legacy/%s/%s.%s"), Version, AssetName, AssetName));
			ASSERT_THAT(IsNotNull(Groom));
			const FString GoldenName = FString::Printf(TEXT("Legacy_%s_%s"), Version, AssetName);
			FGoldenOptions Options;
			Options.bWithSettings = true;
			CheckGolden(*TestRunner, GoldenName, *Groom, nullptr, Options);

			UGroomAsset* Copy = DuplicateObject<UGroomAsset>(Groom, Fixture.CreateTempPackage(AssetName), Groom->GetFName());
			ASSERT_THAT(IsNotNull(Copy));
			Copy->SetFlags(RF_Public | RF_Standalone);
			UGroomAsset* Resaved = Fixture.SaveAndReload(*Copy);
			ASSERT_THAT(IsNotNull(Resaved));
			Options.bCompareOnly = true;
			CheckGolden(*TestRunner, GoldenName, *Resaved, nullptr, Options);
		}

		TEST_METHOD(Legacy_UE5_0_ClumpSingle)
		{
			CheckLegacy(TEXT("UE5_0"), TEXT("clump_single"));
		}

		TEST_METHOD(Legacy_UE5_0_CurvesCurved)
		{
			CheckLegacy(TEXT("UE5_0"), TEXT("curves_curved"));
		}

		TEST_METHOD(Legacy_UE5_7_ClumpSingle)
		{
			CheckLegacy(TEXT("UE5_7"), TEXT("clump_single"));
		}

		/** Deprecated fields no checked-in asset carries, converted by PostLoad. */
		TEST_METHOD(PostLoadConversions)
		{
			UGroomAsset* Groom = CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt()));
			ASSERT_THAT(IsNotNull(Groom));
			UMaterial* Material = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass()), RF_Transient);
			UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient);

			FHairGroupsInterpolation& Interpolation = Groom->GetHairGroupsInterpolation()[0];
			Interpolation.InterpolationSettings.bOverrideGuides_DEPRECATED = true;
			Interpolation.RiggingSettings.bEnableRigging_DEPRECATED = true;
			Interpolation.RiggingSettings.NumCurves_DEPRECATED = 3;
			Interpolation.RiggingSettings.NumPoints_DEPRECATED = 5;
			Groom->GetHairGroupsRendering()[0].Material = Material;
			FHairGroupsCardsSourceDescription& Cards = Groom->GetHairGroupsCards().AddDefaulted_GetRef();
			Cards.SourceType_DEPRECATED = EHairCardsSourceType::Procedural;
			Cards.Textures.DepthTexture_DEPRECATED = Texture;

			Groom->SetFlags(RF_NeedPostLoad);
			Groom->ConditionalPostLoad();

			const FHairInterpolationSettings& Settings = Groom->GetHairGroupsInterpolation()[0].InterpolationSettings;
			ASSERT_THAT(AreEqual(int32(Settings.GuideType), int32(EGroomGuideType::Rigged), TEXT("Override guides + rigging -> rigged guides")));
			ASSERT_THAT(AreEqual(Settings.RiggedGuideNumCurves, 3));
			ASSERT_THAT(AreEqual(Settings.RiggedGuideNumPoints, 5));
			ASSERT_THAT(IsFalse(Settings.bOverrideGuides_DEPRECATED, TEXT("Converted once")));

			const FHairGroupsCardsSourceDescription& ConvertedCards = Groom->GetHairGroupsCards()[0];
			ASSERT_THAT(AreEqual(int32(ConvertedCards.SourceType_DEPRECATED), int32(EHairCardsSourceType::Imported)));
			ASSERT_THAT(IsTrue(ConvertedCards.bInvertUV, TEXT("Procedural cards had inverted UVs")));
			ASSERT_THAT(AreEqual(ConvertedCards.Textures.Textures.Num(), 6));
			ASSERT_THAT(IsTrue(ConvertedCards.Textures.Textures[0] == Texture, TEXT("Depth texture lands in slot 0")));

			ASSERT_THAT(IsNull(Groom->GetHairGroupsRendering()[0].Material.Get()));
			ASSERT_THAT(AreEqual(Groom->GetHairGroupsRendering()[0].MaterialSlotName, Material->GetFName()));
			ASSERT_THAT(IsTrue(Groom->GetHairGroupsMaterials().ContainsByPredicate([Material](const FHairGroupsMaterial& Entry) { return Entry.Material == Material; })));
		}
	};

	TEST_CLASS_WITH_FLAGS(SerializeRepro, "Editor.Groom", GroomReproTestFlags)
	{
		FSerializeFixture Fixture;

		BEFORE_EACH()
		{
			Fixture.SetUp(*TestRunner);
		}

		AFTER_EACH()
		{
			Fixture.TearDown();
		}

		// PostLoad chains `bNeedSaving = bNeedSaving || ConvertMaterial(...)`: once the rendering materials convert, cards and meshes ones are skipped
		TEST_METHOD(MaterialConversionAllGroupTypes)
		{
			UGroomAsset* Groom = CreateGroomAsset(MakeHairDescription({ 4, 4, 4, 4 }, MakeDDCSalt()));
			ASSERT_THAT(IsNotNull(Groom));
			UMaterial* RenderingMaterial = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass()), RF_Transient);
			UMaterial* CardsMaterial = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass()), RF_Transient);
			UMaterial* MeshesMaterial = NewObject<UMaterial>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMaterial::StaticClass()), RF_Transient);
			Groom->GetHairGroupsRendering()[0].Material = RenderingMaterial;
			Groom->GetHairGroupsCards().AddDefaulted_GetRef().Material = CardsMaterial;
			Groom->GetHairGroupsMeshes().AddDefaulted_GetRef().Material = MeshesMaterial;

			Groom->SetFlags(RF_NeedPostLoad);
			Groom->ConditionalPostLoad();

			ASSERT_THAT(IsNull(Groom->GetHairGroupsCards()[0].Material.Get(), TEXT("Cards material converted")));
			ASSERT_THAT(AreEqual(Groom->GetHairGroupsCards()[0].MaterialSlotName, CardsMaterial->GetFName()));
			ASSERT_THAT(IsNull(Groom->GetHairGroupsMeshes()[0].Material.Get(), TEXT("Meshes material converted")));
			ASSERT_THAT(AreEqual(Groom->GetHairGroupsMeshes()[0].MaterialSlotName, MeshesMaterial->GetFName()));
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
