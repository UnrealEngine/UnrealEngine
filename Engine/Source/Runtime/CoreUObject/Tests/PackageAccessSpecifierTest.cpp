// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "AssetRegistry/AssetData.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AssetAccessRestrictions.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/Timespan.h"
#include "ObjectPtrTestClass.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

namespace UE::CoreObject::Private::Tests
{
	static constexpr uint32 AccessSpecifierFlags = PKG_NotExternallyReferenceable | PKG_AccessSpecifierEpicInternal;

	static EAssetAccessSpecifier GetAssetDataAccessSpecifier(const uint32 PackageFlags, const FName PackageName = NAME_None)
	{
		FAssetData AssetData;
		AssetData.PackageName = PackageName;
		AssetData.PackageFlags = PackageFlags;
		return AssetData.GetAssetAccessSpecifier();
	}

	TEST_CASE("CoreUObject::UPackage::AssetAccessSpecifier::Read", "[CoreUObject][Package][AccessSpecifier]")
	{
		UPackage* Package = CreatePackage(TEXT("/Temp/AssetAccessSpecifierReadTest"));
		TEST_NOT_NULL(TEXT("Should be able to create a new package"), Package);
		Package->ClearPackageFlags(AccessSpecifierFlags);

		struct FCase
		{
			uint32 Flags;
			EAssetAccessSpecifier Expected;
		};
		const FCase Cases[] =
		{
			{ 0, EAssetAccessSpecifier::Public },
			{ PKG_NotExternallyReferenceable, EAssetAccessSpecifier::Private },
			{ PKG_AccessSpecifierEpicInternal, EAssetAccessSpecifier::EpicInternal },
			// Conflicting flags resolve to the most restrictive specifier
			{ PKG_NotExternallyReferenceable | PKG_AccessSpecifierEpicInternal, EAssetAccessSpecifier::Private },
		};

		for (const FCase& Case : Cases)
		{
			Package->ClearPackageFlags(AccessSpecifierFlags);
			Package->SetPackageFlags(Case.Flags);
			CHECK(Package->GetAssetAccessSpecifier() == Case.Expected);
			CHECK(GetAssetDataAccessSpecifier(Case.Flags) == Case.Expected);
		}

		Package->ClearPackageFlags(AccessSpecifierFlags);
	}

