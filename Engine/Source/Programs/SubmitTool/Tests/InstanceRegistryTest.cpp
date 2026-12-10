// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Utils/SubmitToolInstanceRegistry.h"

namespace UE::SubmitTool::InstanceRegistryTest::Private
{
	const TCHAR* const Server = TEXT("perforce:1666");
	const TCHAR* const Client = TEXT("my_ws");

	FString MakeTempRegistryPath()
	{
		return FPaths::CreateTempFilename(*FPaths::ProjectIntermediateDir(), TEXT("SubmitToolInstances"), TEXT(".json"));
	}

	FSubmitToolInstanceRegistry MakeRegistry(const FString& InFilePath, const TSet<uint32>& InAlivePids)
	{
		return FSubmitToolInstanceRegistry(InFilePath, [&InAlivePids](const FSubmitToolInstanceEntry& InEntry) { return InAlivePids.Contains(InEntry.ProcessId); });
	}
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::MakeKey::Normalizes", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	const FString Key = FSubmitToolInstanceRegistry::MakeKey(TEXT("Perforce:1666 "), TEXT("My_WS"), TEXT("0123"));
	CHECK_MESSAGE(TEXT("Server and client are trimmed and lower-cased, the changelist is canonical"), Key.Equals(TEXT("perforce:1666|my_ws|123"), ESearchCase::CaseSensitive));
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::MakeKey::RejectsInvalid", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	CHECK(FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("default")).IsEmpty());
	CHECK(FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("")).IsEmpty());
	CHECK(FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("abc")).IsEmpty());
	CHECK(FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("0")).IsEmpty());
	CHECK(FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("-5")).IsEmpty());
	CHECK(FSubmitToolInstanceRegistry::MakeKey(TEXT(""), Client, TEXT("123")).IsEmpty());
	CHECK(FSubmitToolInstanceRegistry::MakeKey(Server, TEXT(""), TEXT("123")).IsEmpty());
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::FindOrClaim::MissingFileClaims", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	const TSet<uint32> AlivePids = { 200 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);
	const FString Key = FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123"));

	CHECK_FALSE(Registry.FindOrClaim(Key, 200).IsSet());

	const TArray<FSubmitToolInstanceEntry> Entries = Registry.LoadEntries();
	REQUIRE(Entries.Num() == 1);
	CHECK(Entries[0].Key == Key);
	CHECK(Entries[0].ProcessId == 200);
	CHECK(Entries[0].WindowHandle == 0);
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::FindOrClaim::FindsOtherLiveInstance", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	const TSet<uint32> AlivePids = { 100, 200 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);
	const FString Key = FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123"));

	Registry.Register({ Key, 100, 42 });
	const TOptional<FSubmitToolInstanceEntry> Found = Registry.FindOrClaim(Key, 200);
	REQUIRE(Found.IsSet());
	CHECK(Found->ProcessId == 100);
	CHECK(Found->WindowHandle == 42);
	CHECK(Registry.LoadEntries().Num() == 1);
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::FindOrClaim::IgnoresOtherKey", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	const TSet<uint32> AlivePids = { 100, 200 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);

	Registry.Register({ FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123")), 100, 42 });
	CHECK_FALSE(Registry.FindOrClaim(FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("456")), 200).IsSet());
	CHECK(Registry.LoadEntries().Num() == 2);
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::FindOrClaim::PrunesDeadEntry", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	TSet<uint32> AlivePids = { 100, 200 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);
	const FString Key = FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123"));

	Registry.Register({ Key, 100, 42 });
	AlivePids.Remove(100);

	CHECK_FALSE(Registry.FindOrClaim(Key, 200).IsSet());
	const TArray<FSubmitToolInstanceEntry> Entries = Registry.LoadEntries();
	REQUIRE(Entries.Num() == 1);
	CHECK(Entries[0].ProcessId == 200);
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::Find::PrefersEntryWithWindow", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	const TSet<uint32> AlivePids = { 100, 101, 200 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);
	const FString Key = FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123"));

	Registry.Register({ Key, 100, 0 });
	Registry.Register({ Key, 101, 42 });
	const TOptional<FSubmitToolInstanceEntry> Found = Registry.Find(Key, 200);
	REQUIRE(Found.IsSet());
	CHECK(Found->ProcessId == 101);
	CHECK(Found->WindowHandle == 42);
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::Find::IgnoresOwnProcess", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	const TSet<uint32> AlivePids = { 200 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);
	const FString Key = FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123"));

	Registry.Register({ Key, 200, 42 });
	CHECK_FALSE(Registry.Find(Key, 200).IsSet());
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::Register::ReplacesSameProcess", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	const TSet<uint32> AlivePids = { 100 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);
	const FString NewKey = FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("456"));

	Registry.Register({ FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123")), 100, 0 });
	Registry.Register({ NewKey, 100, 42 });

	const TArray<FSubmitToolInstanceEntry> Entries = Registry.LoadEntries();
	REQUIRE(Entries.Num() == 1);
	CHECK(Entries[0].Key == NewKey);
	CHECK(Entries[0].WindowHandle == 42);
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::Unregister::RemovesOnlyOwnEntry", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	const TSet<uint32> AlivePids = { 100, 200 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);
	const FString Key = FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123"));

	Registry.Register({ Key, 100, 42 });
	Registry.Register({ Key, 200, 43 });
	Registry.Unregister(200);

	const TArray<FSubmitToolInstanceEntry> Entries = Registry.LoadEntries();
	REQUIRE(Entries.Num() == 1);
	CHECK(Entries[0].ProcessId == 100);
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::LoadEntries::CorruptFileIsEmpty", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	REQUIRE(FFileHelper::SaveStringToFile(FString(TEXT("not json{")), *FilePath));
	const TSet<uint32> AlivePids = { 200 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);
	const FString Key = FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123"));

	CHECK(Registry.LoadEntries().IsEmpty());
	CHECK_FALSE(Registry.FindOrClaim(Key, 200).IsSet());

	const TArray<FSubmitToolInstanceEntry> Entries = Registry.LoadEntries();
	REQUIRE(Entries.Num() == 1);
	CHECK(Entries[0].ProcessId == 200);
}

GROUP_TEST_CASE("InstanceRegistryTest", "SubmitTool::FSubmitToolInstanceRegistry::LoadEntries::LargeWindowHandleRoundTrips", "[SubmitTool][FSubmitToolInstanceRegistry]")
{
	using namespace UE::SubmitTool::InstanceRegistryTest::Private;
	const FString FilePath = MakeTempRegistryPath();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*FilePath);
	};
	const TSet<uint32> AlivePids = { 100 };
	FSubmitToolInstanceRegistry Registry = MakeRegistry(FilePath, AlivePids);
	constexpr uint64 LargeWindowHandle = 0xFFFFFFFFFFFFFFF0ull;

	Registry.Register({ FSubmitToolInstanceRegistry::MakeKey(Server, Client, TEXT("123")), 100, LargeWindowHandle });

	const TArray<FSubmitToolInstanceEntry> Entries = Registry.LoadEntries();
	REQUIRE(Entries.Num() == 1);
	CHECK(Entries[0].WindowHandle == LargeWindowHandle);
}

#endif
