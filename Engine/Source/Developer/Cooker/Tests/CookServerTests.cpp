// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Cooker/DefaultCookHost.h"
#include "CookOnTheSide/CookOnTheFlyServer.h"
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

TEST_CASE("Cooker::Server::Initializes", "[Cooker]")
{
	FDefaultCookHost Host;
	UCookOnTheFlyServer Server(Host);
	Server.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None);
	CHECK(Server.IsCookByTheBookMode());
	CHECK(!Server.IsInSession());
}

TEST_CASE("Cooker::Server::CooksNothing", "[Cooker]")
{
	ITargetPlatform* Platform = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("Windows"));
	REQUIRE(Platform);

	const FString OutputDir = FPaths::CreateTempFilename(*FPaths::EngineIntermediateDir(), TEXT("CookerTests"), TEXT(""));
	FDefaultCookHost Host;
	UCookOnTheFlyServer Server(Host);
	Server.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None, OutputDir);

	UCookOnTheFlyServer::FCookByTheBookStartupOptions Options;
	Options.TargetPlatforms.Add(Platform);
	Options.CookOptions = ECookByTheBookOptions::NoGameAlwaysCookPackages | ECookByTheBookOptions::NoAlwaysCookMaps
		| ECookByTheBookOptions::NoDefaultMaps | ECookByTheBookOptions::NoStartupPackages | ECookByTheBookOptions::NoInputPackages;
	UE::Cook::InitializeCookGlobals();
	Server.StartCookByTheBook(Options);
	while (Server.IsCookByTheBookRunning())
	{
		Server.TickCookByTheBook(1.f);
	}
	CHECK(!Server.IsInSession());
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

TEST_CASE("Cooker::Server::CooksIncrementally", "[Cooker]")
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
