// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Cooker/CookDirector.h"
#include "Cooker/DefaultCookHost.h"
#include "CookTestProject.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "TestHarness.h"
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
	FCookDirector Cooker(Host);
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

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
