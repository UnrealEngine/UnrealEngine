// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CaptureManagerIngestPreparation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetToolsModule.h"
#include "Containers/VersePath.h"
#include "HAL/IConsoleManager.h"
#include "IAssetTools.h"
#include "Misc/AutomationTest.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Settings/CaptureManagerEditorSettings.h"

namespace UE::CaptureManager::IngestPreparationTests
{

struct FScopedEditorSettingsRestore
{
	UCaptureManagerEditorSettings* Settings = nullptr;
	FDirectoryPath ImportDirectory;
	FString CaptureDataAssetName;
	FString ImageSequenceAssetName;
	FString AudioAssetName;

	FScopedEditorSettingsRestore()
	{
		Settings = GetMutableDefault<UCaptureManagerEditorSettings>();
		if (Settings)
		{
			ImportDirectory = Settings->ImportDirectory;
			CaptureDataAssetName = Settings->CaptureDataAssetName;
			ImageSequenceAssetName = Settings->ImageSequenceAssetName;
			AudioAssetName = Settings->SoundwaveAssetName;
		}
	}

	~FScopedEditorSettingsRestore()
	{
		if (Settings)
		{
			Settings->ImportDirectory = ImportDirectory;
			Settings->CaptureDataAssetName = CaptureDataAssetName;
			Settings->ImageSequenceAssetName = ImageSequenceAssetName;
			Settings->SoundwaveAssetName = AudioAssetName;
		}
	}
};

struct FScopedVerseAssetNameRules
{
	const FName OwnerName = TEXT("CaptureManagerIngestPreparationTests");
	bool bRegistered = false;
	IConsoleVariable* EnforceCVar = nullptr;
	bool bPreviousEnforceValue = true;

	FScopedVerseAssetNameRules()
	{
		EnforceCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.EnforceIdentifierNames"));
		if (EnforceCVar)
		{
			bPreviousEnforceValue = EnforceCVar->GetBool();
			if (!bPreviousEnforceValue)
			{
				EnforceCVar->SetWithCurrentPriority(true);
			}
		}

		IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
		// In UEFN, SolarisEditor registers Verse identifier rules; in plain UE, register matching
		// delegates for the duration of the test so the sanitization path is always exercised.
		if (AssetTools.IsNameAllowed(TEXT("07_Test")))
		{
			AssetTools.RegisterIsNameAllowedDelegate(OwnerName, FIsNameAllowed::CreateLambda(
				[](const FString& InName, FText* OutError)
				{
					return UE::Core::FVersePath::IsValidIdent(*InName, OutError);
				}));
			AssetTools.RegisterSanitizeNameDelegate(OwnerName, FSanitizeName::CreateLambda(
				[](FString& InOutName)
				{
					InOutName = UE::Core::MakeValidVerseIdentifier(InOutName, TEXT("Asset"));
				}));
			bRegistered = true;
		}
	}

	~FScopedVerseAssetNameRules()
	{
		if (bRegistered)
		{
			IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
			AssetTools.UnregisterIsNameAllowedDelegate(OwnerName);
			AssetTools.UnregisterSanitizeNameDelegate(OwnerName);
		}
		if (EnforceCVar && !bPreviousEnforceValue)
		{
			EnforceCVar->SetWithCurrentPriority(bPreviousEnforceValue);
		}
	}
};

} // namespace UE::CaptureManager::IngestPreparationTests

namespace UE::CaptureManager
{

static constexpr EAutomationTestFlags IngestPreparationTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetNamingStrategySanitizesNumericFolderTest,
	"CaptureManager.IngestPreparation.AssetNaming.SanitizesLeadingDigitFolderSegment",
	IngestPreparationTestFlags)

