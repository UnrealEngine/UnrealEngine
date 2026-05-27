// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "AIAssistantConfig.h"
#include "Tests/AIAssistantTemporaryDirectory.h"
#include "Tests/AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

using namespace UE::AIAssistant;

BEGIN_DEFINE_SPEC(FAIAssistantConfigTest,
	"AIAssistant.Assistant.Config",
	AIAssistantTest::Flags)

	// Creates a temporary configuration file.
	class FTemporaryConfig
	{
	public:
		FTemporaryConfig(const FString& Contents) :
			Filename(
				FPaths::Combine(*TemporaryDirectory, FConfig::DefaultFilename))
		{
			verify(FFileHelper::SaveStringToFile(Contents, *Filename));
		}

		const FString& GetFilename() const { return Filename; }

	private:
		FTemporaryDirectory TemporaryDirectory;
		FString Filename;
	};
END_DEFINE_SPEC(FAIAssistantConfigTest)


void FAIAssistantConfigTest::Define()
{
	using namespace UE::AIAssistant;

	Describe(TEXT("GetDefaultSearchDirectories"), [this]() -> void
	{
		It(TEXT("Returns some search directories"), [this]() -> void
		{
			const auto DefaultSearchDirectories = FConfig::GetDefaultSearchDirectories();
			(void)TestNotEqual(
				TEXT("NumDefaultSearchDirectories"), DefaultSearchDirectories.Num(), 0);
		});
	});

	Describe(TEXT("FindConfigFile"), [this]() -> void
	{
		It(TEXT("Returns existing file"), [this]() -> void
		{
			const FTemporaryDirectory TemporaryDirectoryUnused;  // Should be ignored.
			const FTemporaryDirectory TemporaryDirectoryWithConfig;
			const FString ConfigFilename =
				FPaths::Combine(*TemporaryDirectoryWithConfig, FConfig::DefaultFilename);
			TestTrue(
				TEXT("WriteConfigFile"),
				FFileHelper::SaveStringToFile(TEXT(""), *ConfigFilename));
			(void)TestEqual(
				TEXT("FindConfigFileExists"),
				FConfig::FindConfigFile(
					{ *TemporaryDirectoryUnused, *TemporaryDirectoryWithConfig }),
				ConfigFilename);
		});

		It(TEXT("Returns nothing for missing file"), [this]() -> void
		{
			const FTemporaryDirectory TemporaryDirectory;
			(void)TestEqual(
				TEXT("FindConfigFileMissing"),
				FConfig::FindConfigFile({ *TemporaryDirectory }),
				TEXT(""));
		});
	});

	Describe(TEXT("Load"), [this]() -> void
	{
		It(TEXT("Returns default config with no input filename"), [this]() -> void
		{
			const FConfig Config = FConfig::Load("");
			(void)TestEqual(TEXT("main_url"), Config.MainUrl, FConfig::DefaultMainUrl);
			(void)TestEqual(
				TEXT("load_timeout_in_seconds"), Config.LoadTimeoutInSeconds,
				FConfig::DefaultLoadTimeoutInSeconds);
		});

		It(TEXT("Returns config with main URL set"), [this]() -> void
		{
			FTemporaryConfig TemporaryConfig(
				TEXT(R"json({"main_url": "https://localhost/assistant"})json"));
			const FConfig Config = FConfig::Load(TemporaryConfig.GetFilename());
			(void)TestEqual(TEXT("main_url"), Config.MainUrl, TEXT("https://localhost/assistant"));
		});

		It(TEXT("Returns config with load timeout set"), [this]() -> void
		{
			FTemporaryConfig TemporaryConfig(
				TEXT(R"json({"load_timeout_in_seconds": 42})json"));
			const FConfig Config = FConfig::Load(TemporaryConfig.GetFilename());
			(void)TestEqual(
				TEXT("load_timeout_in_seconds"), Config.LoadTimeoutInSeconds, 42.0f, 0.001f);
		});

		It(TEXT("Returns config with dev options set"), [this]() -> void
		{
			FTemporaryConfig TemporaryConfig(
				TEXT(R"json({"dev_options": {"foo":"bar"}})json"));
			const FConfig Config = FConfig::Load(TemporaryConfig.GetFilename());
			(void)TestEqual(
				TEXT("dev_options"), Config.DevOptionsRawJson, TEXT(R"json({"foo":"bar"})json"));
		});

		It(TEXT("Returns config ignoring additional fields"), [this]() -> void
		{
			FTemporaryConfig TemporaryConfig(
				TEXT(R"json({"ignore_me": "stuff to ignore"})json"));
			const FConfig Config = FConfig::Load(TemporaryConfig.GetFilename());
			(void)TestEqual(TEXT("main_url"), Config.MainUrl, FConfig::DefaultMainUrl);
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
