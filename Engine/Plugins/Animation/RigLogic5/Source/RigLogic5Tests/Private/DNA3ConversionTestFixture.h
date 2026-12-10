// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "DNA.h"
#include "DNA3EditorTestSupport.h"
#include "DNA3ProjectConversion.h"
#include "DNAAssetUserData.h"
#include "DNACommon.h"

#include "CoreMinimal.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/SkeletalMesh.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Modules/ModuleManager.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

namespace UE::DNA3Editor::Tests
{
	// The DNA test suite: legacy rigs at the root, their DNA3 twins converted by DNA3Tools under dna3/.
	inline FString SuitePath(const TCHAR* Relative)
	{
		return FPaths::Combine(FPlatformMisc::GetEnvironmentVariable(TEXT("DNA3_TEST_SUITE_DIR")), Relative);
	}

	// False, with the skip warning, on a machine that names no suite: the suite's location is never assumed.
	inline bool SuiteNamed(FAutomationTestBase& Test)
	{
		if (FPlatformMisc::GetEnvironmentVariable(TEXT("DNA3_TEST_SUITE_DIR")).IsEmpty())
		{
			Test.AddWarning(TEXT("skipped: DNA3_TEST_SUITE_DIR is not set; it names the suite directory"));
			return false;
		}
		return true;
	}