bool FAssetNamingStrategySanitizesNumericFolderTest::RunTest(const FString& InParameters)
{
	using namespace IngestPreparationTests;

	FScopedEditorSettingsRestore RestoreSettings;
	if (!TestNotNull(TEXT("CaptureManagerEditorSettings"), RestoreSettings.Settings))
	{
		return false;
	}

	FScopedVerseAssetNameRules VerseRules;

	// Use an explicitly mounted, writable test root so this test is independent of /Game writability (e.g. UEFN).
	const FString TestMountName = TEXT("CaptureManagerIngestNumericFolderTest");
	const FString MountRoot = TEXT("/") + TestMountName + TEXT("/");
	const FString MountDir = FPaths::AutomationTransientDir() / TestMountName;
	const FName PermissionOwner = TEXT("CaptureManagerIngestNumericFolderTest");
	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
	FPackageName::RegisterMountPoint(MountRoot, MountDir);
	AssetTools.GetWritableFolderPermissionList()->AddAllowListItem(PermissionOwner, TEXT("/") + TestMountName);
	ON_SCOPE_EXIT
	{
		AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(PermissionOwner);
		FPackageName::UnRegisterMountPoint(MountRoot, MountDir);
	};

	RestoreSettings.Settings->ImportDirectory.Path = FString::Printf(TEXT("/%s/CaptureManager/Imports/{device}/{slate}_{take}"), *TestMountName);

	FIngestCaptureData CaptureData;
	CaptureData.Slate = TEXT("07_BossDance_Crop");
	CaptureData.TakeNumber = 1;

	const FAssetNamingStrategy Strategy(CaptureData, TEXT("id"), TEXT("Mono Video Ingest"));
	const FString ImportFolder = Strategy.GetImportFolder();

	TestEqual(TEXT("Leading-digit folder segment is sanitized"), ImportFolder,
		FString::Printf(TEXT("/%s/CaptureManager/Imports/Mono_Video_Ingest/_07_BossDance_Crop_1"), *TestMountName));

	TArray<FString> Segments;
	ImportFolder.ParseIntoArray(Segments, TEXT("/"), true);
	for (int32 Index = 1; Index < Segments.Num(); ++Index)
	{
		FText ErrorMessage;
		TestTrue(FString::Printf(TEXT("Folder segment '%s' is allowed"), *Segments[Index]),
			AssetTools.IsNameAllowed(Segments[Index], &ErrorMessage));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetNamingStrategyPreservesMountPointTest,
	"CaptureManager.IngestPreparation.AssetNaming.PreservesGuidMountPoint",
	IngestPreparationTestFlags)

bool FAssetNamingStrategyPreservesMountPointTest::RunTest(const FString& InParameters)
{
	using namespace IngestPreparationTests;

	FScopedEditorSettingsRestore RestoreSettings;
	if (!TestNotNull(TEXT("CaptureManagerEditorSettings"), RestoreSettings.Settings))
	{
		return false;
	}

	FScopedVerseAssetNameRules VerseRules;

	// A UEFN project root is a GUID (starts with a hex digit and contains hyphens), which is
	// never a Verse identifier and must not be altered.
	const FString GuidMountPoint = TEXT("09e9f8e4-bb96-21da-2d06-1975680e639a");
	const FName PermissionOwner = TEXT("CaptureManagerIngestPreparationMountPointTest");
	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
	const FString MountRoot = TEXT("/") + GuidMountPoint + TEXT("/");
	const FString DummyContentDir = FPaths::ProjectSavedDir() / TEXT("CaptureManagerMountTest");
	FPackageName::RegisterMountPoint(MountRoot, DummyContentDir);
	AssetTools.GetWritableFolderPermissionList()->AddAllowListItem(PermissionOwner, TEXT("/") + GuidMountPoint);
	ON_SCOPE_EXIT
	{
		AssetTools.GetWritableFolderPermissionList()->UnregisterOwner(PermissionOwner);
		FPackageName::UnRegisterMountPoint(MountRoot, DummyContentDir);
	};

	RestoreSettings.Settings->ImportDirectory.Path = FString::Printf(TEXT("/%s/CaptureManager/Imports/{device}/{slate}_{take}"), *GuidMountPoint);

	FIngestCaptureData CaptureData;
	CaptureData.Slate = TEXT("07_BossDance_Crop");
	CaptureData.TakeNumber = 1;

	const FAssetNamingStrategy Strategy(CaptureData, TEXT("id"), TEXT("Mono Video Ingest"));
	const FString ImportFolder = Strategy.GetImportFolder();

	TestEqual(TEXT("Mount point is preserved while child folder segments are sanitized"), ImportFolder,
		FString::Printf(TEXT("/%s/CaptureManager/Imports/Mono_Video_Ingest/_07_BossDance_Crop_1"), *GuidMountPoint));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetNamingStrategySanitizesAssetNamesTest,
	"CaptureManager.IngestPreparation.AssetNaming.SanitizesDisallowedAssetNames",
	IngestPreparationTestFlags)

bool FAssetNamingStrategySanitizesAssetNamesTest::RunTest(const FString& InParameters)
{
	using namespace IngestPreparationTests;

	FScopedEditorSettingsRestore RestoreSettings;
	if (!TestNotNull(TEXT("CaptureManagerEditorSettings"), RestoreSettings.Settings))
	{
		return false;
	}

	FScopedVerseAssetNameRules VerseRules;

	// Custom templates without an alphabetic prefix can produce asset names starting with a digit
	// or containing hyphens (disallowed in Verse identifiers).
	RestoreSettings.Settings->CaptureDataAssetName = TEXT("{slate}_{take}");
	RestoreSettings.Settings->ImageSequenceAssetName = TEXT("{name}-{slate}_{take}");
	RestoreSettings.Settings->SoundwaveAssetName = TEXT("{name}_{take}");

	FIngestCaptureData CaptureData;
	CaptureData.Slate = TEXT("07-BossDance");
	CaptureData.TakeNumber = 1;

	FIngestCaptureData::FVideo Video;
	Video.Name = TEXT("01-cam");

	FIngestCaptureData::FAudio Audio;
	Audio.Name = TEXT("02-mic");

	const FAssetNamingStrategy Strategy(CaptureData, TEXT("id"), TEXT("Mono Video Ingest"));
	const FString CaptureDataName = Strategy.GetCaptureDataAssetName();
	const FString ImageSeqName = Strategy.GetImageSequenceAssetName(Video, FFrameRate(30, 1));
	const FString AudioName = Strategy.GetAudioAssetName(Audio);

	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();
	TestTrue(FString::Printf(TEXT("CaptureData name '%s' is allowed"), *CaptureDataName), AssetTools.IsNameAllowed(CaptureDataName));
	TestTrue(FString::Printf(TEXT("ImageSequence name '%s' is allowed"), *ImageSeqName), AssetTools.IsNameAllowed(ImageSeqName));
	TestTrue(FString::Printf(TEXT("Audio name '%s' is allowed"), *AudioName), AssetTools.IsNameAllowed(AudioName));

	// Already-valid names must pass through unchanged.
	RestoreSettings.Settings->CaptureDataAssetName = TEXT("CD_{slate}_{take}");
	CaptureData.Slate = TEXT("07_BossDance_Crop");
	const FAssetNamingStrategy ValidStrategy(CaptureData, TEXT("id"), TEXT("Mono Video Ingest"));
	TestEqual(TEXT("Valid prefixed asset name is unchanged"), ValidStrategy.GetCaptureDataAssetName(),
		FString(TEXT("CD_07_BossDance_Crop_1")));

	return true;
}

} // namespace UE::CaptureManager

#endif // WITH_DEV_AUTOMATION_TESTS
