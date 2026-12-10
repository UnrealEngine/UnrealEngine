// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Cooker/CookDirector.h"
#include "Cooker/CookEnvironment.h"
#include "Cooker/DefaultCookHost.h"
#include "CookTestProject.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "TestHarness.h"
#include "TestPackageStore.h"
#include "UObject/ICookInfo.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

namespace UE::Cook::Tests
{

TEST_CASE("Cooker::Director::Initializes", "[Cooker]")
{
	FDefaultCookHost Host;
	FCookDirector Cooker(Host);
	Cooker.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None);
	CHECK(Cooker.IsCookByTheBookMode());
	CHECK(!Cooker.IsInSession());
}

TEST_CASE("Cooker::Director::CooksNothing", "[Cooker]")
{
	ITargetPlatform* Platform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
	REQUIRE(Platform);

	const FString OutputDir = FPaths::CreateTempFilename(*FPaths::EngineIntermediateDir(), TEXT("CookerTests"), TEXT(""));
	FDefaultCookHost Host;
	FTestPackageStore Store;
	FCookEnvironment Environment;
	Environment.CreatePackageWriter = [&Store](const ITargetPlatform*) { return Store.CreateWriter(); };
	FCookDirector Cooker(Host, MoveTemp(Environment));
	Cooker.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None, OutputDir);

	FCookDirector::FCookByTheBookStartupOptions Options;
	Options.TargetPlatforms.Add(Platform);
	Options.CookOptions = ECookByTheBookOptions::NoGameAlwaysCookPackages | ECookByTheBookOptions::NoAlwaysCookMaps
		| ECookByTheBookOptions::NoDefaultMaps | ECookByTheBookOptions::NoStartupPackages | ECookByTheBookOptions::NoInputPackages;
	InitializeCookGlobals();
	Cooker.StartCookByTheBook(Options);
	while (Cooker.IsCookByTheBookRunning())
	{
		Cooker.TickCookByTheBook(1.f);
	}
	CHECK(!Cooker.IsInSession());
	CHECK(Store.TakeCommitted().IsEmpty());
	IFileManager::Get().DeleteDirectory(*OutputDir, false, true);
}

static TArray<FName> Names(std::initializer_list<const TCHAR*> PackageNames)
{
	TArray<FName> Result;
	for (const TCHAR* Name : PackageNames)
	{
		Result.Emplace(Name);
	}
	return Result;
}

TEST_CASE("Cooker::Director::CooksIncrementally", "[Cooker]")
{
	FCookTestProject Project;
	Project.SaveAsset(TEXT("A"), 1, TEXT("B"));
	Project.SaveAsset(TEXT("B"), 1);
	Project.SaveAsset(TEXT("C"), 1);

	CHECK(Project.Cook({ TEXT("A"), TEXT("C") }) == Names({ TEXT("/CookerTests/A"), TEXT("/CookerTests/B"), TEXT("/CookerTests/C") }));
	CHECK(Project.Cook({ TEXT("A"), TEXT("C") }).IsEmpty());

	Project.SaveAsset(TEXT("C"), 2);
	CHECK(Project.Cook({ TEXT("A"), TEXT("C") }) == Names({ TEXT("/CookerTests/C") }));

	Project.SaveAsset(TEXT("B"), 2);
	CHECK(Project.Cook({ TEXT("A"), TEXT("C") }) == Names({ TEXT("/CookerTests/A"), TEXT("/CookerTests/B") }));
}

namespace
{

// Names game default and input packages, as the editor host does from GameMapsSettings and InputSettings.
class FGameDefaultsCookHost final : public FDefaultCookHost
{
public:
	void GetGameDefaultObjects(TConstArrayView<const ITargetPlatform*> TargetPlatforms, TMap<FName, TArray<FName>>& OutGameDefaultObjects) const override
	{
		OutGameDefaultObjects.FindOrAdd(TEXT("GameDefaultMap")).Add(TEXT("/CookerTests/Map"));
		OutGameDefaultObjects.FindOrAdd(TEXT("ServerDefaultMap")).Add(TEXT("/CookerTests/ServerMap"));
	}

	void GetInputPackages(TArray<FString>& OutPackages) const override
	{
		OutPackages.Add(TEXT("/CookerTests/Touch"));
	}
};

} // namespace

TEST_CASE("Cooker::Director::CooksTheGameDefaultsTheHostNames", "[Cooker]")
{
	FCookTestProject Project;
	for (const TCHAR* Name : { TEXT("A"), TEXT("Map"), TEXT("ServerMap"), TEXT("Touch") })
	{
		Project.SaveAsset(Name, 1);
	}
	Project.bAddGameDefaults = true;

	SECTION("The default host names none, whatever the engine config says")
	{
		CHECK(Project.Cook({ TEXT("A") }) == Names({ TEXT("/CookerTests/A") }));
	}

	SECTION("What the host names, without server maps unless IncludeServerMaps")
	{
		FGameDefaultsCookHost Host;
		Project.Host = &Host;
		CHECK(Project.Cook({ TEXT("A") }) == Names({ TEXT("/CookerTests/A"), TEXT("/CookerTests/Map"), TEXT("/CookerTests/Touch") }));
	}

	SECTION("None with NoDefaultMaps and NoInputPackages")
	{
		FGameDefaultsCookHost Host;
		Project.Host = &Host;
		Project.bAddGameDefaults = false;
		CHECK(Project.Cook({ TEXT("A") }) == Names({ TEXT("/CookerTests/A") }));
	}
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