	// The file names under a suite directory that match a wildcard, in name order.
	inline TArray<FString> SuiteFileNames(const TCHAR* Directory, const TCHAR* Wildcard)
	{
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *FPaths::Combine(SuitePath(Directory), Wildcard), true, false);
		Names.Sort();
		return Names;
	}

	// The first legacy rig of the suite whose DNA3 twin is present; false, with the skip warning, when there is none.
	inline bool FirstSuiteLegacyPair(FAutomationTestBase& Test, FString& OutLegacyPath, FString& OutTwinPath)
	{
		if (!SuiteNamed(Test))
		{
			return false;
		}
		for (const FString& Name : SuiteFileNames(TEXT(""), TEXT("*.dna")))
		{
			const FString TwinPath = SuitePath(*FPaths::Combine(TEXT("dna3"), FPaths::GetBaseFilename(Name) + TEXT(".dna3")));
			if (FPaths::FileExists(TwinPath))
			{
				OutLegacyPath = SuitePath(*Name);
				OutTwinPath = TwinPath;
				return true;
			}
		}
		Test.AddWarning(FString::Printf(TEXT("skipped: %s holds no legacy .dna with a twin under dna3/; DNA3_TEST_SUITE_DIR names the suite directory"), *SuitePath(TEXT(""))));
		return false;
	}

	// The content root of the fixtures, mounted on first use and never unmounted: an unmount drops the root's assets
	// from the asset registry, whose listeners resolve their names after it, under no mount point. Not read-only, as
	// /Temp/ is: FPackageName::IsValidLongPackageName passes a package of it, so an import takes a folder of it.
	inline const TCHAR* ConvertProjectRoot()
	{
		return TEXT("/RL5ConvertProject/");
	}

	inline FString ConvertProjectDirectory()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("RigLogic5Tests/ConvertProject")) + TEXT("/");
	}

	// A content folder of one test's own, under the fixtures' root, on a directory under the project's Intermediate
	// directory: what is saved in it is what a project's conversion finds there. Every package under the folder and
	// every file under the directory go with the fixture; no package of another test shares the folder.
	class FConvertProjectFixture
	{
	public:
		FConvertProjectFixture(FAutomationTestBase& InTest, const TCHAR* InTag) :
			Root(FString::Printf(TEXT("%s%s/"), ConvertProjectRoot(), InTag)),
			Directory(ConvertProjectDirectory() + InTag + TEXT("/")),
			Test(InTest),
			Tag(InTag)
		{
			ClearDirectory();
			IFileManager::Get().MakeDirectory(*Directory, true);
			if (!FPackageName::MountPointExists(ConvertProjectRoot()))
			{
				FPackageName::RegisterMountPoint(ConvertProjectRoot(), ConvertProjectDirectory());
			}
		}

		FConvertProjectFixture(const FConvertProjectFixture&) = delete;
		FConvertProjectFixture& operator=(const FConvertProjectFixture&) = delete;

		~FConvertProjectFixture()
		{
			TArray<UPackage*> Packages;
			for (TObjectIterator<UPackage> It; It; ++It)
			{
				if (It->GetName().StartsWith(Root))
				{
					Packages.Add(*It);
				}
			}
			for (UPackage* Package : Packages)
			{
				TArray<UObject*> Objects;
				GetObjectsWithPackage(Package, Objects);
				for (UObject* Object : Objects)
				{
					TestSupport::Release(Object);
				}
				// A loaded package's loader holds its file open.
				ResetLoaders(Package);
				TestSupport::Release(Package);
			}
			if (!ClearDirectory())
			{
				Test.AddError(FString::Printf(TEXT("the fixture's directory is left behind: %s"), *Directory));
			}
		}

		FString PackageName(const TCHAR* Name) const
		{
			return Root + Name;
		}

		FString Filename(const TCHAR* Name) const
		{
			return FPackageName::LongPackageNameToFilename(PackageName(Name), FPackageName::GetAssetPackageExtension());
		}

		// The paths a conversion of the root alone searches, with no revision control: Perforce is a test by hand.
		FDNA3ProjectConversionConfig Config() const
		{
			FDNA3ProjectConversionConfig Searched;
			Searched.Paths.Add(Root.LeftChop(1));
			Searched.bNoSourceControl = true;
			return Searched;
		}

		// Asset's package saved as the editor saves it; false, with the error, where the save fails.
		bool Save(UObject& Asset)
		{
			UPackage* Package = Asset.GetOutermost();
			FSavePackageArgs Arguments;
			Arguments.TopLevelFlags = RF_Public | RF_Standalone;
			const FString SavedFilename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
			return Test.TestTrue(*FString::Printf(TEXT("%s saves"), *Package->GetName()), UPackage::SavePackage(Package, &Asset, *SavedFilename, Arguments));
		}

		USkeletalMesh* NewMesh(const TCHAR* Name) const
		{
			return NewObject<USkeletalMesh>(CreatePackage(*PackageName(Name)), Name, RF_Public | RF_Standalone);
		}

		// A mesh named Name, saved, its UDNAAssetUserData naming LegacyAsset.
		USkeletalMesh* AddMesh(const TCHAR* Name, UDNA* LegacyAsset)
		{
			USkeletalMesh* Added = NewMesh(Name);
			UDNAAssetUserData* UserData = NewObject<UDNAAssetUserData>(Added);
			UserData->DNAAsset = LegacyAsset;
			Added->AddAssetUserData(UserData);
			return Save(*Added) ? Added : nullptr;
		}

		// The suite's legacy rig as the legacy asset Legacy, under the configuration the RigLogic plugin's import gives
		// it, and the mesh Mesh naming it, both saved.
		bool AddLegacyMesh(const FString& LegacyPath)
		{
			UDNA* Made = TestSupport::MakeLegacyAsset(Test, LegacyPath, *(FString(TEXT("ConvertProject")) + Tag), FDNAConfig::Legacy(ECoordinateSystemTransformPolicy::Transform));
			if (Made == nullptr)
			{
				return false;
			}
			UPackage* MadeIn = Made->GetOutermost();
			if (!Test.TestTrue(TEXT("the legacy asset moves under the fixture's root"), Made->Rename(TEXT("Legacy"), CreatePackage(*PackageName(TEXT("Legacy"))), REN_DontCreateRedirectors | REN_NonTransactional)))
			{
				TestSupport::Release(Made);
				return false;
			}
			Made->ClearFlags(RF_Transient);
			TestSupport::Release(MadeIn);
			Legacy = Save(*Made) ? Made : nullptr;
			Mesh = Legacy != nullptr ? AddMesh(TEXT("Mesh"), Legacy) : nullptr;
			return Mesh != nullptr;
		}

		// Every file under the directory with the MD5 of its bytes, in path order: equal lists, no file changed.
		TArray<FString> Hashes() const
		{
			TArray<FString> Files;
			IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*"), true, false);
			Files.Sort();
			TArray<FString> Hashed;
			for (const FString& File : Files)
			{
				Hashed.Add(File + TEXT(" ") + LexToString(FMD5Hash::HashFile(*File)));
			}
			return Hashed;
		}

		// The packages the registry records Name's saved package referring to, read from the files as they are now.
		TArray<FName> DependenciesOf(const TCHAR* Name) const
		{
			IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
			const TArray<FString> Paths = {Root.LeftChop(1)};
			Registry.ScanPathsSynchronous(Paths, true);
			Registry.WaitForCompletion();
			TArray<FName> Dependencies;
			Registry.GetDependencies(FName(*PackageName(Name)), Dependencies);
			return Dependencies;
		}

		// With a trailing '/': a folder's prefix names no sibling folder.
		const FString Root;
		const FString Directory;
		UDNA* Legacy = nullptr;
		USkeletalMesh* Mesh = nullptr;

	private:
		// The directory removed, a read-only file or directory under it included; true where none is left.
		bool ClearDirectory() const
		{
			TArray<FString> Entries;
			IFileManager::Get().FindFilesRecursive(Entries, *Directory, TEXT("*"), true, true);
			IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
			for (const FString& Entry : Entries)
			{
				Files.SetReadOnly(*Entry, false);
			}
			return IFileManager::Get().DeleteDirectory(*Directory, false, true);
		}

		FAutomationTestBase& Test;
		const FString Tag;
	};
}

#endif