	TEST_CASE("CoreUObject::UPackage::AssetAccessSpecifier::Write", "[CoreUObject][Package][AccessSpecifier]")
	{
		UPackage* Package = CreatePackage(TEXT("/Temp/AssetAccessSpecifierWriteTest"));
		TEST_NOT_NULL(TEXT("Should be able to create a new package"), Package);
		Package->ClearPackageFlags(AccessSpecifierFlags);

		// An unflagged package already reads as public, so no flag is written for it
		CHECK_FALSE(Package->SetAssetAccessSpecifier(EAssetAccessSpecifier::Public));
		CHECK((Package->GetPackageFlags() & AccessSpecifierFlags) == 0);

		CHECK(Package->SetAssetAccessSpecifier(EAssetAccessSpecifier::Private));
		CHECK((Package->GetPackageFlags() & AccessSpecifierFlags) == PKG_NotExternallyReferenceable);
		CHECK(Package->GetAssetAccessSpecifier() == EAssetAccessSpecifier::Private);

		CHECK(Package->SetAssetAccessSpecifier(EAssetAccessSpecifier::EpicInternal));
		CHECK((Package->GetPackageFlags() & AccessSpecifierFlags) == PKG_AccessSpecifierEpicInternal);
		CHECK(Package->GetAssetAccessSpecifier() == EAssetAccessSpecifier::EpicInternal);

		CHECK(Package->SetAssetAccessSpecifier(EAssetAccessSpecifier::Public));
		CHECK((Package->GetPackageFlags() & AccessSpecifierFlags) == 0);
		CHECK(Package->GetAssetAccessSpecifier() == EAssetAccessSpecifier::Public);
		CHECK(Package->IsExternallyReferenceable());

		Package->ClearPackageFlags(AccessSpecifierFlags);
	}

#if WITH_EDITOR
	TEST_CASE("CoreUObject::UPackage::AssetAccessSpecifier::PackageOverrides", "[CoreUObject][Package][AccessSpecifier]")
	{
		const FName MountPoint(TEXT("AccessSpecifierTestOverrideMount"));
		const FName PrivatePackageName(TEXT("/AccessSpecifierTestOverrideMount/Folder/PrivatePackage"));
		const FName EpicInternalPackageName(TEXT("/AccessSpecifierTestOverrideMount/EpicInternalPackage"));
		const FName PublicPackageName(TEXT("/AccessSpecifierTestOverrideMount/PublicPackage"));
		const FName UnlistedPackageName(TEXT("/AccessSpecifierTestOverrideMount/UnlistedPackage"));

		ON_SCOPE_EXIT
		{
			UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides({ { PrivatePackageName, EAssetAccessSpecifier::Public },
				{ EpicInternalPackageName, EAssetAccessSpecifier::Public }, { PublicPackageName, EAssetAccessSpecifier::Public } });
		};

		TMap<FName, EAssetAccessSpecifier> Overrides;
		TArray<FString> Errors;
		REQUIRE(UE::AssetAccessRestrictions::ParsePackageAccessSpecifierOverrides(MountPoint.ToString(),
			TEXTVIEW("# Comment\r\n\r\n  Folder/PrivatePackage   Private  \nEpicInternalPackage\tepicinternal\nPublicPackage Public\n"), Overrides, Errors));
		CHECK(Errors.IsEmpty());
		CHECK(Overrides.Num() == 3);
		UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides(Overrides);

		SECTION("Overrides replace the Public default of unflagged listed packages only")
		{
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Private);
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::EpicInternal);
			CHECK(GetAssetDataAccessSpecifier(0, PublicPackageName) == EAssetAccessSpecifier::Public);
			CHECK(GetAssetDataAccessSpecifier(0, UnlistedPackageName) == EAssetAccessSpecifier::Public);
			CHECK(GetAssetDataAccessSpecifier(0, FName(TEXT("/Game/Folder/PrivatePackage"))) == EAssetAccessSpecifier::Public);
		}

		SECTION("Flags take precedence over overrides, and cooked, compiled-in and runtime generated packages keep their flags")
		{
			CHECK(GetAssetDataAccessSpecifier(PKG_AccessSpecifierEpicInternal, PrivatePackageName) == EAssetAccessSpecifier::EpicInternal);
			CHECK(GetAssetDataAccessSpecifier(PKG_NotExternallyReferenceable, PublicPackageName) == EAssetAccessSpecifier::Private);
			CHECK(GetAssetDataAccessSpecifier(PKG_Cooked, PrivatePackageName) == EAssetAccessSpecifier::Public);
			CHECK(GetAssetDataAccessSpecifier(PKG_Cooked | PKG_AccessSpecifierEpicInternal, PrivatePackageName) == EAssetAccessSpecifier::EpicInternal);
			CHECK(GetAssetDataAccessSpecifier(PKG_CompiledIn, PrivatePackageName) == EAssetAccessSpecifier::Public);
			CHECK(GetAssetDataAccessSpecifier(PKG_RuntimeGenerated, PrivatePackageName) == EAssetAccessSpecifier::Public);
		}

		SECTION("Setting overrides again changes only the listed packages")
		{
			UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides({ { EpicInternalPackageName, EAssetAccessSpecifier::Private } });
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Private);
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::Private);
		}

		SECTION("Setting a package's access replaces its override, including Public which has no flag")
		{
			UPackage* Package = CreatePackage(*PrivatePackageName.ToString());
			TEST_NOT_NULL(TEXT("Should be able to create a new package"), Package);
			Package->ClearPackageFlags(AccessSpecifierFlags);

			CHECK(Package->GetAssetAccessSpecifier() == EAssetAccessSpecifier::Private);
			CHECK_FALSE(Package->IsExternallyReferenceable());

			CHECK(Package->SetAssetAccessSpecifier(EAssetAccessSpecifier::Public));
			CHECK((Package->GetPackageFlags() & AccessSpecifierFlags) == 0);
			CHECK(Package->GetAssetAccessSpecifier() == EAssetAccessSpecifier::Public);
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Public);
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::EpicInternal);

			Package->ClearPackageFlags(AccessSpecifierFlags);
		}

		SECTION("A Public override removes the package's override")
		{
			UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides({ { PrivatePackageName, EAssetAccessSpecifier::Public } });
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Public);
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::EpicInternal);
		}

		SECTION("Many overrides apply to every listed package and to no unlisted one, and clearing them all restores the inline default")
		{
			// Enough packages that the lock-free filter in front of the overrides has collisions
			constexpr int32 NumPackages = 50000;
			TMap<FName, EAssetAccessSpecifier> ManyOverrides;
			TMap<FName, EAssetAccessSpecifier> ClearedOverrides;
			TArray<FName> UnlistedPackageNames;
			for (int32 Index = 0; Index < NumPackages; ++Index)
			{
				const FName ListedPackageName(*FString::Printf(TEXT("/AccessSpecifierTestOverrideMount/Many/Listed%d"), Index));
				ManyOverrides.Add(ListedPackageName, (Index % 2) ? EAssetAccessSpecifier::Private : EAssetAccessSpecifier::EpicInternal);
				ClearedOverrides.Add(ListedPackageName, EAssetAccessSpecifier::Public);
				UnlistedPackageNames.Emplace(*FString::Printf(TEXT("/AccessSpecifierTestOverrideMount/Many/Unlisted%d"), Index));
			}
			ON_SCOPE_EXIT
			{
				UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides(ClearedOverrides);
			};
			UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides(ManyOverrides);

			int32 NumMismatches = 0;
			for (const TPair<FName, EAssetAccessSpecifier>& Override : ManyOverrides)
			{
				NumMismatches += GetAssetDataAccessSpecifier(0, Override.Key) != Override.Value;
			}
			for (const FName ManyUnlistedPackageName : UnlistedPackageNames)
			{
				NumMismatches += GetAssetDataAccessSpecifier(0, ManyUnlistedPackageName) != EAssetAccessSpecifier::Public;
			}
			CHECK(NumMismatches == 0);

			UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides(ClearedOverrides);
			UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides({ { PrivatePackageName, EAssetAccessSpecifier::Public },
				{ EpicInternalPackageName, EAssetAccessSpecifier::Public } });
			PRAGMA_DISABLE_INTERNAL_WARNINGS
			CHECK_FALSE(UE::AssetAccessRestrictions::Private::GHasPackageAccessSpecifierOverrides.load());
			PRAGMA_ENABLE_INTERNAL_WARNINGS
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Public);
		}

		SECTION("Formatting writes sorted relative lines that parse back to the same overrides")
		{
			Overrides.Add(FName(TEXT("/OtherMount/Package")), EAssetAccessSpecifier::Private);
			const FString Text = UE::AssetAccessRestrictions::FormatPackageAccessSpecifierOverrides(MountPoint.ToString(), Overrides);
			CHECK(Text == TEXT("EpicInternalPackage EpicInternal\nFolder/PrivatePackage Private\nPublicPackage Public\n"));

			TMap<FName, EAssetAccessSpecifier> ParsedOverrides;
			CHECK(UE::AssetAccessRestrictions::ParsePackageAccessSpecifierOverrides(MountPoint.ToString(), Text, ParsedOverrides, Errors));
			CHECK(ParsedOverrides.Num() == 3);
			CHECK(ParsedOverrides.FindRef(PrivatePackageName) == EAssetAccessSpecifier::Private);
		}

		SECTION("Removing saved packages drops only their lines and keeps the rest byte for byte")
		{
			const FStringView Text = TEXTVIEW("# Header\r\nEpicInternalPackage EpicInternal\r\n\r\nFolder/PrivatePackage Private\nUnlisted Private");
			FString NewText;

			CHECK(UE::AssetAccessRestrictions::RemovePackageAccessSpecifierOverrides(MountPoint.ToString(), Text, { PrivatePackageName }, NewText) == 1);
			CHECK(NewText == TEXT("# Header\r\nEpicInternalPackage EpicInternal\r\n\r\nUnlisted Private"));

			CHECK(UE::AssetAccessRestrictions::RemovePackageAccessSpecifierOverrides(MountPoint.ToString(), Text, { EpicInternalPackageName, FName(TEXT("/OtherMount/EpicInternalPackage")) }, NewText) == 1);
			CHECK(NewText == TEXT("# Header\r\n\r\nFolder/PrivatePackage Private\nUnlisted Private"));

			CHECK(UE::AssetAccessRestrictions::RemovePackageAccessSpecifierOverrides(MountPoint.ToString(), Text, {}, NewText) == 0);
			CHECK(NewText == Text);
		}

		SECTION("Invalid lines are reported and skipped")
		{
			TMap<FName, EAssetAccessSpecifier> ParsedOverrides;
			TArray<FString> ParseErrors;
			CHECK_FALSE(UE::AssetAccessRestrictions::ParsePackageAccessSpecifierOverrides(MountPoint.ToString(),
				TEXTVIEW("/AccessSpecifierTestOverrideMount/Absolute Private\nPackage.uasset Private\nMissingSpecifier\nUnknown Protected\nValid Private\nValid EpicInternal\n"),
				ParsedOverrides, ParseErrors));
			CHECK(ParseErrors.Num() == 5);
			CHECK(ParsedOverrides.Num() == 1);
			CHECK(ParsedOverrides.FindRef(FName(TEXT("/AccessSpecifierTestOverrideMount/Valid"))) == EAssetAccessSpecifier::Private);
		}
	}

	TEST_CASE("CoreUObject::UPackage::AssetAccessSpecifier::SaveRecordsOverride", "[CoreUObject][Package][AccessSpecifier]")
	{
		const FString MountRoot(TEXT("/AccessSpecifierTestSaveMount/"));
		const FString BaseDir = FPaths::Combine(FPlatformProcess::UserTempDir(), FString::Printf(TEXT("AccessSpecifierTest_%s"), *FGuid::NewGuid().ToString()));
		const FString ContentDir = FPaths::Combine(BaseDir, TEXT("Content/"));
		REQUIRE(IFileManager::Get().MakeDirectory(*ContentDir, /*Tree*/true));
		FPackageName::RegisterMountPoint(MountRoot, ContentDir);

		struct FCase
		{
			FName PackageName;
			EAssetAccessSpecifier Override;
			uint32 ExpectedFlags;
		};
		const FCase Cases[] =
		{
			{ FName(TEXT("/AccessSpecifierTestSaveMount/PrivatePackage")), EAssetAccessSpecifier::Private, PKG_NotExternallyReferenceable },
			{ FName(TEXT("/AccessSpecifierTestSaveMount/EpicInternalPackage")), EAssetAccessSpecifier::EpicInternal, PKG_AccessSpecifierEpicInternal },
			{ FName(TEXT("/AccessSpecifierTestSaveMount/PublicPackage")), EAssetAccessSpecifier::Public, 0 },
		};

		ON_SCOPE_EXIT
		{
			for (const FCase& Case : Cases)
			{
				UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides({ { Case.PackageName, EAssetAccessSpecifier::Public } });
			}
			FPackageName::UnRegisterMountPoint(MountRoot, ContentDir);
			IFileManager::Get().DeleteDirectory(*BaseDir, /*RequireExists*/false, /*Tree*/true);
		};

		for (const FCase& Case : Cases)
		{
			UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides({ { Case.PackageName, Case.Override } });

			UPackage* Package = CreatePackage(*Case.PackageName.ToString());
			TEST_NOT_NULL(TEXT("Should be able to create a new package"), Package);
			Package->ClearPackageFlags(AccessSpecifierFlags);
			Package->MarkAsFullyLoaded();
			UObject* Asset = NewObject<UObjectPtrNotLazyTestClass>(Package, TEXT("Asset"), RF_Public | RF_Standalone);
			ON_SCOPE_EXIT
			{
				Asset->ClearFlags(RF_Public | RF_Standalone);
				Asset->MarkAsGarbage();
				Package->ClearPackageFlags(AccessSpecifierFlags);
			};

			const FString Filename = FPackageName::LongPackageNameToFilename(Case.PackageName.ToString(), FPackageName::GetAssetPackageExtension());
			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Standalone;
			SaveArgs.bWarnOfLongFilename = false;
			SaveArgs.bSlowTask = false;
			const FSavePackageResultStruct Result = UPackage::Save(Package, Asset, *Filename, SaveArgs);
			REQUIRE(Result.IsSuccessful());

			FPackageFileSummary Summary;
			{
				TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Filename));
				REQUIRE(Reader.IsValid());
				*Reader << Summary;
			}
			CHECK((Summary.GetPackageFlags() & AccessSpecifierFlags) == Case.ExpectedFlags);

			// The flag now carries the package's access, so its override is gone
			CHECK((Package->GetPackageFlags() & AccessSpecifierFlags) == Case.ExpectedFlags);
			CHECK(Package->GetAssetAccessSpecifier() == Case.Override);
			CHECK(GetAssetDataAccessSpecifier(0, Case.PackageName) == EAssetAccessSpecifier::Public);

			// The editor replaces the asset registry's entries for the package with the saved assets
			REQUIRE(Result.SavedAssets.Num() == 1);
			CHECK((Result.SavedAssets[0].PackageFlags & AccessSpecifierFlags) == Case.ExpectedFlags);
			CHECK(Result.SavedAssets[0].GetAssetAccessSpecifier() == Case.Override);
		}
	}

	TEST_CASE("CoreUObject::UPackage::AssetAccessSpecifier::PackageOverridesFile", "[CoreUObject][Package][AccessSpecifier]")
	{
		using UE::AssetAccessRestrictions::EPackageAccessSpecifierOverridesFileResult;
		using UE::AssetAccessRestrictions::IsPackageListedInPackageAccessSpecifierOverridesFile;

		const FString MountPoint(TEXT("AccessSpecifierTestFileMount"));
		const FName PrivatePackageName(TEXT("/AccessSpecifierTestFileMount/Folder/PrivatePackage"));
		const FName EpicInternalPackageName(TEXT("/AccessSpecifierTestFileMount/EpicInternalPackage"));
		const FName OtherPackageName(TEXT("/AccessSpecifierTestFileMount/OtherPackage"));
		const FName UnlistedPackageName(TEXT("/AccessSpecifierTestFileMount/UnlistedPackage"));
		const FString PluginBaseDir = FPaths::Combine(FPlatformProcess::UserTempDir(), FString::Printf(TEXT("AccessSpecifierTest_%s"), *FGuid::NewGuid().ToString()));
		const FString Filename = UE::AssetAccessRestrictions::GetPackageAccessSpecifierOverridesFilename(PluginBaseDir);
		ON_SCOPE_EXIT
		{
			UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides({ { PrivatePackageName, EAssetAccessSpecifier::Public },
				{ EpicInternalPackageName, EAssetAccessSpecifier::Public }, { OtherPackageName, EAssetAccessSpecifier::Public } });
			FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Filename, false);
			IFileManager::Get().DeleteDirectory(*PluginBaseDir, /*RequireExists*/false, /*Tree*/true);
		};

		CHECK(Filename == FPaths::Combine(PluginBaseDir, TEXT("Config"), TEXT("AssetAccessSpecifierOverrides.txt")));

		auto ReadFile = [&Filename]()
		{
			FString Text;
			FFileHelper::LoadFileToString(Text, *Filename);
			return Text;
		};
		auto WriteFile = [&Filename](const TCHAR* Text)
		{
			return FFileHelper::SaveStringToFile(FString(Text), *Filename);
		};
		auto LoadFile = [&MountPoint, &Filename](TMap<FName, EAssetAccessSpecifier>& OutOverrides)
		{
			TArray<FString> LoadErrors;
			return UE::AssetAccessRestrictions::LoadPackageAccessSpecifierOverridesFile(MountPoint, Filename, OutOverrides, LoadErrors);
		};
		auto RemoveFromFile = [&MountPoint, &Filename](const TSet<FName>& PackageNames)
		{
			return UE::AssetAccessRestrictions::RemovePackageAccessSpecifierOverridesFromFile(MountPoint, Filename, PackageNames);
		};

		TMap<FName, EAssetAccessSpecifier> Overrides;
		TArray<FString> Errors;

		SECTION("Updating creates, merges and deletes the file, and applies its overrides")
		{
			CHECK(LoadFile(Overrides));
			CHECK(Overrides.IsEmpty());

			CHECK(UE::AssetAccessRestrictions::UpdatePackageAccessSpecifierOverridesFile(MountPoint, Filename, { { PrivatePackageName, EAssetAccessSpecifier::Private } }, Errors)
				== EPackageAccessSpecifierOverridesFileResult::Created);
			CHECK(ReadFile() == TEXT("Folder/PrivatePackage Private\n"));
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Private);
			CHECK(IsPackageListedInPackageAccessSpecifierOverridesFile(PrivatePackageName));

			CHECK(UE::AssetAccessRestrictions::UpdatePackageAccessSpecifierOverridesFile(MountPoint, Filename, { { EpicInternalPackageName, EAssetAccessSpecifier::EpicInternal } }, Errors)
				== EPackageAccessSpecifierOverridesFileResult::Modified);
			CHECK(ReadFile() == TEXT("EpicInternalPackage EpicInternal\nFolder/PrivatePackage Private\n"));

			CHECK(UE::AssetAccessRestrictions::UpdatePackageAccessSpecifierOverridesFile(MountPoint, Filename, { { EpicInternalPackageName, EAssetAccessSpecifier::EpicInternal } }, Errors)
				== EPackageAccessSpecifierOverridesFileResult::Unchanged);

			CHECK(LoadFile(Overrides));
			CHECK(Overrides.Num() == 2);
			CHECK(Overrides.FindRef(EpicInternalPackageName) == EAssetAccessSpecifier::EpicInternal);

			CHECK(UE::AssetAccessRestrictions::UpdatePackageAccessSpecifierOverridesFile(MountPoint, Filename,
				{ { PrivatePackageName, EAssetAccessSpecifier::Public }, { EpicInternalPackageName, EAssetAccessSpecifier::Public } }, Errors)
				== EPackageAccessSpecifierOverridesFileResult::Deleted);
			CHECK_FALSE(FPaths::FileExists(Filename));
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Public);
			CHECK_FALSE(IsPackageListedInPackageAccessSpecifierOverridesFile(PrivatePackageName));
			CHECK(Errors.IsEmpty());
		}

		SECTION("Updating a file with lines that can't be parsed fails without changing it")
		{
			const FString Text(TEXT("Folder/PrivatePackage Protected\nEpicInternalPackage EpicInternal\n"));
			REQUIRE(WriteFile(*Text));
			CHECK(UE::AssetAccessRestrictions::UpdatePackageAccessSpecifierOverridesFile(MountPoint, Filename, { { OtherPackageName, EAssetAccessSpecifier::Private } }, Errors)
				== EPackageAccessSpecifierOverridesFileResult::Failed);
			CHECK(Errors.Num() == 1);
			CHECK(ReadFile() == Text);

			// It's still loaded, as on mount
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::EpicInternal);
			CHECK(GetAssetDataAccessSpecifier(0, OtherPackageName) == EAssetAccessSpecifier::Public);
		}

		SECTION("A file is read once, and its overrides are applied from that read")
		{
			REQUIRE(WriteFile(TEXT("Folder/PrivatePackage Private\n")));
			CHECK(LoadFile(Overrides));
			CHECK(Overrides.Num() == 1);
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Private);
			CHECK(IsPackageListedInPackageAccessSpecifierOverridesFile(PrivatePackageName));

			// A change on disk since, eg, from a sync
			REQUIRE(WriteFile(TEXT("EpicInternalPackage EpicInternal\nFolder/PrivatePackage Private\n")));
			TMap<FName, EAssetAccessSpecifier> ReloadedOverrides;
			CHECK(LoadFile(ReloadedOverrides));
			CHECK(ReloadedOverrides.Num() == 1);
			CHECK(ReloadedOverrides.FindRef(PrivatePackageName) == EAssetAccessSpecifier::Private);
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::Public);
			CHECK_FALSE(IsPackageListedInPackageAccessSpecifierOverridesFile(EpicInternalPackageName));
		}

		SECTION("Loading several files applies all of their overrides, and reports errors with their filename")
		{
			const FString OtherMountPoint(TEXT("AccessSpecifierTestOtherFileMount"));
			const FName OtherMountPackageName(TEXT("/AccessSpecifierTestOtherFileMount/Package"));
			const FString OtherFilename = UE::AssetAccessRestrictions::GetPackageAccessSpecifierOverridesFilename(FPaths::Combine(PluginBaseDir, TEXT("OtherPlugin")));
			ON_SCOPE_EXIT
			{
				UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides({ { OtherMountPackageName, EAssetAccessSpecifier::Public } });
			};
			REQUIRE(WriteFile(TEXT("Folder/PrivatePackage Private\n")));
			REQUIRE(FFileHelper::SaveStringToFile(FString(TEXT("Package EpicInternal\nBroken Protected\n")), *OtherFilename));

			UE::AssetAccessRestrictions::LoadPackageAccessSpecifierOverridesFiles({ { MountPoint, Filename }, { OtherMountPoint, OtherFilename } }, Errors);
			REQUIRE(Errors.Num() == 1);
			CHECK(Errors[0].StartsWith(OtherFilename));
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Private);
			CHECK(GetAssetDataAccessSpecifier(0, OtherMountPackageName) == EAssetAccessSpecifier::EpicInternal);
			CHECK(IsPackageListedInPackageAccessSpecifierOverridesFile(OtherMountPackageName));
		}

		SECTION("Removing packages this process didn't load doesn't write the file")
		{
			REQUIRE(WriteFile(TEXT("Folder/PrivatePackage Private\n")));
			CHECK(LoadFile(Overrides));

			// A line synced since the load wasn't applied to any save, so it stays
			const FString SyncedText(TEXT("EpicInternalPackage EpicInternal\nFolder/PrivatePackage Private\n"));
			REQUIRE(WriteFile(*SyncedText));
			REQUIRE(FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Filename, true));
			CHECK(RemoveFromFile({ EpicInternalPackageName, UnlistedPackageName }) == EPackageAccessSpecifierOverridesFileResult::Unchanged);
			CHECK(ReadFile() == SyncedText);
			CHECK(FPlatformFileManager::Get().GetPlatformFile().IsReadOnly(*Filename));
		}

		SECTION("Removing the last override deletes the file")
		{
			REQUIRE(WriteFile(TEXT("# Header\r\nFolder/PrivatePackage Private\r\n")));
			CHECK(LoadFile(Overrides));
			CHECK(RemoveFromFile({ PrivatePackageName }) == EPackageAccessSpecifierOverridesFileResult::Deleted);
			CHECK_FALSE(FPaths::FileExists(Filename));
			CHECK_FALSE(IsPackageListedInPackageAccessSpecifierOverridesFile(PrivatePackageName));
			CHECK(RemoveFromFile({ PrivatePackageName }) == EPackageAccessSpecifierOverridesFileResult::Unchanged);

			TMap<FName, EAssetAccessSpecifier> ReloadedOverrides;
			CHECK(LoadFile(ReloadedOverrides));
			CHECK(ReloadedOverrides.IsEmpty());
		}

		SECTION("Removing from the file as loaded keeps every other line byte for byte")
		{
			REQUIRE(WriteFile(TEXT("# Header\r\nFolder/PrivatePackage Private\r\n\r\nOtherPackage Private\nEpicInternalPackage EpicInternal")));
			CHECK(LoadFile(Overrides));
			CHECK(Overrides.Num() == 3);

			CHECK(RemoveFromFile({ PrivatePackageName, UnlistedPackageName }) == EPackageAccessSpecifierOverridesFileResult::Modified);
			CHECK(ReadFile() == TEXT("# Header\r\n\r\nOtherPackage Private\nEpicInternalPackage EpicInternal"));
			CHECK_FALSE(IsPackageListedInPackageAccessSpecifierOverridesFile(PrivatePackageName));
			CHECK(IsPackageListedInPackageAccessSpecifierOverridesFile(OtherPackageName));

			CHECK(RemoveFromFile({ EpicInternalPackageName }) == EPackageAccessSpecifierOverridesFileResult::Modified);
			CHECK(ReadFile() == TEXT("# Header\r\n\r\nOtherPackage Private\n"));
		}

		SECTION("Removing from a file changed on disk since it was loaded applies the change and keeps it")
		{
			REQUIRE(WriteFile(TEXT("EpicInternalPackage EpicInternal\nFolder/PrivatePackage Private\n")));
			CHECK(LoadFile(Overrides));
			const FDateTime LoadedTimeStamp = IFileManager::Get().GetTimeStamp(*Filename);

			// Synced: another save removed a line, and another conversion added one
			REQUIRE(WriteFile(TEXT("Folder/PrivatePackage Private\nOtherPackage Private\n")));
			REQUIRE(IFileManager::Get().SetTimeStamp(*Filename, LoadedTimeStamp + FTimespan::FromSeconds(2)));
			CHECK(RemoveFromFile({ PrivatePackageName }) == EPackageAccessSpecifierOverridesFileResult::Modified);
			CHECK(ReadFile() == TEXT("OtherPackage Private\n"));
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::Public);
			CHECK_FALSE(IsPackageListedInPackageAccessSpecifierOverridesFile(EpicInternalPackageName));
			CHECK(GetAssetDataAccessSpecifier(0, OtherPackageName) == EAssetAccessSpecifier::Private);
			CHECK(IsPackageListedInPackageAccessSpecifierOverridesFile(OtherPackageName));
		}

		SECTION("A file is read again only once its timestamp or size changed on disk")
		{
			REQUIRE(WriteFile(TEXT("EpicInternalPackage EpicInternal\nFolder/PrivatePackage Private\nOtherPackage Private\n")));
			CHECK(LoadFile(Overrides));
			const FDateTime LoadedTimeStamp = IFileManager::Get().GetTimeStamp(*Filename);

			// Synced: another conversion swapped the access of two packages, which keeps the size, and the timestamp is as loaded
			const FString SwappedText(TEXT("EpicInternalPackage Private\nFolder/PrivatePackage Private\nOtherPackage EpicInternal\n"));
			REQUIRE(WriteFile(*SwappedText));
			REQUIRE(IFileManager::Get().SetTimeStamp(*Filename, LoadedTimeStamp));
			CHECK(UE::AssetAccessRestrictions::UpdatePackageAccessSpecifierOverridesFile(MountPoint, Filename, {}, Errors) == EPackageAccessSpecifierOverridesFileResult::Unchanged);
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::EpicInternal);
			CHECK(GetAssetDataAccessSpecifier(0, OtherPackageName) == EAssetAccessSpecifier::Private);

			// A newer timestamp shows the change, which is applied without writing the file, as it already lists those overrides
			REQUIRE(IFileManager::Get().SetTimeStamp(*Filename, LoadedTimeStamp + FTimespan::FromSeconds(2)));
			CHECK(UE::AssetAccessRestrictions::UpdatePackageAccessSpecifierOverridesFile(MountPoint, Filename, {}, Errors) == EPackageAccessSpecifierOverridesFileResult::Unchanged);
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::Private);
			CHECK(GetAssetDataAccessSpecifier(0, OtherPackageName) == EAssetAccessSpecifier::EpicInternal);
			CHECK(ReadFile() == SwappedText);

			// Timestamps can have a precision of a second, so the size alone shows a line removed within the same second
			REQUIRE(WriteFile(TEXT("EpicInternalPackage Private\nFolder/PrivatePackage Private\n")));
			REQUIRE(IFileManager::Get().SetTimeStamp(*Filename, LoadedTimeStamp + FTimespan::FromSeconds(2)));
			CHECK(UE::AssetAccessRestrictions::UpdatePackageAccessSpecifierOverridesFile(MountPoint, Filename, {}, Errors) == EPackageAccessSpecifierOverridesFileResult::Unchanged);
			CHECK(GetAssetDataAccessSpecifier(0, OtherPackageName) == EAssetAccessSpecifier::Public);
			CHECK_FALSE(IsPackageListedInPackageAccessSpecifierOverridesFile(OtherPackageName));
			CHECK(Errors.IsEmpty());
		}

		SECTION("Deleting a listed package removes its override, and its line even if the line changed on disk since")
		{
			REQUIRE(WriteFile(TEXT("EpicInternalPackage EpicInternal\nFolder/PrivatePackage Private\n")));
			CHECK(LoadFile(Overrides));
			const FDateTime LoadedTimeStamp = IFileManager::Get().GetTimeStamp(*Filename);

			// As the editor does once a deleted package's file is gone, here after a sync changed the package's line
			UE::AssetAccessRestrictions::SetPackageAccessSpecifierOverrides({ { PrivatePackageName, EAssetAccessSpecifier::Public } });
			REQUIRE(WriteFile(TEXT("EpicInternalPackage EpicInternal\nFolder/PrivatePackage EpicInternal\n")));
			REQUIRE(IFileManager::Get().SetTimeStamp(*Filename, LoadedTimeStamp + FTimespan::FromSeconds(2)));
			CHECK(RemoveFromFile({ PrivatePackageName }) == EPackageAccessSpecifierOverridesFileResult::Modified);
			CHECK(ReadFile() == TEXT("EpicInternalPackage EpicInternal\n"));
			CHECK(GetAssetDataAccessSpecifier(0, PrivatePackageName) == EAssetAccessSpecifier::Public);
			CHECK_FALSE(IsPackageListedInPackageAccessSpecifierOverridesFile(PrivatePackageName));
			CHECK(GetAssetDataAccessSpecifier(0, EpicInternalPackageName) == EAssetAccessSpecifier::EpicInternal);
		}

		SECTION("Removing keeps a file with lines that can't be parsed for the user to fix")
		{
			REQUIRE(WriteFile(TEXT("Folder/PrivatePackage Private\nBroken Protected\n")));
			CHECK_FALSE(LoadFile(Overrides));
			CHECK(RemoveFromFile({ PrivatePackageName }) == EPackageAccessSpecifierOverridesFileResult::Modified);
			CHECK(ReadFile() == TEXT("Broken Protected\n"));
		}

		SECTION("A read-only file is made writable to be changed")
		{
			REQUIRE(WriteFile(TEXT("Folder/PrivatePackage Private\nEpicInternalPackage EpicInternal\n")));
			REQUIRE(FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Filename, true));
			CHECK(LoadFile(Overrides));
			CHECK(RemoveFromFile({ PrivatePackageName }) == EPackageAccessSpecifierOverridesFileResult::Modified);
			CHECK(ReadFile() == TEXT("EpicInternalPackage EpicInternal\n"));
		}
	}
#endif // WITH_EDITOR
}

#endif // WITH_LOW_LEVEL_TESTS
