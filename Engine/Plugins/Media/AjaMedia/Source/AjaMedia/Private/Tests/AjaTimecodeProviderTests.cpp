// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AjaDeviceProvider.h"
#include "AjaTimecodeProvider.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Class.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::AjaMedia::Private::Tests
{
	FMediaIOVideoTimecodeConfiguration MakeTimecodeConfiguration(EMediaIOAutoDetectableTimecodeFormat InFormat, bool bWithDevice)
	{
		FMediaIOVideoTimecodeConfiguration Result;
		Result.TimecodeFormat = InFormat;
		if (bWithDevice)
		{
			Result.MediaConfiguration = FAjaDeviceProvider().GetDefaultConfiguration();
		}
		return Result;
	}

	void DestroyPackage(UPackage* Package)
	{
		ForEachObjectWithPackage(Package, [](UObject* Object)
			{
				Object->ClearFlags(RF_Public | RF_Standalone);
				Object->MarkAsGarbage();
				return true;
			});
		ResetLoaders(Package);
		Package->MarkAsGarbage();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAjaTimecodeProviderFormatReloadTest,
		"Plugins.Media.Aja.TimecodeProvider.FormatSurvivesReload",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAjaTimecodeProviderFormatReloadTest::RunTest(const FString& Parameters)
	{
		const EMediaIOAutoDetectableTimecodeFormat Formats[] =
		{
			EMediaIOAutoDetectableTimecodeFormat::Auto,
			EMediaIOAutoDetectableTimecodeFormat::None,
			EMediaIOAutoDetectableTimecodeFormat::LTC,
			EMediaIOAutoDetectableTimecodeFormat::VITC,
		};

		for (const EMediaIOAutoDetectableTimecodeFormat Format : Formats)
		{
			const FString FormatName = StaticEnum<EMediaIOAutoDetectableTimecodeFormat>()->GetNameStringByValue(static_cast<int64>(Format));
			const FString PackageName = FString::Printf(TEXT("/Temp/AjaTimecodeProviderTest_%s"), *FGuid::NewGuid().ToString());
			const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
			const FMediaIOVideoTimecodeConfiguration SavedConfiguration = MakeTimecodeConfiguration(Format, true);

			UPackage* Package = CreatePackage(*PackageName);
			UAjaTimecodeProvider* Provider = NewObject<UAjaTimecodeProvider>(Package, TEXT("Provider"), RF_Public | RF_Standalone);
			Provider->TimecodeConfiguration = SavedConfiguration;
			Provider->SetIsAutoDetected(false);

			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
			const bool bSaved = UPackage::SavePackage(Package, Provider, *Filename, SaveArgs);
			DestroyPackage(Package);
			if (!bSaved)
			{
				AddError(FString::Printf(TEXT("%s: could not save %s"), *FormatName, *Filename));
				continue;
			}

			// A package still in memory would be returned as is, and the test would read the saved values without loading them.
			if (FindPackage(nullptr, *PackageName) != nullptr)
			{
				AddError(FString::Printf(TEXT("%s: the saved package was not unloaded"), *FormatName));
				IFileManager::Get().Delete(*Filename);
				continue;
			}

			UPackage* LoadedPackage = LoadPackage(nullptr, *PackageName, LOAD_None);
			UAjaTimecodeProvider* LoadedProvider = LoadedPackage != nullptr ? FindObject<UAjaTimecodeProvider>(LoadedPackage, TEXT("Provider")) : nullptr;
			if (LoadedProvider == nullptr)
			{
				AddError(FString::Printf(TEXT("%s: could not load the provider from %s"), *FormatName, *Filename));
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s: the provider was loaded from the file"), *FormatName), LoadedProvider->HasAnyFlags(RF_WasLoaded));
				TestEqual(FString::Printf(TEXT("%s: timecode format"), *FormatName),
					static_cast<int32>(LoadedProvider->TimecodeConfiguration.TimecodeFormat), static_cast<int32>(Format));
				TestTrue(FString::Printf(TEXT("%s: device configuration"), *FormatName),
					LoadedProvider->TimecodeConfiguration.MediaConfiguration == SavedConfiguration.MediaConfiguration);
				TestFalse(FString::Printf(TEXT("%s: auto-detect"), *FormatName), LoadedProvider->IsAutoDetected());
			}

			if (LoadedPackage != nullptr)
			{
				DestroyPackage(LoadedPackage);
			}
			IFileManager::Get().Delete(*Filename);
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAjaTimecodeProviderMigrationTest,
		"Plugins.Media.Aja.TimecodeProvider.DeprecatedConfigurationMigration",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FAjaTimecodeProviderMigrationTest::RunTest(const FString& Parameters)
	{
		const FMediaIOConfiguration Device = FAjaDeviceProvider().GetDefaultConfiguration();

		// Runs PostLoad the way a load does, with the deprecated configuration as read from the package.
		auto PostLoadProvider = [](const FAjaMediaTimecodeConfiguration& InDeprecatedConfiguration, const FMediaIOVideoTimecodeConfiguration& InConfiguration)
			{
				UAjaTimecodeProvider* Provider = NewObject<UAjaTimecodeProvider>(GetTransientPackage());
				PRAGMA_DISABLE_DEPRECATION_WARNINGS
				Provider->VideoConfiguration_DEPRECATED = InDeprecatedConfiguration;
				PRAGMA_ENABLE_DEPRECATION_WARNINGS
				Provider->TimecodeConfiguration = InConfiguration;
				Provider->SetFlags(RF_NeedPostLoad);
				Provider->ConditionalPostLoad();
				return Provider;
			};

		auto MakeDeprecatedConfiguration = [&Device](EMediaIOTimecodeFormat InFormat, bool bWithDevice)
			{
				FAjaMediaTimecodeConfiguration Result;
				Result.TimecodeFormat = InFormat;
				if (bWithDevice)
				{
					Result.MediaConfiguration = Device;
				}
				return Result;
			};

		struct FMigrationCase
		{
			const TCHAR* Name;
			FAjaMediaTimecodeConfiguration DeprecatedConfiguration;
			FMediaIOVideoTimecodeConfiguration Configuration;
			FMediaIOVideoTimecodeConfiguration ExpectedConfiguration;
		};

		const FMediaIOVideoTimecodeConfiguration NewDefault;
		const FMigrationCase Cases[] =
		{
			// Assets saved before 5.1 hold the old configuration and the new default.
			{ TEXT("Before 5.1, VITC with a device"), MakeDeprecatedConfiguration(EMediaIOTimecodeFormat::VITC, true), NewDefault, MakeTimecodeConfiguration(EMediaIOAutoDetectableTimecodeFormat::VITC, true) },
			{ TEXT("Before 5.1, LTC with a device"), MakeDeprecatedConfiguration(EMediaIOTimecodeFormat::LTC, true), NewDefault, MakeTimecodeConfiguration(EMediaIOAutoDetectableTimecodeFormat::LTC, true) },
			{ TEXT("Before 5.1, None with a device"), MakeDeprecatedConfiguration(EMediaIOTimecodeFormat::None, true), NewDefault, MakeTimecodeConfiguration(EMediaIOAutoDetectableTimecodeFormat::None, true) },
			{ TEXT("Before 5.1, VITC without a device"), MakeDeprecatedConfiguration(EMediaIOTimecodeFormat::VITC, false), NewDefault, MakeTimecodeConfiguration(EMediaIOAutoDetectableTimecodeFormat::VITC, false) },
			// Assets saved since then never hold the old configuration, so it keeps its default.
			{ TEXT("Since 5.1, VITC"), FAjaMediaTimecodeConfiguration(), MakeTimecodeConfiguration(EMediaIOAutoDetectableTimecodeFormat::VITC, true), MakeTimecodeConfiguration(EMediaIOAutoDetectableTimecodeFormat::VITC, true) },
			{ TEXT("Since 5.1, Auto"), FAjaMediaTimecodeConfiguration(), MakeTimecodeConfiguration(EMediaIOAutoDetectableTimecodeFormat::Auto, true), MakeTimecodeConfiguration(EMediaIOAutoDetectableTimecodeFormat::Auto, true) },
		};

		for (const FMigrationCase& Case : Cases)
		{
			const UAjaTimecodeProvider* Provider = PostLoadProvider(Case.DeprecatedConfiguration, Case.Configuration);
			TestEqual(FString::Printf(TEXT("%s: timecode format"), Case.Name),
				static_cast<int32>(Provider->TimecodeConfiguration.TimecodeFormat), static_cast<int32>(Case.ExpectedConfiguration.TimecodeFormat));
			TestTrue(FString::Printf(TEXT("%s: device configuration"), Case.Name),
				Provider->TimecodeConfiguration.MediaConfiguration == Case.ExpectedConfiguration.MediaConfiguration);
			PRAGMA_DISABLE_DEPRECATION_WARNINGS
			TestTrue(FString::Printf(TEXT("%s: deprecated configuration reset"), Case.Name),
				Provider->VideoConfiguration_DEPRECATED == FAjaMediaTimecodeConfiguration());
			PRAGMA_ENABLE_DEPRECATION_WARNINGS
		}

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
