// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "ArtifactInstaller.h"
#include "ArtifactDownloaderSubsystem.h"
#include "ArtifactInstallDiskSpace.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "IEditorAccount.h"
#include "Internationalization/Text.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Tests/CaptureWarningContext.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include <type_traits>

namespace
{
	static_assert(!std::is_copy_constructible_v<FArtifactInstaller>, "FArtifactInstaller must not be copy constructible");
	static_assert(!std::is_copy_assignable_v<FArtifactInstaller>, "FArtifactInstaller must not be copy assignable");
	static_assert(!std::is_move_constructible_v<FArtifactInstaller>, "FArtifactInstaller must not be move constructible");
	static_assert(!std::is_move_assignable_v<FArtifactInstaller>, "FArtifactInstaller must not be move assignable");
	static_assert(!std::is_copy_constructible_v<FArtifactInstallRequest>, "FArtifactInstallRequest must not be copy constructible");
	static_assert(!std::is_copy_assignable_v<FArtifactInstallRequest>, "FArtifactInstallRequest must not be copy assignable");
	static_assert(!std::is_move_constructible_v<FArtifactInstallRequest>, "FArtifactInstallRequest must not be move constructible");
	static_assert(!std::is_move_assignable_v<FArtifactInstallRequest>, "FArtifactInstallRequest must not be move assignable");

	class FSignInBroadcastingAccount final : public IEditorAccount
	{
	public:
		bool IsSignedIn() const override { return false; }
		bool CanSignIn() const override { return !bSigningIn; }
		bool StartSignIn() override
		{
			if (bSigningIn) { return false; }
			bSigningIn = true;
			Changed.Broadcast();
			return true;
		}
		FSimpleMulticastDelegate& OnAccountChanged() override { return Changed; }

	private:
		bool bSigningIn = false;
		FSimpleMulticastDelegate Changed;
	};

	TStrongObjectPtr<UArtifactManifest> MakeTransientManifest(const FString& InId, const TCHAR* InMount = TEXT("Game"))
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/%s/ArtifactInstallerTest_%s"), InMount, *InId));
		Package->SetFlags(RF_Transient);
		return TStrongObjectPtr<UArtifactManifest>(NewObject<UArtifactManifest>(Package, TEXT("Manifest"), RF_Transient));
	}
}

BEGIN_DEFINE_SPEC(FArtifactInstallerWizardSpec, "ArtifactInstaller.Wizard", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FArtifactInstallerWizardSpec)

