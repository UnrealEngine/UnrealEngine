// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationVendor.h"
#include "LocalizationVendorSmartlingConfig.h"

#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HttpModule.h"
#include "LocalizationFileUtil.h"
#include "LocalizationPipelineTestUtil.h"
#include "LocalizationProjectInfo.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "TestHarness.h"

namespace UE::Localization::Pipeline::Tests
{

namespace
{
	/** Answers Smartling's endpoints from the HTTP module's mock responses, so nothing leaves the machine, and gives the
	 * vendor an account to log in with. */
	class FScopedMockSmartling
	{
	public:
		FScopedMockSmartling()
		{
			FHttpModule::Get();
			MockResponses = IConsoleManager::Get().FindConsoleVariable(TEXT("http.UrlPatternsToMockResponse"));
			REQUIRE(MockResponses != nullptr);
			PreviousValue = MockResponses->GetString();

			// Most specific first: the first pattern a URL contains answers it
			MockResponses->Set(
				TEXT("api.smartling.com/auth-api/v2/authenticate->200++{\"response\":{\"data\":{\"accessToken\":\"token\",\"refreshToken\":\"refresh\",\"expiresIn\":3600,\"refreshExpiresIn\":3600}}} ")
				TEXT("api.smartling.com/files-api/v2/projects/TestProject/files/list->200++{\"response\":{\"data\":{\"items\":[{\"fileUri\":\"Game_Main.po\"}],\"totalCount\":1}}} ")
				TEXT("api.smartling.com/files-api/v2/projects/TestProject/locales/fr/file->200++msgstr-from-smartling"),
				ECVF_SetByCode);

			SmartlingCredentials::SetResolver([](FName, FSmartlingConfig& OutConfig)
			{
				OutConfig.ProjectId = TEXT("TestProject");
				OutConfig.UserId = TEXT("TestUser");
				OutConfig.UserSecret = TEXT("TestSecret");
				return true;
			});
		}

		~FScopedMockSmartling()
		{
			SmartlingCredentials::SetResolver(nullptr);
			MockResponses->Set(*PreviousValue, ECVF_SetByCode);
		}

	private:
		IConsoleVariable* MockResponses = nullptr;
		FString PreviousValue;
	};

	FProjectImportExportInfo MakeImportInfo()
	{
		FProjectImportExportInfo Info;
		Info.DestinationPath = TEXT("Content/Localization/Game");
		Info.ManifestName = TEXT("Game.manifest");
		Info.ArchiveName = TEXT("Game.archive");
		Info.PortableObjectName = TEXT("Game.po");
		Info.NativeCulture = TEXT("en");
		Info.CulturesToGenerate = { TEXT("en"), TEXT("fr") };
		return Info;
	}
}

TEST_CASE("System::Localization::Pipeline::Smartling::Download", "[LocalizationPipeline]")
{
	const FScopedMockSmartling MockSmartling;
	FScopedTestDirectory TestDirectory;

	FVendorTarget Target;
	Target.ProjectName = TEXT("Game");
	Target.RootWorkingDirectory = TestDirectory.GetPath();

	const FProjectImportExportInfo ImportInfo = MakeImportInfo();
	const FString HeldFile = ImportInfo.GetPortableObjectFilePath(Target.RootWorkingDirectory, TEXT("fr"), FString());
	REQUIRE(WriteTestFile(HeldFile, TEXT("msgstr-held")));

	SECTION("A download writes over the file held, and counts it as changed")
	{
		FVendorContext Context;
		Context.LocalizationBranchName = TEXT("Main");

		TUniquePtr<ILocalizationVendor> Vendor = FVendorRegistry::Create(TEXT("Smartling"), Context);
		REQUIRE(Vendor.IsValid());
		REQUIRE(Vendor->Initialize());

		const FVendorResult Result = Vendor->DownloadProject(Target, ImportInfo);
		CHECK(Result.bSucceeded);
		CHECK(Result.NumSucceeded == 1);
		CHECK(Result.NumChanged == 1);

		FString Downloaded;
		REQUIRE(FFileHelper::LoadFileToString(Downloaded, *HeldFile));
		CHECK(Downloaded == TEXT("msgstr-from-smartling"));
	}

	SECTION("A dry run writes only its _dryrun file, and leaves the file held alone")
	{
		FVendorContext Context;
		Context.LocalizationBranchName = TEXT("Main");
		Context.bIsRunningDryRun = true;

		TUniquePtr<ILocalizationVendor> Vendor = FVendorRegistry::Create(TEXT("Smartling"), Context);
		REQUIRE(Vendor.IsValid());
		REQUIRE(Vendor->Initialize());

		const FVendorResult Result = Vendor->DownloadProject(Target, ImportInfo);
		CHECK(Result.bSucceeded);

		FString Held;
		REQUIRE(FFileHelper::LoadFileToString(Held, *HeldFile));
		CHECK(Held == TEXT("msgstr-held"));
		CHECK(IFileManager::Get().FileExists(*UE::Localization::FileUtil::GetDryRunPath(HeldFile)));
	}
}

}