void FArtifactInstallerWizardSpec::Define()
{
	It(TEXT("formats byte sizes using adaptive decimal units"), [this]()
	{
		struct FCase
		{
			const TCHAR* Name;
			uint64 Bytes;
			EMemoryUnit Unit;
		};
		const FCase Cases[] = {
			{ TEXT("zero bytes"), 0, EMemoryUnit::Unit_Bytes },
			{ TEXT("one byte"), 1, EMemoryUnit::Unit_Bytes },
			{ TEXT("below kB"), 999, EMemoryUnit::Unit_Bytes },
			{ TEXT("exact kB"), 1'000, EMemoryUnit::Unit_KB },
			{ TEXT("below MB"), 999'999, EMemoryUnit::Unit_KB },
			{ TEXT("exact MB"), 1'000'000, EMemoryUnit::Unit_MB },
			{ TEXT("fractional MB"), 1'234'567, EMemoryUnit::Unit_MB },
			{ TEXT("below GB"), 999'999'999, EMemoryUnit::Unit_MB },
			{ TEXT("exact GB"), 1'000'000'000, EMemoryUnit::Unit_GB },
			{ TEXT("fractional GB"), 1'234'567'890, EMemoryUnit::Unit_GB },
			{ TEXT("below TB"), 999'999'999'999ull, EMemoryUnit::Unit_GB },
			{ TEXT("exact TB"), 1'000'000'000'000ull, EMemoryUnit::Unit_TB },
			{ TEXT("fractional TB"), 1'234'567'890'123ull, EMemoryUnit::Unit_TB },
			{ TEXT("below PB"), 999'999'999'999'999ull, EMemoryUnit::Unit_TB },
			{ TEXT("exact PB"), 1'000'000'000'000'000ull, EMemoryUnit::Unit_PB },
			{ TEXT("below EB"), 999'999'999'999'999'999ull, EMemoryUnit::Unit_PB },
			{ TEXT("exact EB"), 1'000'000'000'000'000'000ull, EMemoryUnit::Unit_EB },
		};
		for (const FCase& Case : Cases)
		{
			TestEqual(Case.Name, UE::ArtifactInstaller::FormatByteSize(Case.Bytes).ToString(), FText::AsMemory(Case.Bytes, Case.Unit).ToString());
		}
	});

	It(TEXT("formats disk-space shortfalls without hiding cross-unit differences"), [this]()
	{
		FArtifactInstallDiskSpaceShortfall Shortfall;
		Shortfall.RequiredBytes = 1'000'000'000'000ull;
		Shortfall.AvailableBytes = 999'999'995'904ull;
		FText Required;
		FText Available;
		Shortfall.FormatSizes(Required, Available);
		TestEqual(TEXT("Cross-unit required size uses exact bytes"), Required.ToString(), FText::AsMemory(Shortfall.RequiredBytes, EMemoryUnit::Unit_Bytes).ToString());
		TestEqual(TEXT("Cross-unit available size uses exact bytes"), Available.ToString(), FText::AsMemory(Shortfall.AvailableBytes, EMemoryUnit::Unit_Bytes).ToString());
		TestFalse(TEXT("Cross-unit shortfall is visible"), Required.ToString() == Available.ToString());

		Shortfall.RequiredBytes = 2'000'000'000'000ull;
		Shortfall.AvailableBytes = 500'000'000'000ull;
		Shortfall.FormatSizes(Required, Available);
		TestEqual(TEXT("Ordinary required size stays adaptive"), Required.ToString(), FText::AsMemory(Shortfall.RequiredBytes, EMemoryUnit::Unit_TB).ToString());
		TestEqual(TEXT("Ordinary available size stays adaptive"), Available.ToString(), FText::AsMemory(Shortfall.AvailableBytes, EMemoryUnit::Unit_GB).ToString());
	});

	It(TEXT("checks disk space per volume deterministically"), [this]()
	{
		using namespace UE::ArtifactInstaller::Private;
		struct FCase
		{
			const TCHAR* Name;
			TArray<FArtifactInstallDiskSpaceFile> Files;
			uint64 FreeA;
			uint64 FreeB;
			bool bProbeFails;
			bool bForceFailure;
			bool bExpectFailure;
			TArray<FArtifactInstallDiskSpaceSnapshot> ExpectedDestinations;
		};
		const TArray<FCase> Cases = {
			{ TEXT("empty input"), {}, 0, 0, false, false, false, {} },
			{ TEXT("same volume sums files"), { { TEXT("A/one"), 60 }, { TEXT("A/two"), 50 } }, 100, 0, false, false, true, {} },
			{ TEXT("independent volumes"), { { TEXT("A/one"), 60 }, { TEXT("B/two"), 50 } }, 60, 50, false, false, false, { { 0, 60 }, { 1, 50 } } },
			{ TEXT("cannot borrow space across volumes"), { { TEXT("A/one"), 60 }, { TEXT("B/two"), 50 } }, 1000, 49, false, false, true, {} },
			{ TEXT("exact fit"), { { TEXT("A/one"), 60 }, { TEXT("A/two"), 40 } }, 100, 0, false, false, false, { { 0, 100 } } },
			{ TEXT("probe failure"), { { TEXT("A/one"), 1 } }, 100, 0, true, false, true, {} },
			{ TEXT("forced failure"), { { TEXT("A/one"), 1 } }, 100, 0, false, true, true, {} },
			{ TEXT("forced zero-size success"), { { TEXT("A/one"), 0 } }, 100, 0, false, true, false, { { 0, 100 } } },
		};
		for (const FCase& Case : Cases)
		{
			TArray<FArtifactInstallDiskSpaceSnapshot> Destinations = { { 42, 42 } };
			const TOptional<FArtifactInstallDiskSpaceResult> Failure = FindInstallDiskSpaceFailure(Case.Files,
				[&Case](const FString& Filename, FArtifactInstallDiskSpaceVolume& Volume)
				{
					if (Case.bProbeFails) { return false; }
					const bool bVolumeA = Filename.StartsWith(TEXT("A/"));
					Volume.Id = bVolumeA ? TEXT("A") : TEXT("B");
					Volume.FreeBytes = bVolumeA ? Case.FreeA : Case.FreeB;
					return true;
				}, Destinations, Case.bForceFailure);
			TestEqual(FString::Printf(TEXT("%s: failure presence"), Case.Name), Failure.IsSet(), Case.bExpectFailure);
			if (TestEqual(FString::Printf(TEXT("%s: destination count"), Case.Name), Destinations.Num(), Case.ExpectedDestinations.Num()))
			{
				for (int32 Index = 0; Index < Destinations.Num(); ++Index)
				{
					TestEqual(FString::Printf(TEXT("%s: destination %d first file"), Case.Name, Index), Destinations[Index].FirstFileIndex, Case.ExpectedDestinations[Index].FirstFileIndex);
					TestEqual(FString::Printf(TEXT("%s: destination %d available bytes"), Case.Name, Index), Destinations[Index].AvailableBytes, Case.ExpectedDestinations[Index].AvailableBytes);
				}
			}
			if (Failure.IsSet())
			{
				TestEqual(FString::Printf(TEXT("%s: probe failure"), Case.Name), Failure->bProbeFailed, Case.bProbeFails);
				if (Case.bProbeFails) { TestEqual(TEXT("Probe failure identifies the file"), Failure->Filename, FString(TEXT("A/one"))); }
				if (Case.bExpectFailure && Case.Files.Num() == 2)
				{
					const bool bSameVolume = Case.FreeB == 0;
					TestEqual(FString::Printf(TEXT("%s: required bytes"), Case.Name), Failure->RequiredBytes, bSameVolume ? uint64(110) : uint64(50));
					TestEqual(FString::Printf(TEXT("%s: free bytes"), Case.Name), Failure->FreeBytes, bSameVolume ? uint64(100) : uint64(49));
				}
			}
		}

		const TArray<FArtifactInstallDiskSpaceFile> InterleavedFiles = {
			{ TEXT("B/one"), 10 }, { TEXT("A/one"), 20 }, { TEXT("B/two"), 30 }, { TEXT("A/two"), 10 }
		};
		TArray<FArtifactInstallDiskSpaceSnapshot> Destinations;
		const auto ProbeInterleaved = [](const FString& Filename, FArtifactInstallDiskSpaceVolume& Volume)
		{
			const bool bVolumeB = Filename.StartsWith(TEXT("B/"));
			Volume.Id = bVolumeB ? TEXT("B") : TEXT("A");
			Volume.FreeBytes = bVolumeB ? (Filename.EndsWith(TEXT("one")) ? 100 : 50) : (Filename.EndsWith(TEXT("one")) ? 60 : 80);
			return true;
		};
		const TOptional<FArtifactInstallDiskSpaceResult> InterleavedFailure = FindInstallDiskSpaceFailure(InterleavedFiles, ProbeInterleaved, Destinations);
		TestFalse(TEXT("Interleaved volumes pass"), InterleavedFailure.IsSet());
		if (TestEqual(TEXT("Interleaved destination count"), Destinations.Num(), 2))
		{
			TestEqual(TEXT("First destination follows first input"), Destinations[0].FirstFileIndex, 0);
			TestEqual(TEXT("First destination uses minimum sample"), Destinations[0].AvailableBytes, uint64(50));
			TestEqual(TEXT("Second destination follows next volume"), Destinations[1].FirstFileIndex, 1);
			TestEqual(TEXT("Second destination uses minimum sample"), Destinations[1].AvailableBytes, uint64(60));
		}
		const TOptional<FArtifactInstallDiskSpaceResult> ProbeFailure = FindInstallDiskSpaceFailure(InterleavedFiles,
			[&ProbeInterleaved](const FString& Filename, FArtifactInstallDiskSpaceVolume& Volume)
			{
				return !Filename.StartsWith(TEXT("A/")) && ProbeInterleaved(Filename, Volume);
			}, Destinations);
		TestTrue(TEXT("Later volume probe failure is reported"), ProbeFailure.IsSet() && ProbeFailure->bProbeFailed);
		TestTrue(TEXT("Later volume probe failure leaves no destinations"), Destinations.IsEmpty());
	});

	It(TEXT("attributes downloads to the manifest's plugin or Unknown for project content"), [this]()
	{
		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		if (!TestFalse(TEXT("No other install is active"), Installer.HasActiveRequest())) { return; }

		const auto CheckAttribution = [this, &Installer](const TCHAR* InMount, const TCHAR* InExpectedPlugin)
		{
			const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
			const TStrongObjectPtr<UArtifactManifest> Manifest = MakeTransientManifest(Id, InMount);
			FArtifactManifestEntry& File = Manifest->Entries.AddDefaulted_GetRef();
			File.ItemId = TEXT("attribution-fixture-") + Id;
			File.Version = TEXT("1.0.0");
			File.DestinationPath = FString::Printf(TEXT("/Game/ArtifactInstallerTest_%s/payload.bin"), *Id);

			FArtifactInstallOptions Options;
			Options.ManifestPath = Manifest->GetPathName();
			TSharedPtr<FArtifactInstallRequest> Request;
			Request = Installer.CreateRequest(MoveTemp(Options), [&Request](const FArtifactInstallStatus&)
			{
				// Stop before any service request.
				Request->Cancel();
			}, {});
			Request->Start();
			TestEqualSensitive(FString::Printf(TEXT("Download attribution for /%s"), InMount), Request->CallingPluginName, FString(InExpectedPlugin));
		};
		CheckAttribution(TEXT("MetaHumanSDK"), TEXT("MetaHumanSDK"));
		CheckAttribution(TEXT("Game"), TEXT("Unknown"));
	});

	It(TEXT("fails an invalid local manifest without publishing wizard files"), [this]()
	{
		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		if (!TestFalse(TEXT("No other install is active"), Installer.HasActiveRequest())) { return; }

		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		TStrongObjectPtr<UArtifactManifest> Manifest = MakeTransientManifest(Id);
		FArtifactInstallOptions Options;
		Options.ManifestPath = Manifest->GetPathName();
		Options.DisplayName = FText::FromString(TEXT("Wizard test"));

		int32 Updates = 0;
		int32 Completions = 0;
		bool bSuccess = true;
		FText CompletionError;
		TSharedPtr<FArtifactInstallRequest> Request;
		Request = Installer.CreateRequest(MoveTemp(Options), [&](const FArtifactInstallStatus& Status)
		{
			++Updates;
			TestTrue(TEXT("Only failure is published"), Status.State == EArtifactInstallState::Failed);
			TestTrue(TEXT("Failure does not report ongoing activity"), Status.StatusMessage.IsEmpty());
			TestTrue(TEXT("No files published for invalid manifest"), Status.FilesToDownload.IsEmpty());
			TestFalse(TEXT("Manifest failure is not a download-info check failure"), Status.bDownloadInfoCheckFailed);
			TestFalse(TEXT("Manifest failure has no disk-space shortfall"), Status.DiskSpaceShortfall.IsSet());
			if (Status.State != EArtifactInstallState::Failed) { Request->Cancel(); }
		}, [&](bool bInSuccess, const FText& Error)
		{
			++Completions;
			bSuccess = bInSuccess;
			CompletionError = Error;
		});
		Request->Start();
		TestEqual(TEXT("One failure update"), Updates, 1);
		TestTrue(TEXT("Invalid manifest failed"), Request->GetStatus().State == EArtifactInstallState::Failed);
		TestTrue(TEXT("Final file list remains empty"), Request->GetStatus().FilesToDownload.IsEmpty());
		TestFalse(TEXT("Final manifest failure is not a download-info check failure"), Request->GetStatus().bDownloadInfoCheckFailed);
		TestFalse(TEXT("Final manifest failure has no disk-space shortfall"), Request->GetStatus().DiskSpaceShortfall.IsSet());
		TestEqual(TEXT("Completed once"), Completions, 1);
		TestFalse(TEXT("Completion reports failure"), bSuccess);
		TestTrue(TEXT("Failure is manifest validation"), CompletionError.ToString().Contains(TEXT("Entries must not be empty")));
		TestEqual(TEXT("Completion reports the manifest failure details"), CompletionError.ToString(), Request->GetStatus().FailureMessage.ToString());
		TestFalse(TEXT("Install lock released after failure"), Installer.HasActiveRequest());
	});

	It(TEXT("accepts exact local pins on read-only mounts but never queries for missing pins"), [this]()
	{
		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		if (!TestFalse(TEXT("No other install is active"), Installer.HasActiveRequest())) { return; }
		UArtifactDownloaderSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UArtifactDownloaderSubsystem>() : nullptr;
		if (!Subsystem) { AddInfo(TEXT("Skipping read-only mount test: no real editor download subsystem")); return; }

		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		TStrongObjectPtr<UArtifactManifest> Manifest = MakeTransientManifest(Id);
		FArtifactManifestEntry& File = Manifest->Entries.AddDefaulted_GetRef();
		File.ItemId = TEXT("read-only-fixture-") + Id;
		File.Version = TEXT("1.0.0+Build");
		File.DestinationPath = FString::Printf(TEXT("/Temp/ArtifactInstallerTest_%s/payload.bin"), *Id);
		const TRefCountPtr<UE::PackageName::IMountPoint> Mount = FPackageName::FindMountPointByChildLongPackageName(File.DestinationPath);
		if (!TestTrue(TEXT("Temp is a mounted read-only mount"), Mount && Mount->IsMounted() && Mount->IsReadOnly())) { return; }
		FString Filename;
		if (!TestTrue(TEXT("Temp destination resolves"), FPackageName::TryConvertLongPackageNameToFilename(File.DestinationPath, Filename))) { return; }
		Filename = FPaths::ConvertRelativePathToFull(Filename);
		const FString Folder = FPaths::GetPath(Filename);
		IFileManager& Files = IFileManager::Get();
		if (!TestFalse(TEXT("Unique fixture folder does not exist"), Files.DirectoryExists(*Folder))) { return; }
		if (!TestTrue(TEXT("Create fixture folder"), Files.MakeDirectory(*Folder))) { return; }
		struct FFixtureCleanup
		{
			FString Filename;
			FString Folder;
			~FFixtureCleanup()
			{
				IFileManager::Get().Delete(*(Filename + TEXT(".artifact")));
				IFileManager::Get().Delete(*Filename);
				IFileManager::Get().DeleteDirectory(*Folder);
			}
		} Cleanup{ Filename, Folder };
		if (!TestTrue(TEXT("Write synthetic payload"), FFileHelper::SaveStringToFile(TEXT("synthetic artifact payload"), *Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))) { return; }
		const int64 Size = Files.FileSize(*Filename);
		if (!TestTrue(TEXT("Payload has bytes"), Size > 0)) { return; }
		const auto WriteRecord = [&](const FString& Item, const FString& Version, int64 RecordSize)
		{
			const FString Json = FString::Printf(TEXT("{\"item\":\"%s\",\"version\":\"%s\",\"size\":%lld}"), *Item, *Version, RecordSize);
			return FFileHelper::SaveStringToFile(Json, *(Filename + TEXT(".artifact")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		};
		FArtifactInstallOptions Options;
		Options.ManifestPath = Manifest->GetPathName();
		Options.DisplayName = FText::FromString(TEXT("Read-only fixture"));
		const auto Check = [&](const TCHAR* Case, bool bReady)
		{
			FText Error;
			TestEqual(FString::Printf(TEXT("%s: local checker"), Case), Installer.CheckLocalFiles(Options, Error), bReady);
			TestEqual(FString::Printf(TEXT("%s: local error presence"), Case), !Error.IsEmpty(), !bReady);
			int32 Completions = 0;
			bool bSuccess = !bReady;
			bool bPublishedFiles = false;
			TSharedPtr<FArtifactInstallRequest> Request;
			Request = Installer.CreateRequest(Options, [&](const FArtifactInstallStatus& Status)
			{
				if (!Status.FilesToDownload.IsEmpty())
				{
					bPublishedFiles = true;
					// Stop a regression before it can issue a real query.
					Request->Cancel();
				}
			}, [&](bool bInSuccess, const FText&) { ++Completions; bSuccess = bInSuccess; });
			Request->Start();
			TestFalse(FString::Printf(TEXT("%s: no files published for query"), Case), bPublishedFiles);
			TestTrue(FString::Printf(TEXT("%s: terminal state"), Case), Request->GetStatus().State == (bReady ? EArtifactInstallState::Ready : EArtifactInstallState::Failed));
			TestEqual(FString::Printf(TEXT("%s: one completion"), Case), Completions, 1);
			TestEqual(FString::Printf(TEXT("%s: completion result"), Case), bSuccess, bReady);
			if (!bReady) { TestTrue(FString::Printf(TEXT("%s: read-only failure"), Case), Request->GetStatus().FailureMessage.BuildSourceString().Contains(TEXT("read-only"))); }
			TestFalse(FString::Printf(TEXT("%s: no active request"), Case), Installer.HasActiveRequest());
		};
		if (!TestTrue(TEXT("Write exact record"), WriteRecord(File.ItemId, File.Version, Size))) { return; }
		Check(TEXT("exact pin"), true);
		if (!TestTrue(TEXT("Remove record"), Files.Delete(*(Filename + TEXT(".artifact"))))) { return; }
		Check(TEXT("missing record"), false);
		if (!TestTrue(TEXT("Write mismatched version"), WriteRecord(File.ItemId, TEXT("1.0.0+build"), Size))) { return; }
		Check(TEXT("mismatched version"), false);
		if (!TestTrue(TEXT("Write mismatched item"), WriteRecord(TEXT("other-item"), File.Version, Size))) { return; }
		Check(TEXT("mismatched item"), false);
		if (!TestTrue(TEXT("Write mismatched size"), WriteRecord(File.ItemId, File.Version, Size + 1))) { return; }
		Check(TEXT("mismatched size"), false);

		// A writable missing file preceding the read-only one must not cause an early query.
		FArtifactManifestEntry Writable;
		Writable.ItemId = TEXT("missing-writable-") + Id;
		Writable.Version = TEXT("1.0.0");
		Writable.DestinationPath = FString::Printf(TEXT("/Game/ArtifactInstallerTest_%s.bin"), *Id);
		Manifest->Entries.Insert(MoveTemp(Writable), 0);
		int32 Completions = 0;
		bool bPublishedFiles = false;
		TSharedPtr<FArtifactInstallRequest> Request;
		Request = Installer.CreateRequest(Options, [&](const FArtifactInstallStatus& Status)
		{
			if (!Status.FilesToDownload.IsEmpty()) { bPublishedFiles = true; Request->Cancel(); }
		}, [&](bool, const FText&) { ++Completions; });
		Request->Start();
		TestFalse(TEXT("Mixed manifest does not publish files or query"), bPublishedFiles);
		TestTrue(TEXT("Mixed manifest fails on read-only destination"), Request->GetStatus().State == EArtifactInstallState::Failed && Request->GetStatus().FailureMessage.BuildSourceString().Contains(TEXT("read-only")));
		TestEqual(TEXT("Mixed manifest completes once"), Completions, 1);
		TestFalse(TEXT("Mixed manifest releases install lock"), Installer.HasActiveRequest());
	});

	It(TEXT("rechecks every trusted local pin after the last download before Ready"), [this]()
	{
		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		if (!TestFalse(TEXT("No other install is active"), Installer.HasActiveRequest())) { return; }
		UArtifactDownloaderSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UArtifactDownloaderSubsystem>() : nullptr;
		if (!Subsystem) { AddInfo(TEXT("Skipping registration verification test: no real editor download subsystem")); return; }

		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		FArtifactManifestEntry First;
		First.ItemId = TEXT("registration-first-") + Id;
		First.Version = TEXT("1.0.0+Build");
		First.DestinationPath = FString::Printf(TEXT("/Temp/ArtifactInstallerRegister_%s/first.bin"), *Id);
		FArtifactManifestEntry Last;
		Last.ItemId = TEXT("registration-last-") + Id;
		Last.Version = TEXT("2.0.0+Build");
		Last.DestinationPath = FString::Printf(TEXT("/Temp/ArtifactInstallerRegister_%s/last.bin"), *Id);
		FString FirstPath;
		FString LastPath;
		if (!TestTrue(TEXT("First fixture destination resolves"), FPackageName::TryConvertLongPackageNameToFilename(First.DestinationPath, FirstPath))
			|| !TestTrue(TEXT("Last fixture destination resolves"), FPackageName::TryConvertLongPackageNameToFilename(Last.DestinationPath, LastPath))) { return; }
		FirstPath = FPaths::ConvertRelativePathToFull(FirstPath);
		LastPath = FPaths::ConvertRelativePathToFull(LastPath);
		const FString Folder = FPaths::GetPath(FirstPath);
		IFileManager& Disk = IFileManager::Get();
		if (!TestFalse(TEXT("Unique fixture folder does not exist"), Disk.DirectoryExists(*Folder))) { return; }
		if (!TestTrue(TEXT("Create fixture folder"), Disk.MakeDirectory(*Folder))) { return; }
		struct FFixtureCleanup
		{
			FString FirstPath;
			FString LastPath;
			FString Folder;
			~FFixtureCleanup()
			{
				IFileManager::Get().Delete(*(FirstPath + TEXT(".artifact")));
				IFileManager::Get().Delete(*(LastPath + TEXT(".artifact")));
				IFileManager::Get().Delete(*FirstPath);
				IFileManager::Get().Delete(*LastPath);
				IFileManager::Get().DeleteDirectory(*Folder);
			}
		} Cleanup{ FirstPath, LastPath, Folder };
		const FString Payload(TEXT("synthetic raw payload"));
		if (!TestTrue(TEXT("Write first payload"), FFileHelper::SaveStringToFile(Payload, *FirstPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			|| !TestTrue(TEXT("Write last payload"), FFileHelper::SaveStringToFile(Payload, *LastPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))) { return; }
		const int64 Size = Disk.FileSize(*LastPath);
		if (!TestTrue(TEXT("Payload sizes match and are nonzero"), Size > 0 && Disk.FileSize(*FirstPath) == Size)) { return; }
		const auto WriteRecord = [&](const FArtifactManifestEntry& File, const FString& Path, const FString& Version)
		{
			const FString Json = FString::Printf(TEXT("{\"item\":\"%s\",\"version\":\"%s\",\"size\":%lld}"), *File.ItemId, *Version, Size);
			return FFileHelper::SaveStringToFile(Json, *(Path + TEXT(".artifact")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		};
		const auto Check = [&](const TCHAR* Case, EArtifactInstallState Expected, const FString& FailedFile, bool bCancelRegistering = false)
		{
			int32 RegisteringUpdates = 0;
			int32 TerminalUpdates = 0;
			int32 Completions = 0;
			bool bSuccess = false;
			FText CompletionError;
			TSharedPtr<FArtifactInstallRequest> Request;
			Request = Installer.CreateRequest(FArtifactInstallOptions(), [&](const FArtifactInstallStatus& Status)
			{
				if (Status.State == EArtifactInstallState::Registering)
				{
					++RegisteringUpdates;
					if (bCancelRegistering) { Request->Cancel(); }
				}
				if (Status.State == EArtifactInstallState::Ready || Status.State == EArtifactInstallState::Failed) { ++TerminalUpdates; }
			}, [&](bool bInSuccess, const FText& Error) { ++Completions; bSuccess = bInSuccess; CompletionError = Error; });
			// Exercise the last download's completion directly; no query, transfer, or production path is used.
			Request->bStarted = true;
			Request->State = EArtifactInstallState::Acquiring;
			Request->Progress.State = EArtifactInstallState::Acquiring;
			Request->Subsystem = Subsystem;
			Request->Files = { First, Last };
			Request->MissingFiles.Add(1);
			Request->Progress.TotalBytes = Size;
			FArtifactInstallFileStatus& Row = Request->Progress.FilesToDownload.AddDefaulted_GetRef();
			Row.DestinationPath = Last.DestinationPath;
			Row.TotalBytes = Size;
			Row.bStarted = true;
			FArtifactProgress Done;
			Done.State = EArtifactDownloaderState::Done;
			Done.Version = Last.Version;
			Done.BytesDone = Size;
			Done.BytesTotal = Size;
			FArtifactOutcome Outcome;
			Outcome.Code = EArtifactOutcome::Ok;
			Outcome.Version = Last.Version;
			TArray<FString> Warnings;
			{
				FCaptureWarningContext Capture;
				Request->OnDownloadProgress(Done);
				Request->OnDownloadComplete(Outcome);
				Request->OnDownloadProgress(Done);
				Request->OnDownloadComplete(Outcome);
				Warnings = Capture.GetWarnings();
			}
			Warnings.RemoveAll([](const FString& Warning) { return !Warning.StartsWith(TEXT("Registration failed: stage=LocalVerification")); });
			TestEqual(FString::Printf(TEXT("%s: registration updates"), Case), RegisteringUpdates, 1);
			TestTrue(FString::Printf(TEXT("%s: terminal state"), Case), Request->GetStatus().State == Expected);
			TestEqual(FString::Printf(TEXT("%s: terminal updates"), Case), TerminalUpdates, bCancelRegistering ? 0 : 1);
			TestEqual(FString::Printf(TEXT("%s: completions"), Case), Completions, bCancelRegistering ? 0 : 1);
			TestEqual(FString::Printf(TEXT("%s: verification warnings"), Case), Warnings.Num(), Expected == EArtifactInstallState::Failed ? 1 : 0);
			if (!bCancelRegistering) { TestEqual(FString::Printf(TEXT("%s: completion result"), Case), bSuccess, Expected == EArtifactInstallState::Ready); }
			if (Expected == EArtifactInstallState::Failed)
			{
				const FString Message = CompletionError.BuildSourceString();
				TestTrue(FString::Printf(TEXT("%s: error identifies short filename"), Case), Message.Contains(FPaths::GetCleanFilename(FailedFile)));
				TestFalse(FString::Printf(TEXT("%s: error hides mounted path"), Case), Message.Contains(FailedFile));
				TestTrue(FString::Printf(TEXT("%s: error advises retry"), Case), Message.Contains(TEXT("Retry")));
			}
		};
		if (!TestTrue(TEXT("Write first trusted record"), WriteRecord(First, FirstPath, First.Version))) { return; }
		Check(TEXT("last record absent"), EArtifactInstallState::Failed, Last.DestinationPath);
		TestFalse(TEXT("Missing last record is not rewritten"), Disk.FileExists(*(LastPath + TEXT(".artifact"))));
		if (!TestTrue(TEXT("Write last trusted record"), WriteRecord(Last, LastPath, Last.Version))) { return; }
		Check(TEXT("both records exact"), EArtifactInstallState::Ready, FString());
		Check(TEXT("cancel during registration"), EArtifactInstallState::Cancelled, FString(), true);
		if (!TestTrue(TEXT("Remove first record"), Disk.Delete(*(FirstPath + TEXT(".artifact"))))) { return; }
		Check(TEXT("earlier record absent"), EArtifactInstallState::Failed, First.DestinationPath);
		if (!TestTrue(TEXT("Restore first record"), WriteRecord(First, FirstPath, First.Version))) { return; }
		if (!TestTrue(TEXT("Write mismatched last version"), WriteRecord(Last, LastPath, TEXT("2.0.0+build")))) { return; }
		Check(TEXT("last version mismatch"), EArtifactInstallState::Failed, Last.DestinationPath);
		FString Actual;
		TestTrue(TEXT("First payload unchanged"), FFileHelper::LoadFileToString(Actual, *FirstPath) && Actual == Payload);
		TestTrue(TEXT("Last payload unchanged"), FFileHelper::LoadFileToString(Actual, *LastPath) && Actual == Payload);
	});

	const auto CheckFailedQuery = [this](bool bBroadcastAccountChange)
	{
		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		if (!TestFalse(TEXT("No other install is active"), Installer.HasActiveRequest())) { return; }
		UArtifactDownloaderSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UArtifactDownloaderSubsystem>() : nullptr;
		if (!TestNotNull(TEXT("Real editor download subsystem"), Subsystem)) { return; }

		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		TStrongObjectPtr<UArtifactManifest> Manifest = MakeTransientManifest(Id);
		FArtifactManifestEntry& File = Manifest->Entries.AddDefaulted_GetRef();
		File.ItemId = TEXT("wizard-sign-in-test-") + Id;
		File.Version = TEXT("1.0.0");
		File.DestinationPath = FString::Printf(TEXT("/Game/ArtifactInstallerTest_%s.bin"), *Id);
		FString Filename;
		if (!TestTrue(TEXT("Destination has a mounted path"), FPackageName::TryConvertLongPackageNameToFilename(File.DestinationPath, Filename))) { return; }
		Filename = FPaths::ConvertRelativePathToFull(Filename);
		if (!TestFalse(TEXT("Unique target is not on disk"), FPaths::FileExists(Filename))) { return; }
		FArtifactLocalResult Local;
		if (!TestTrue(TEXT("Local version check succeeds"), Subsystem->GetLocalVersion(File.ItemId, Filename, Local))) { return; }
		if (!TestFalse(TEXT("No local version is installed"), Local.LocalVersion.IsSet())) { return; }

		FArtifactInstallOptions Options;
		Options.ManifestPath = Manifest->GetPathName();
		Options.DisplayName = FText::FromString(TEXT("Wizard test"));
		int32 EmptyCheckingUpdates = 0;
		int32 FileUpdates = 0;
		int32 FailedUpdates = 0;
		int32 Completions = 0;
		bool bInjected = false;
		bool bSuccess = true;
		FText CompletionError;
		FSignInBroadcastingAccount Account;
		TSharedPtr<FArtifactInstallRequest> Request;
		Request = Installer.CreateRequest(MoveTemp(Options), [&](const FArtifactInstallStatus& Status)
		{
			if (bInjected && Status.State == EArtifactInstallState::Failed)
			{
				++FailedUpdates;
				TestTrue(TEXT("Failure does not report ongoing activity"), Status.StatusMessage.IsEmpty());
				TestTrue(TEXT("Failed update identifies a download-info check failure"), Status.bDownloadInfoCheckFailed);
				TestFalse(TEXT("Download-info failure has no disk-space shortfall"), Status.DiskSpaceShortfall.IsSet());
				return;
			}
			if (bInjected || Status.State != EArtifactInstallState::Checking)
			{
				Request->Cancel();
				return;
			}
			TestFalse(TEXT("Checking has a status message"), Status.StatusMessage.IsEmpty());
			TestTrue(TEXT("Checking has no failure details"), Status.FailureMessage.IsEmpty());
			TestFalse(TEXT("Checking has no download-info check failure"), Status.bDownloadInfoCheckFailed);
			if (Status.FilesToDownload.IsEmpty())
			{
				if (++EmptyCheckingUpdates > 1) { Request->Cancel(); }
				return;
			}
			++FileUpdates;
			if (!TestEqual(TEXT("One missing file published"), Status.FilesToDownload.Num(), 1)) { Request->Cancel(); return; }
			if (!TestEqual(TEXT("Published destination"), Status.FilesToDownload[0].DestinationPath, File.DestinationPath)) { Request->Cancel(); return; }
			TestTrue(TEXT("Install lock held during checking"), Installer.HasActiveRequest());
			// Finish reenters this callback; inject before Start can reach QueryNext.
			bInjected = true;
			if (bBroadcastAccountChange)
			{
				// The downloader can ask for sign-in before delivering NotSignedIn.
				TestTrue(TEXT("Fake host starts sign-in and broadcasts synchronously"), Account.StartSignIn());
				TestTrue(TEXT("Checking invalidates the request during the broadcast"), Request->GetStatus().State == EArtifactInstallState::Failed);
			}
			FArtifactQueryResult Result;
			Result.Code = EArtifactOutcome::NotSignedIn;
			Result.Message = FText::FromString(TEXT("Your sign-in may have expired. Try again, or sign out and sign in again."));
			Request->OnQueryComplete(Result);
			if (Request->GetStatus().State != EArtifactInstallState::Failed) { Request->Cancel(); }
		}, [&](bool bInSuccess, const FText& Error)
		{
			++Completions;
			bSuccess = bInSuccess;
			CompletionError = Error;
		});
		if (bBroadcastAccountChange)
		{
			// Bind the fake only to this request, without changing the process-wide host.
			Request->WatchedAccount = &Account;
			Request->AccountChangedHandle = Request->WatchedAccount->OnAccountChanged().AddSP(Request.ToSharedRef(), &FArtifactInstallRequest::OnAccountChanged);
		}
		TArray<FString> Warnings;
		{
			FCaptureWarningContext Capture;
			Request->Start();
			Warnings = Capture.GetWarnings();
		}
		Warnings.RemoveAll([&File](const FString& Warning)
		{
			return !Warning.StartsWith(TEXT("Check failed:")) || !Warning.Contains(File.ItemId);
		});
		if (TestEqual(TEXT("Exactly one check-failure warning for the item"), Warnings.Num(), 1))
		{
			const TCHAR* Stage = bBroadcastAccountChange ? TEXT("AccountChange") : TEXT("QueryResult");
			const TCHAR* Reason = bBroadcastAccountChange ? TEXT("Editor account changed") : TEXT("NotSignedIn");
			const FString Expected = FString::Printf(TEXT("Check failed: stage=%s item=\"%s\" version=\"%s\" destination=\"%s\" reason=%s"),
				Stage, *File.ItemId, *File.Version, *File.DestinationPath, Reason);
			TestEqual(TEXT("Check warning includes the stage, item, pin, path, and reason"), Warnings[0], Expected);
		}
		TestEqual(TEXT("Initial checking update without files"), EmptyCheckingUpdates, 1);
		TestEqual(TEXT("Checking published missing files once"), FileUpdates, 1);
		TestTrue(TEXT("Injected query failure"), bInjected);
		TestEqual(TEXT("One failed update"), FailedUpdates, 1);
		TestTrue(TEXT("Request failed synchronously"), Request->GetStatus().State == EArtifactInstallState::Failed);
		TestTrue(TEXT("Final status identifies a download-info check failure"), Request->GetStatus().bDownloadInfoCheckFailed);
		TestFalse(TEXT("Final download-info failure has no disk-space shortfall"), Request->GetStatus().DiskSpaceShortfall.IsSet());
		TestEqual(TEXT("Completed once"), Completions, 1);
		TestFalse(TEXT("Completion reports failure"), bSuccess);
		const FText& Body = Request->GetStatus().FailureMessage;
		TestEqual(TEXT("Completion reports the failure body"), CompletionError.ToString(), Body.ToString());
		const FString& SourceBody = FTextInspector::GetSourceStringRef(Body);
		TestFalse(TEXT("Failure body does not expose the asset path"), SourceBody.Contains(File.DestinationPath));
		TestFalse(TEXT("Failure body does not claim the sign-in expired"), SourceBody.Contains(TEXT("expired"), ESearchCase::IgnoreCase));
		if (bBroadcastAccountChange)
		{
			TestTrue(TEXT("Failure body advises how to retry"), SourceBody.Contains(TEXT("current account")));
		}
		else
		{
			TestEqual(TEXT("Sign-in failure source text"), SourceBody, FString(TEXT("The download service couldn't verify your sign-in.")));
		}
		TestFalse(TEXT("Install lock released after failure"), Installer.HasActiveRequest());
	};

	It(TEXT("reports a query sign-in failure without starting a network request"), [CheckFailedQuery]() { CheckFailedQuery(false); });
	It(TEXT("reports a checking failure when host sign-in broadcasts before the query result"), [CheckFailedQuery]() { CheckFailedQuery(true); });

	It(TEXT("rejects changed download metadata without registering files"), [this]()
	{
		if (!TestFalse(TEXT("No other install is active"), FArtifactInstaller::Get().HasActiveRequest())) { return; }
		struct FCase
		{
			const TCHAR* Name;
			EArtifactDownloaderState State;
			int64 BytesTotal;
			const TCHAR* ProgressVersion;
			const TCHAR* OutcomeVersion;
			bool bFailsOnProgress;
		};
		constexpr int64 ExpectedBytes = 1234;
		const TCHAR* ExpectedVersion = TEXT("1.0.0+Build");
		const FCase Cases[] = {
			{ TEXT("downloading size"), EArtifactDownloaderState::Downloading, ExpectedBytes + 1, TEXT("1.0.0+Build"), TEXT("1.0.0+Build"), true },
			{ TEXT("verifying exact version"), EArtifactDownloaderState::Verifying, ExpectedBytes, TEXT("1.0.0+build"), TEXT("1.0.0+Build"), true },
			{ TEXT("cached result size"), EArtifactDownloaderState::Done, ExpectedBytes + 1, TEXT("1.0.0+Build"), TEXT("1.0.0+Build"), false },
			{ TEXT("outcome exact version"), EArtifactDownloaderState::Done, ExpectedBytes, TEXT("1.0.0+Build"), TEXT("1.0.0+build"), false },
		};
		for (const FCase& Case : Cases)
		{
			int32 FailedUpdates = 0;
			int32 RegisteringUpdates = 0;
			int32 Completions = 0;
			bool bSuccess = true;
			FText CompletionError;
			TSharedPtr<FArtifactInstallRequest> Request;
			Request = FArtifactInstaller::Get().CreateRequest(FArtifactInstallOptions(), [&](const FArtifactInstallStatus& Status)
			{
				if (Status.State == EArtifactInstallState::Failed) { ++FailedUpdates; }
				if (Status.State == EArtifactInstallState::Registering)
				{
					++RegisteringUpdates;
					// A regression must not proceed to discovery or any file access.
					Request->Cancel();
				}
			}, [&](bool bInSuccess, const FText& Error)
			{
				++Completions;
				bSuccess = bInSuccess;
				CompletionError = Error;
			});
			Request->bStarted = true;
			Request->State = EArtifactInstallState::Acquiring;
			Request->Progress.State = EArtifactInstallState::Acquiring;
			Request->Progress.TotalBytes = ExpectedBytes;
			FArtifactManifestEntry& File = Request->Files.AddDefaulted_GetRef();
			File.ItemId = TEXT("synthetic-metadata-test");
			File.Version = ExpectedVersion;
			File.DestinationPath = TEXT("/Game/SyntheticMetadataTest.bin");
			Request->MissingFiles.Add(0);
			Request->NextFile = 0;
			FArtifactInstallFileStatus& Row = Request->Progress.FilesToDownload.AddDefaulted_GetRef();
			Row.DestinationPath = File.DestinationPath;
			Row.TotalBytes = ExpectedBytes;
			Row.bStarted = true;

			FArtifactProgress Value;
			Value.State = Case.State;
			Value.BytesDone = Case.BytesTotal;
			Value.BytesTotal = Case.BytesTotal;
			Value.Version = Case.ProgressVersion;
			FArtifactOutcome Outcome;
			Outcome.Code = EArtifactOutcome::Ok;
			Outcome.Version = Case.OutcomeVersion;
			TArray<FString> Warnings;
			{
				FCaptureWarningContext Capture;
				Request->OnDownloadProgress(Value);
				if (Case.bFailsOnProgress)
				{
					TestTrue(FString::Printf(TEXT("%s: fails immediately on progress"), Case.Name), Request->GetStatus().State == EArtifactInstallState::Failed);
					// Do not let a regression advance into registration on the synthetic request.
					if (Request->GetStatus().State != EArtifactInstallState::Failed) { Request->Cancel(); }
				}
				else
				{
					TestTrue(FString::Printf(TEXT("%s: Done waits for outcome"), Case.Name), Request->GetStatus().State == EArtifactInstallState::Acquiring);
					TestFalse(FString::Printf(TEXT("%s: Done does not complete the row"), Case.Name), Request->GetStatus().FilesToDownload[0].bComplete);
					if (Case.BytesTotal != ExpectedBytes)
					{
						TestEqual(FString::Printf(TEXT("%s: wrong size is not credited"), Case.Name), Request->GetStatus().FilesToDownload[0].CompletedBytes, int64(0));
					}
				}
				Request->OnDownloadComplete(Outcome);
				// Late duplicate notifications must not trigger another completion.
				Request->OnDownloadProgress(Value);
				Request->OnDownloadComplete(Outcome);
				Warnings = Capture.GetWarnings();
			}
			Warnings.RemoveAll([&Case](const FString& Warning)
			{
				return !Warning.StartsWith(Case.bFailsOnProgress ? TEXT("Download metadata changed:") : TEXT("Download metadata changed on completion:"));
			});
			TestEqual(FString::Printf(TEXT("%s: one metadata warning"), Case.Name), Warnings.Num(), 1);
			TestTrue(FString::Printf(TEXT("%s: terminal failure"), Case.Name), Request->GetStatus().State == EArtifactInstallState::Failed);
			TestFalse(FString::Printf(TEXT("%s: row is not complete"), Case.Name), Request->GetStatus().FilesToDownload[0].bComplete);
			TestEqual(FString::Printf(TEXT("%s: no registration"), Case.Name), RegisteringUpdates, 0);
			TestEqual(FString::Printf(TEXT("%s: one failed update"), Case.Name), FailedUpdates, 1);
			TestEqual(FString::Printf(TEXT("%s: one completion"), Case.Name), Completions, 1);
			TestFalse(FString::Printf(TEXT("%s: completion reports failure"), Case.Name), bSuccess);
			TestFalse(FString::Printf(TEXT("%s: failure has details"), Case.Name), CompletionError.IsEmpty());
			TestEqual(FString::Printf(TEXT("%s: completion reports the failure"), Case.Name), CompletionError.ToString(), Request->GetStatus().FailureMessage.ToString());
		}
	});

	It(TEXT("fails low disk space after a successful synthetic query before downloading"), [this]()
	{
		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		if (!TestFalse(TEXT("No other install is active"), Installer.HasActiveRequest())) { return; }
		UArtifactDownloaderSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UArtifactDownloaderSubsystem>() : nullptr;
		if (!TestNotNull(TEXT("Real editor download subsystem"), Subsystem)) { return; }

		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		TStrongObjectPtr<UArtifactManifest> Manifest = MakeTransientManifest(Id);
		FArtifactManifestEntry& File = Manifest->Entries.AddDefaulted_GetRef();
		File.ItemId = TEXT("wizard-disk-space-test-") + Id;
		File.Version = TEXT("1.0.0");
		File.DestinationPath = FString::Printf(TEXT("/Game/ArtifactInstallerTest_%s.bin"), *Id);
		FString Filename;
		if (!TestTrue(TEXT("Destination has a mounted path"), FPackageName::TryConvertLongPackageNameToFilename(File.DestinationPath, Filename))) { return; }
		Filename = FPaths::ConvertRelativePathToFull(Filename);
		if (!TestFalse(TEXT("Unique target is not on disk"), FPaths::FileExists(Filename))) { return; }
		FArtifactLocalResult Local;
		if (!TestTrue(TEXT("Local version check succeeds"), Subsystem->GetLocalVersion(File.ItemId, Filename, Local))) { return; }
		if (!TestFalse(TEXT("No local version is installed"), Local.LocalVersion.IsSet())) { return; }

		FArtifactInstallOptions Options;
		Options.ManifestPath = Manifest->GetPathName();
		Options.DisplayName = FText::FromString(TEXT("Wizard test"));
		constexpr int64 Size = 1234;
		int32 EmptyCheckingUpdates = 0;
		int32 FileUpdates = 0;
		int32 FailedUpdates = 0;
		int32 Completions = 0;
		bool bInjected = false;
		bool bSuccess = true;
		FText CompletionError;
		TSharedPtr<FArtifactInstallRequest> Request;
		Request = Installer.CreateRequest(MoveTemp(Options), [&](const FArtifactInstallStatus& Status)
		{
			TestTrue(TEXT("Forced failure request never publishes partial disk-space snapshots"), Status.DestinationDiskSpace.IsEmpty());
			if (Status.State == EArtifactInstallState::Failed)
			{
				++FailedUpdates;
				if (TestTrue(TEXT("Failed update has a disk-space shortfall"), Status.DiskSpaceShortfall.IsSet()))
				{
					TestTrue(TEXT("Shortfall required bytes cover the payload"), Status.DiskSpaceShortfall->RequiredBytes >= uint64(Size));
					TestEqual(TEXT("Shortfall available bytes are synthetic zero"), Status.DiskSpaceShortfall->AvailableBytes, uint64(0));
				}
				return;
			}
			TestFalse(TEXT("Checking has no disk-space shortfall"), Status.DiskSpaceShortfall.IsSet());
			// Injection reenters this callback; cancel unexpected updates before a real query can start.
			if (bInjected || Status.State != EArtifactInstallState::Checking) { Request->Cancel(); return; }
			if (Status.FilesToDownload.IsEmpty())
			{
				if (++EmptyCheckingUpdates > 1) { Request->Cancel(); }
				return;
			}
			++FileUpdates;
			if (!TestEqual(TEXT("One missing file published"), Status.FilesToDownload.Num(), 1)) { Request->Cancel(); return; }
			if (!TestEqual(TEXT("Published destination"), Status.FilesToDownload[0].DestinationPath, File.DestinationPath)) { Request->Cancel(); return; }
			TestTrue(TEXT("Install lock held during checking"), Installer.HasActiveRequest());
			bInjected = true;
			FArtifactQueryResult Result;
			Result.Code = EArtifactOutcome::Ok;
			FArtifactVersionInfo& Version = Result.Versions.AddDefaulted_GetRef();
			Version.Version = File.Version;
			Version.Size = Size;
			Request->OnQueryComplete(Result);
			if (Request->GetStatus().State != EArtifactInstallState::Failed) { Request->Cancel(); }
		}, [&](bool bInSuccess, const FText& Error)
		{
			++Completions;
			bSuccess = bInSuccess;
			CompletionError = Error;
		});
		Request->bForceLowDiskSpaceForTest = true;
		TArray<FString> Warnings;
		{
			FCaptureWarningContext Capture;
			Request->Start();
			Warnings = Capture.GetWarnings();
		}
		Warnings.RemoveAll([](const FString& Warning) { return !Warning.StartsWith(TEXT("Disk space check failed:")); });
		TestEqual(TEXT("One disk-space warning"), Warnings.Num(), 1);
		TestEqual(TEXT("Initial checking update without files"), EmptyCheckingUpdates, 1);
		TestEqual(TEXT("Checking published missing files once"), FileUpdates, 1);
		TestTrue(TEXT("Successful query was injected"), bInjected);
		TestEqual(TEXT("One failed update"), FailedUpdates, 1);
		TestEqual(TEXT("Completed once"), Completions, 1);
		TestFalse(TEXT("Completion reports failure"), bSuccess);
		const FArtifactInstallStatus& Status = Request->GetStatus();
		TestTrue(TEXT("Request failed synchronously"), Status.State == EArtifactInstallState::Failed);
		TestTrue(TEXT("Failed request retains no disk-space snapshots"), Status.DestinationDiskSpace.IsEmpty());
		TestTrue(TEXT("Failure identifies insufficient space"), Status.DiskSpaceFailure == EArtifactInstallDiskSpaceFailure::InsufficientSpace);
		TestFalse(TEXT("Disk space is not a download-info check failure"), Status.bDownloadInfoCheckFailed);
		TestTrue(TEXT("Size is known"), Status.bSizeKnown);
		TestEqual(TEXT("Known total size"), Status.TotalBytes, Size);
		TestFalse(TEXT("Failure text is nonempty"), Status.FailureMessage.IsEmpty());
		const FString SourceBody = Status.FailureMessage.BuildSourceString();
		TestTrue(TEXT("Failure advises freeing space"), SourceBody.Contains(TEXT("Free up space"), ESearchCase::IgnoreCase));
		TestTrue(TEXT("Failure advises retrying"), SourceBody.Contains(TEXT("try again"), ESearchCase::IgnoreCase));
		TestEqual(TEXT("Completion reports the failure body"), CompletionError.ToString(), Status.FailureMessage.ToString());
		Request->ConfirmDownloadSize();
		TestTrue(TEXT("Confirmation cannot advance a failed request"), Request->GetStatus().State == EArtifactInstallState::Failed);
		Request->StartDownload();
		TestTrue(TEXT("StartDownload cannot advance a failed request"), Request->GetStatus().State == EArtifactInstallState::Failed);
		if (TestEqual(TEXT("Failed request retains one file"), Status.FilesToDownload.Num(), 1))
		{
			TestFalse(TEXT("Download did not start"), Status.FilesToDownload[0].bStarted);
		}
		TestEqual(TEXT("Actions do not trigger another completion"), Completions, 1);
		TestFalse(TEXT("Install lock released after failure"), Installer.HasActiveRequest());
	});

	It(TEXT("rejects out-of-order wizard actions while checking missing local files"), [this]()
	{
		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		if (!TestFalse(TEXT("No other install is active"), Installer.HasActiveRequest())) { return; }
		UArtifactDownloaderSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UArtifactDownloaderSubsystem>() : nullptr;
		if (!TestNotNull(TEXT("Real editor download subsystem"), Subsystem)) { return; }

		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		TStrongObjectPtr<UArtifactManifest> Manifest = MakeTransientManifest(Id);
		FArtifactManifestEntry& File = Manifest->Entries.AddDefaulted_GetRef();
		File.ItemId = TEXT("wizard-test-") + Id;
		File.Version = TEXT("1.0.0");
		File.DestinationPath = FString::Printf(TEXT("/Game/ArtifactInstallerTest_%s.bin"), *Id);
		FString Filename;
		if (!TestTrue(TEXT("Destination has a mounted path"), FPackageName::TryConvertLongPackageNameToFilename(File.DestinationPath, Filename))) { return; }
		Filename = FPaths::ConvertRelativePathToFull(Filename);
		if (!TestFalse(TEXT("Unique target is not on disk"), FPaths::FileExists(Filename))) { return; }
		FArtifactLocalResult Local;
		if (!TestTrue(TEXT("Local version check succeeds"), Subsystem->GetLocalVersion(File.ItemId, Filename, Local))) { return; }
		if (!TestFalse(TEXT("No local version is installed"), Local.LocalVersion.IsSet())) { return; }

		FArtifactInstallOptions Options;
		Options.ManifestPath = Manifest->GetPathName();
		Options.DisplayName = FText::FromString(TEXT("Wizard test"));
		int32 EmptyCheckingUpdates = 0;
		int32 FileUpdates = 0;
		int32 Completions = 0;
		bool bExercisingActions = false;
		TSharedPtr<FArtifactInstallRequest> Request;
		Request = Installer.CreateRequest(MoveTemp(Options), [&](const FArtifactInstallStatus& Status)
		{
			// Cancel on an unexpected or reentrant update too, before a query can start.
			if (bExercisingActions || Status.State != EArtifactInstallState::Checking)
			{
				Request->Cancel();
				return;
			}
			if (Status.FilesToDownload.IsEmpty())
			{
				if (++EmptyCheckingUpdates > 1) { Request->Cancel(); }
				return;
			}
			++FileUpdates;
			bExercisingActions = true;
			TestTrue(TEXT("Install lock held during checking"), Installer.HasActiveRequest());
			TestEqual(TEXT("One missing file published"), Status.FilesToDownload.Num(), 1);
			TestEqual(TEXT("Published destination"), Status.FilesToDownload[0].DestinationPath, File.DestinationPath);
			Request->ConfirmDownloadSize();
			TestTrue(TEXT("Confirm cannot advance checking"), Request->GetStatus().State == EArtifactInstallState::Checking);
			Request->AcceptAgreement(TEXT("unexpected"), 1, Status.AgreementRevision);
			TestTrue(TEXT("Accept cannot advance checking"), Request->GetStatus().State == EArtifactInstallState::Checking);
			TestTrue(TEXT("No agreement accepted"), Request->GetStatus().AcceptedAgreements.IsEmpty());
			Request->StartDownload();
			TestTrue(TEXT("StartDownload cannot advance checking"), Request->GetStatus().State == EArtifactInstallState::Checking);
			Request->Cancel();
		}, [&](bool, const FText&) { ++Completions; });
		Request->Start();
		TestEqual(TEXT("Initial checking update without files"), EmptyCheckingUpdates, 1);
		TestEqual(TEXT("Checking published missing files once"), FileUpdates, 1);
		TestTrue(TEXT("Cancelled synchronously"), Request->GetStatus().State == EArtifactInstallState::Cancelled);
		TestFalse(TEXT("Install lock released after cancellation"), Installer.HasActiveRequest());
		Request->ConfirmDownloadSize();
		Request->AcceptAgreement(TEXT("unexpected"), 1, Request->GetStatus().AgreementRevision);
		Request->StartDownload();
		Request->Start();
		TestTrue(TEXT("Cancelled request stays cancelled"), Request->GetStatus().State == EArtifactInstallState::Cancelled);
		Request.Reset();
		TestEqual(TEXT("Cancellation suppresses completion"), Completions, 0);
	});

	It(TEXT("broadcasts observational lifecycle delegates for started, status, and cancel events"), [this]()
	{
		FArtifactInstaller& Installer = FArtifactInstaller::Get();
		if (!TestFalse(TEXT("No other install is active"), Installer.HasActiveRequest())) { return; }

		int32 StartedCount = 0;
		int32 StatusCount = 0;
		int32 CanceledCount = 0;
		int32 RequestCanceledCount = 0;
		EArtifactInstallState LastObservedState = EArtifactInstallState::Checking;

		const FDelegateHandle StartedHandle = Installer.OnRequestStarted().AddLambda([&](const TSharedRef<FArtifactInstallRequest>&)
		{
			++StartedCount;
		});
		const FDelegateHandle StatusHandle = Installer.OnRequestStatusChanged().AddLambda([&](const TSharedRef<FArtifactInstallRequest>&, const FArtifactInstallStatus& Status)
		{
			++StatusCount;
			LastObservedState = Status.State;
		});
		const FDelegateHandle CanceledHandle = Installer.OnRequestCancelled().AddLambda([&](const FArtifactInstallRequest&)
		{
			++CanceledCount;
		});

		const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const TStrongObjectPtr<UArtifactManifest> Manifest = MakeTransientManifest(Id);
		FArtifactInstallOptions Options;
		Options.ManifestPath = Manifest->GetPathName();
		Options.DisplayName = FText::FromString(TEXT("Lifecycle test"));

		// Invalid empty manifest should broadcast started and Failed status, not canceled.
		TSharedPtr<FArtifactInstallRequest> FailedRequest = Installer.CreateRequest(Options, {}, {});
		FailedRequest->OnCancelled().AddLambda([&]() { ++RequestCanceledCount; });
		FailedRequest->Start();
		TestEqual(TEXT("Started broadcast once for failed request"), StartedCount, 1);
		TestTrue(TEXT("Status broadcast for failed request"), StatusCount >= 1);
		TestTrue(TEXT("Last observed state is Failed"), LastObservedState == EArtifactInstallState::Failed);
		TestEqual(TEXT("No cancel broadcast for failed request"), CanceledCount, 0);
		TestEqual(TEXT("No per-request cancel broadcast for failed request"), RequestCanceledCount, 0);

		// A valid missing-file manifest canceled during Checking should broadcast both per-request and global cancel.
		FArtifactManifestEntry& File = Manifest->Entries.AddDefaulted_GetRef();
		File.ItemId = TEXT("lifecycle-cancel-") + Id;
		File.Version = TEXT("1.0.0");
		File.DestinationPath = FString::Printf(TEXT("/Game/ArtifactInstallerLifecycle_%s.bin"), *Id);

		TSharedPtr<FArtifactInstallRequest> CanceledRequest;
		CanceledRequest = Installer.CreateRequest(Options, [&CanceledRequest](const FArtifactInstallStatus&)
		{
			CanceledRequest->Cancel();
		}, {});
		CanceledRequest->OnCancelled().AddLambda([&]() { ++RequestCanceledCount; });
		CanceledRequest->Start();

		TestEqual(TEXT("Started broadcast for second request"), StartedCount, 2);
		TestEqual(TEXT("Global cancel broadcast once"), CanceledCount, 1);
		TestEqual(TEXT("Per-request cancel broadcast once"), RequestCanceledCount, 1);

		// Dropping the last shared pointer to an active request must still broadcast global cancel without asserting.
		{
			TSharedPtr<FArtifactInstallRequest> DroppedRequest = Installer.CreateRequest(Options, {}, {});
			DroppedRequest->Start();
			TestTrue(TEXT("Dropped request is active before release"), Installer.HasActiveRequest());
		}
		TestFalse(TEXT("Dropped request releases install lock"), Installer.HasActiveRequest());
		TestEqual(TEXT("Global cancel broadcast when active request is destroyed"), CanceledCount, 2);

		Installer.OnRequestStarted().Remove(StartedHandle);
		Installer.OnRequestStatusChanged().Remove(StatusHandle);
		Installer.OnRequestCancelled().Remove(CanceledHandle);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
