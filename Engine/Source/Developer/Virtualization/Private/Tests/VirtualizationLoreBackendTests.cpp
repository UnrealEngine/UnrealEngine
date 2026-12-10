// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/Async.h"
#include "Compression/CompressedBuffer.h"
#include "Features/IModularFeatures.h"
#include "Misc/ConfigCacheIni.h"
#include "IO/IoHash.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Virtualization/VirtualizationSystem.h"
#include "VirtualizationLoreBackend.h"
#include "VirtualizationLoreTestFakes.h"
#include "VirtualizationManager.h"

namespace UE::Virtualization
{

namespace
{

const TCHAR* ValidEntry = TEXT("(RemoteUrl=\"lores://host\", RepositoryName=\"a/b\")");
// A job that stays queued makes the entry wait out the budget in real time, so keep it short.
const TCHAR* ShortWaitEntry = TEXT("(RemoteUrl=\"lores://host\", RepositoryName=\"a/b\", ConnectWaitSeconds=0.1)");

// The overrides are private in the backend, as in the other backends.
IVirtualizationBackend& AsBase(FLoreBackend& Backend)
{
	return Backend;
}

struct FPayloadFixture
{
	FCompressedBuffer Payload;
	FIoHash Id;
};

FPayloadFixture MakePayload(uint32 Seed)
{
	TArray<uint8> Bytes;
	Bytes.SetNum(64);
	for (int32 Index = 0; Index < Bytes.Num(); ++Index)
	{
		Bytes[Index] = static_cast<uint8>(Seed * 31 + Index);
	}
	// The byte pattern repeats every 256 seeds; the full seed keeps large batches free of duplicate ids.
	FMemory::Memcpy(Bytes.GetData(), &Seed, sizeof(Seed));
	FPayloadFixture Out;
	Out.Payload = FCompressedBuffer::Compress(FSharedBuffer::Clone(Bytes.GetData(), Bytes.Num()));
	Out.Id = Out.Payload.GetRawHash();
	return Out;
}

FPayloadFixture MakeMissingId(uint32 Seed)
{
	FPayloadFixture Out = MakePayload(Seed);
	Out.Payload.Reset();
	return Out;
}

struct FConnectedBackend
{
	FLoreConnectionTestEnv Env;
	FLoreBackend Backend{ TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache") };
	bool bConnected = false;

	explicit FConnectedBackend(const TCHAR* Entry = ValidEntry)
	{
		Backend.SetEnvironmentForTesting(Env.Make());
		AsBase(Backend).Initialize(Entry);
		bConnected = AsBase(Backend).TryConnect(true) == IVirtualizationBackend::EConnectionStatus::Connected;
	}

	bool Pull(TArray<FPullRequest>& Requests)
	{
		FText Errors;
		return AsBase(Backend).PullData(Requests, IVirtualizationBackend::EPullFlags::None, Errors);
	}
};

} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreSettingsTest, "System.Virtualization.Lore.Settings.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreSettingsTest::RunTest(const FString& Parameters)
{
	{
		FLoreConnectionSettings Settings;
		FString Error;
		TestTrue(TEXT("Minimal entry parses"), ParseLoreBackendEntry(TEXT("(RemoteUrl=\"lores://host\", RepositoryName=\"a/b\")"), Settings, Error));
		TestEqual(TEXT("RemoteUrl"), Settings.RemoteUrl, FString(TEXT("lores://host")));
		TestEqual(TEXT("RepositoryName"), Settings.RepositoryName, FString(TEXT("a/b")));
		TestFalse(TEXT("Required defaults to false"), Settings.bRequired);
		TestEqual(TEXT("ConnectWaitSeconds defaults to 0.8"), Settings.ConnectWaitSeconds, 0.8);
	}
	{
		FLoreConnectionSettings Settings;
		FString Error;
		TestTrue(TEXT("Full entry parses"),
			ParseLoreBackendEntry(TEXT("(RemoteUrl=\"lores://h\", RepositoryName=\"x/y\", ConnectWaitSeconds=60, Required=true)"), Settings, Error));
		TestTrue(TEXT("Required"), Settings.bRequired);
		TestEqual(TEXT("ConnectWaitSeconds"), Settings.ConnectWaitSeconds, 60.0);
	}
	{
		FLoreConnectionSettings Settings;
		FString Error;
		TestFalse(TEXT("Missing RemoteUrl fails"), ParseLoreBackendEntry(TEXT("(RepositoryName=\"a/b\")"), Settings, Error));
		TestTrue(TEXT("Message names RemoteUrl"), Error.Contains(TEXT("RemoteUrl")));
	}
	{
		FLoreConnectionSettings Settings;
		FString Error;
		TestFalse(TEXT("Missing RepositoryName fails"), ParseLoreBackendEntry(TEXT("(RemoteUrl=\"lores://h\")"), Settings, Error));
		TestTrue(TEXT("Message names RepositoryName"), Error.Contains(TEXT("RepositoryName")));
	}
	for (const TCHAR* Wait : { TEXT("-1"), TEXT("301"), TEXT("1e30"), TEXT("nan"), TEXT("abc"), TEXT("5s"), TEXT("\"\""), TEXT("."), TEXT("+") })
	{
		FLoreConnectionSettings Settings;
		FString Error;
		const FString Entry = FString::Printf(TEXT("(RemoteUrl=\"lores://h\", RepositoryName=\"x/y\", ConnectWaitSeconds=%s)"), Wait);
		TestFalse(*FString::Printf(TEXT("ConnectWaitSeconds=%s fails"), Wait), ParseLoreBackendEntry(Entry, Settings, Error));
		TestTrue(TEXT("Message names ConnectWaitSeconds"), Error.Contains(TEXT("ConnectWaitSeconds")));
	}
	{
		FLoreConnectionSettings Settings;
		FString Error;
		TestTrue(TEXT("The limits themselves parse"),
			ParseLoreBackendEntry(TEXT("(RemoteUrl=\"lores://h\", RepositoryName=\"x/y\", ConnectWaitSeconds=0)"), Settings, Error)
			&& ParseLoreBackendEntry(TEXT("(RemoteUrl=\"lores://h\", RepositoryName=\"x/y\", ConnectWaitSeconds=300)"), Settings, Error));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendFactoryRegisteredTest, "System.Virtualization.Lore.Backend.FactoryRegistered",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendFactoryRegisteredTest::RunTest(const FString& Parameters)
{
	IVirtualizationBackendFactory* Found = nullptr;
	const TArray<IVirtualizationBackendFactory*> Factories =
		IModularFeatures::Get().GetModularFeatureImplementations<IVirtualizationBackendFactory>(FName("VirtualizationBackendFactory"));
	for (IVirtualizationBackendFactory* Factory : Factories)
	{
		if (Factory->GetName() == FName("Lore"))
		{
			Found = Factory;
		}
	}
	if (!TestNotNull(TEXT("Factory 'Lore' is registered"), Found))
	{
		return false;
	}

	TUniquePtr<IVirtualizationBackend> Backend = Found->CreateInstance(TEXT("Project"), TEXT("LoreCache"));
	if (!TestNotNull(TEXT("Instance"), Backend.Get()))
	{
		return false;
	}
	TestTrue(TEXT("Pull supported"), Backend->IsOperationSupported(IVirtualizationBackend::EOperations::Pull));
	TestFalse(TEXT("Push not supported"), Backend->IsOperationSupported(IVirtualizationBackend::EOperations::Push));
	TestEqual(TEXT("Config name"), Backend->GetConfigName(), FString(TEXT("LoreCache")));
	TestTrue(TEXT("Debug name"), Backend->GetDebugName().Contains(TEXT("Lore")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendInitializeTest, "System.Virtualization.Lore.Backend.InitializeNeverFailsOnRuntimeState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendInitializeTest::RunTest(const FString& Parameters)
{
	FLoreConnectionTestEnv Env;
	Env.Service.UnavailableReason = TEXT("module not loaded");
	Env.Service.LoginState = ELoreLoginState::NotLoggedIn;
	Env.bManualRunner = true;

	FLoreBackend Backend(TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache"));
	Backend.SetEnvironmentForTesting(Env.Make());
	TestTrue(TEXT("Valid entry without Lore initializes"), AsBase(Backend).Initialize(ValidEntry));
	TestEqual(TEXT("Unattended Initialize starts no job"), Env.JobsStarted, 0);

	AddExpectedError(TEXT("has no 'RemoteUrl'"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("has no 'RepositoryName'"), EAutomationExpectedErrorFlags::Contains, 1);
	FLoreBackend Malformed(TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache"));
	Malformed.SetEnvironmentForTesting(Env.Make());
	TestFalse(TEXT("Missing RemoteUrl fails"), AsBase(Malformed).Initialize(TEXT("(RepositoryName=\"a/b\")")));
	TestFalse(TEXT("Missing RepositoryName fails"), AsBase(Malformed).Initialize(TEXT("(RemoteUrl=\"lores://host\")")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPushRefusedTest, "System.Virtualization.Lore.Backend.PushRefused",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPushRefusedTest::RunTest(const FString& Parameters)
{
	FLoreConnectionTestEnv Env;
	FLoreBackend Backend(TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache"));
	Backend.SetEnvironmentForTesting(Env.Make());
	TestTrue(TEXT("Initialize"), AsBase(Backend).Initialize(ValidEntry));
	TestEqual(TEXT("Connected"), AsBase(Backend).TryConnect(false), IVirtualizationBackend::EConnectionStatus::Connected);
	const int32 FindCalls = Env.Service.Remote->NumExistsCalls();

	const uint8 Bytes[] = { 1, 2, 3, 4 };
	const FCompressedBuffer Payload = FCompressedBuffer::Compress(FSharedBuffer::Clone(Bytes, sizeof(Bytes)));
	TArray<FPushRequest> Requests;
	Requests.Emplace(Payload.GetRawHash(), Payload, FString(TEXT("Test")));
	TestFalse(TEXT("PushData is refused"), AsBase(Backend).PushData(Requests, IVirtualizationBackend::EPushFlags::None));
	TestEqual(TEXT("No session call"), Env.Service.Remote->NumExistsCalls(), FindCalls);
	TestEqual(TEXT("No read"), Env.Service.Remote->NumPullCalls(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendConnectTest, "System.Virtualization.Lore.Backend.ConnectFollowsConnection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendConnectTest::RunTest(const FString& Parameters)
{
	{
		FLoreConnectionTestEnv Env;
		FLoreBackend Backend(TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache"));
		Backend.SetEnvironmentForTesting(Env.Make());
		AsBase(Backend).Initialize(ValidEntry);
		TestEqual(TEXT("Working service connects"), AsBase(Backend).TryConnect(false), IVirtualizationBackend::EConnectionStatus::Connected);
	}
	{
		FLoreConnectionTestEnv Env;
		Env.Service.UnavailableReason = TEXT("module not loaded");
		FLoreBackend Backend(TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache"));
		Backend.SetEnvironmentForTesting(Env.Make());
		AsBase(Backend).Initialize(ValidEntry);
		TestEqual(TEXT("Unavailable Lore is a connect error"), AsBase(Backend).TryConnect(false), IVirtualizationBackend::EConnectionStatus::Error);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendLibraryUnavailableTest, "System.Virtualization.Lore.Backend.LibraryUnavailable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendLibraryUnavailableTest::RunTest(const FString& Parameters)
{
	FLoreConnectionTestEnv Env;
	Env.Service.UnavailableReason = TEXT("Lore is not available on this platform");
	FLoreBackend Backend(TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache"));
	Backend.SetEnvironmentForTesting(Env.Make());
	TestTrue(TEXT("Initialize succeeds without Lore"), AsBase(Backend).Initialize(ValidEntry));
	TestEqual(TEXT("Unavailable Lore is a connect error"), AsBase(Backend).TryConnect(false), IVirtualizationBackend::EConnectionStatus::Error);

	const FPayloadFixture Item = MakePayload(1);
	TArray<FPullRequest> Requests;
	Requests.Emplace(Item.Id);
	FText Errors;
	TestFalse(TEXT("PullData fails without Lore"), AsBase(Backend).PullData(Requests, IVirtualizationBackend::EPullFlags::None, Errors));
	TestFalse(TEXT("The request did not succeed"), Requests[0].IsSuccess());

	TestEqual(TEXT("No login check"), Env.Service.LoginStateCalls.load(), 0);
	TestEqual(TEXT("No session opened"), Env.Service.OpenCalls.load(), 0);
	TestEqual(TEXT("No read"), Env.Service.Remote->NumPullCalls(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendInteractiveInitTest, "System.Virtualization.Lore.Backend.InteractiveInitializeStartsConnect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendInteractiveInitTest::RunTest(const FString& Parameters)
{
	FLoreConnectionTestEnv Env;
	Env.bInteractive = true;
	Env.bManualRunner = true;
	FLoreBackend Backend(TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache"));
	Backend.SetEnvironmentForTesting(Env.Make());
	TestTrue(TEXT("Initialize"), AsBase(Backend).Initialize(ValidEntry));
	TestEqual(TEXT("Interactive Initialize queues the connect job"), Env.JobsStarted, 1);
	TestEqual(TEXT("Initialize does not wait for it"), Env.Service.OpenCalls.load(), 0);
	Env.RunPending();
	TestEqual(TEXT("The job opens the session"), Env.Service.OpenCalls.load(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPullFoundTest, "System.Virtualization.Lore.Backend.PullFound",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPullFoundTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	const FPayloadFixture Item = MakePayload(1);
	Fixture.Env.Service.Remote->AddPayload(Item.Id, Item.Payload.GetCompressed().ToShared());

	TArray<FPullRequest> Requests;
	Requests.Emplace(Item.Id);
	TestTrue(TEXT("PullData succeeds"), Fixture.Pull(Requests));
	TestTrue(TEXT("Request succeeded"), Requests[0].IsSuccess());
	TestEqual(TEXT("Raw hash equals the id"), Requests[0].GetPayload().GetRawHash(), Item.Id);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPullBatchMixedTest, "System.Virtualization.Lore.Backend.PullBatchMixed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPullBatchMixedTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	TArray<FPayloadFixture> Items;
	TArray<FPullRequest> Requests;
	for (uint32 Index = 0; Index < 64; ++Index)
	{
		const bool bFound = (Index % 2) == 0;
		Items.Add(bFound ? MakePayload(100 + Index) : MakeMissingId(100 + Index));
		if (bFound)
		{
			Fixture.Env.Service.Remote->AddPayload(Items.Last().Id, Items.Last().Payload.GetCompressed().ToShared());
		}
		Requests.Emplace(Items.Last().Id);
	}

	TestTrue(TEXT("PullData succeeds"), Fixture.Pull(Requests));
	TestEqual(TEXT("One read"), Fixture.Env.Service.Remote->NumPullCalls(), 1);
	for (int32 Index = 0; Index < Requests.Num(); ++Index)
	{
		const bool bFound = (Index % 2) == 0;
		TestEqual(*FString::Printf(TEXT("Request %d success"), Index), Requests[Index].IsSuccess(), bFound);
		if (!bFound)
		{
			TestTrue(*FString::Printf(TEXT("Request %d untouched"), Index), Requests[Index].GetPayload().IsNull());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPullMissIsNotCachedTest, "System.Virtualization.Lore.Backend.PullMissIsNotCached",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPullMissIsNotCachedTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	const FPayloadFixture Item = MakePayload(7);

	for (int32 Round = 0; Round < 2; ++Round)
	{
		TArray<FPullRequest> Requests;
		Requests.Emplace(Item.Id);
		TestTrue(TEXT("PullData succeeds on a miss"), Fixture.Pull(Requests));
		TestFalse(TEXT("A miss delivers nothing"), Requests[0].IsSuccess());
	}
	TestEqual(TEXT("Each pull reaches the session"), Fixture.Env.Service.Remote->NumPullCalls(), 2);

	Fixture.Env.Service.Remote->AddPayload(Item.Id, Item.Payload.GetCompressed().ToShared());
	TArray<FPullRequest> Requests;
	Requests.Emplace(Item.Id);
	TestTrue(TEXT("PullData succeeds after the key appears"), Fixture.Pull(Requests));
	TestTrue(TEXT("The payload is delivered"), Requests[0].IsSuccess());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPullKeyWithoutContentTest, "System.Virtualization.Lore.Backend.PullKeyWithoutContent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPullKeyWithoutContentTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	const FPayloadFixture Item = MakePayload(9);
	Fixture.Env.Service.Remote->AddIdWithoutContent(Item.Id);

	TArray<bool> Exists;
	TestTrue(TEXT("The key exists"), AsBase(Fixture.Backend).DoPayloadsExist(MakeArrayView(&Item.Id, 1), Exists) && Exists.Num() == 1 && Exists[0]);

	TArray<FPullRequest> Requests;
	Requests.Emplace(Item.Id);
	TestTrue(TEXT("PullData succeeds"), Fixture.Pull(Requests));
	TestEqual(TEXT("The pull reaches the session"), Fixture.Env.Service.Remote->NumPullCalls(), 1);
	TestFalse(TEXT("Request left untouched"), Requests[0].IsSuccess());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPullItemErrorTest, "System.Virtualization.Lore.Backend.PullItemError",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPullItemErrorTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	const FPayloadFixture Good1 = MakePayload(21);
	const FPayloadFixture Bad = MakePayload(22);
	const FPayloadFixture Good2 = MakePayload(23);
	Fixture.Env.Service.Remote->AddPayload(Good1.Id, Good1.Payload.GetCompressed().ToShared());
	Fixture.Env.Service.Remote->AddIdError(Bad.Id);
	Fixture.Env.Service.Remote->AddPayload(Good2.Id, Good2.Payload.GetCompressed().ToShared());

	TArray<FPullRequest> Requests;
	Requests.Emplace(Good1.Id);
	Requests.Emplace(Bad.Id);
	Requests.Emplace(Good2.Id);
	TestTrue(TEXT("PullData succeeds"), Fixture.Pull(Requests));
	TestTrue(TEXT("First delivered"), Requests[0].IsSuccess());
	TestFalse(TEXT("Failing item not delivered"), Requests[1].IsSuccess());
	TestTrue(TEXT("Last delivered"), Requests[2].IsSuccess());
	TestEqual(TEXT("Still connected"), AsBase(Fixture.Backend).GetConnectionStatus(), IVirtualizationBackend::EConnectionStatus::Connected);

	// A call whose only item fails is not a lost connection either: the session stays and the next call uses it.
	TArray<FPullRequest> BadAlone;
	BadAlone.Emplace(Bad.Id);
	TestTrue(TEXT("PullData of the failing item alone succeeds"), Fixture.Pull(BadAlone));
	TestTrue(TEXT("The failing item is not delivered"), !BadAlone[0].IsSuccess() && BadAlone[0].GetPayload().IsNull());
	TestEqual(TEXT("No session was closed"), Fixture.Env.Service.Remote->NumCloseCalls(), 0);
	TArray<FPullRequest> GoodAgain;
	GoodAgain.Emplace(Good1.Id);
	TestTrue(TEXT("The session still delivers"), Fixture.Pull(GoodAgain) && GoodAgain[0].IsSuccess());
	TestEqual(TEXT("No reconnect"), Fixture.Env.Service.OpenCalls.load(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPullCorruptRejectedTest, "System.Virtualization.Lore.Backend.PullCorruptRejected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPullCorruptRejectedTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	const FPayloadFixture Item = MakeMissingId(31);
	const uint8 Garbage[] = { 0xde, 0xad, 0xbe, 0xef, 1, 2, 3, 4, 5, 6, 7, 8 };
	Fixture.Env.Service.Remote->AddPayload(Item.Id, FSharedBuffer::Clone(Garbage, sizeof(Garbage)));
	AddExpectedMessage(TEXT("\\[Lore - LoreCache\\]"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, true);

	TArray<FPullRequest> Requests;
	Requests.Emplace(Item.Id);
	TestTrue(TEXT("PullData succeeds"), Fixture.Pull(Requests));
	TestFalse(TEXT("No success"), Requests[0].IsSuccess());
	TestTrue(TEXT("No payload"), Requests[0].GetPayload().IsNull());
	TestEqual(TEXT("Still connected"), AsBase(Fixture.Backend).GetConnectionStatus(), IVirtualizationBackend::EConnectionStatus::Connected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPullWrongHashRejectedTest, "System.Virtualization.Lore.Backend.PullWrongHashRejected",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPullWrongHashRejectedTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	const FPayloadFixture Other = MakePayload(41);
	const FPayloadFixture Item = MakeMissingId(42);
	// A valid buffer stored under another payload's key.
	Fixture.Env.Service.Remote->AddPayload(Item.Id, Other.Payload.GetCompressed().ToShared());
	AddExpectedMessage(TEXT("\\[Lore - LoreCache\\]"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, true);

	TArray<FPullRequest> Requests;
	Requests.Emplace(Item.Id);
	TestTrue(TEXT("PullData succeeds"), Fixture.Pull(Requests));
	TestFalse(TEXT("No success"), Requests[0].IsSuccess());
	TestTrue(TEXT("No payload"), Requests[0].GetPayload().IsNull());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendExistsItemErrorFailsBatchTest, "System.Virtualization.Lore.Backend.ExistsItemErrorFailsBatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendExistsItemErrorFailsBatchTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	const FPayloadFixture Answered = MakePayload(7000);
	const FPayloadFixture Erroring = MakePayload(7001);
	Fixture.Env.Service.Remote->AddPayload(Answered.Id, Answered.Payload.GetCompressed().ToShared());
	Fixture.Env.Service.Remote->AddIdError(Erroring.Id);

	const TArray<FIoHash> Ids = { Answered.Id, Erroring.Id };
	TArray<bool> Results;
	TestFalse(TEXT("A batch with an errored item fails"), AsBase(Fixture.Backend).DoPayloadsExist(Ids, Results));
	TestFalse(TEXT("A single errored id does not exist"), AsBase(Fixture.Backend).DoesPayloadExist(Erroring.Id));
	// The error of an item is not a lost connection: the session stays and the next call uses it.
	TestEqual(TEXT("No session was closed"), Fixture.Env.Service.Remote->NumCloseCalls(), 0);
	TestTrue(TEXT("The answered id still exists"), AsBase(Fixture.Backend).DoesPayloadExist(Answered.Id));
	TestEqual(TEXT("No reconnect"), Fixture.Env.Service.OpenCalls.load(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendExistsBatchTest, "System.Virtualization.Lore.Backend.ExistsBatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendExistsBatchTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	TArray<FIoHash> Ids;
	TArray<bool> Expected;
	for (uint32 Index = 0; Index < 1000; ++Index)
	{
		const int32 Kind = Index % 3; // 0 content, 1 missing, 2 key without content
		const FPayloadFixture Item = Kind == 1 ? MakeMissingId(1000 + Index) : MakePayload(1000 + Index);
		if (Kind == 0)
		{
			Fixture.Env.Service.Remote->AddPayload(Item.Id, Item.Payload.GetCompressed().ToShared());
		}
		else if (Kind == 2)
		{
			Fixture.Env.Service.Remote->AddIdWithoutContent(Item.Id);
		}
		Ids.Add(Item.Id);
		Expected.Add(Kind != 1);
	}

	const int32 FindCalls = Fixture.Env.Service.Remote->NumExistsCalls();
	TArray<bool> Results;
	TestTrue(TEXT("DoPayloadsExist succeeds"), AsBase(Fixture.Backend).DoPayloadsExist(Ids, Results));
	TestEqual(TEXT("One lookup"), Fixture.Env.Service.Remote->NumExistsCalls() - FindCalls, 1);
	TestEqual(TEXT("One result per id"), Results.Num(), Ids.Num());
	TestTrue(TEXT("Results in request order"), Results == Expected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendExistsSingleTest, "System.Virtualization.Lore.Backend.ExistsSingle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendExistsSingleTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture;
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	const FPayloadFixture Present = MakePayload(51);
	const FPayloadFixture Missing = MakeMissingId(52);
	Fixture.Env.Service.Remote->AddPayload(Present.Id, Present.Payload.GetCompressed().ToShared());

	const int32 FindCalls = Fixture.Env.Service.Remote->NumExistsCalls();
	TestTrue(TEXT("Present id exists"), AsBase(Fixture.Backend).DoesPayloadExist(Present.Id));
	TestFalse(TEXT("Missing id does not exist"), AsBase(Fixture.Backend).DoesPayloadExist(Missing.Id));
	TestEqual(TEXT("One lookup per query"), Fixture.Env.Service.Remote->NumExistsCalls() - FindCalls, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPullTransportFailureMidSessionTest, "System.Virtualization.Lore.Backend.PullTransportFailureMidSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPullTransportFailureMidSessionTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture(ShortWaitEntry);
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	Fixture.Env.bManualRunner = true;
	Fixture.Env.Clock = 100.0;
	const FPayloadFixture Item = MakePayload(61);
	Fixture.Env.Service.Remote->AddPayload(Item.Id, Item.Payload.GetCompressed().ToShared());
	Fixture.Env.Service.Remote->SetTransportFailure(true);
	AddExpectedMessagePlain(TEXT("Lore connection lost: fake transport failure"), ELogVerbosity::Display,
		EAutomationExpectedMessageFlags::Contains, 1);

	TArray<FPullRequest> Requests;
	Requests.Emplace(Item.Id);
	Requests.Emplace(MakeMissingId(62).Id);
	TestFalse(TEXT("PullData fails"), Fixture.Pull(Requests));
	for (const FPullRequest& Request : Requests)
	{
		TestFalse(TEXT("Request is not delivered"), Request.IsSuccess());
	}

	// The manager never reconnects a backend that reported Connected, so the pull path has to.
	Fixture.Env.Service.Remote->SetTransportFailure(false);
	Fixture.Env.Clock += LoreReconnectIntervalSeconds + 1.0;
	TArray<FPullRequest> Later;
	Later.Emplace(Item.Id);
	Fixture.Pull(Later);
	TestEqual(TEXT("A pull after the interval starts the reconnect job"), Fixture.Env.JobsStarted, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendFastFailureWhileDownTest, "System.Virtualization.Lore.Backend.FastFailureWhileDown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendFastFailureWhileDownTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture(ShortWaitEntry);
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	Fixture.Env.bManualRunner = true;
	Fixture.Env.Clock = 100.0;
	const FPayloadFixture Item = MakePayload(71);
	Fixture.Env.Service.Remote->AddPayload(Item.Id, Item.Payload.GetCompressed().ToShared());
	Fixture.Env.Service.Remote->SetTransportFailure(true);

	TArray<FPullRequest> First;
	First.Emplace(Item.Id);
	TestFalse(TEXT("The failing pull fails"), Fixture.Pull(First));

	const int32 FindCalls = Fixture.Env.Service.Remote->NumExistsCalls();
	const int32 ReadCalls = Fixture.Env.Service.Remote->NumPullCalls();
	const double Clock = Fixture.Env.Clock;
	for (int32 Round = 0; Round < 10; ++Round)
	{
		TArray<FPullRequest> Requests;
		Requests.Emplace(Item.Id);
		TestFalse(TEXT("Pull while down fails"), Fixture.Pull(Requests));
		TestFalse(TEXT("Request untouched"), Requests[0].IsSuccess());
		TArray<bool> Results;
		TestFalse(TEXT("Exists while down fails"), AsBase(Fixture.Backend).DoPayloadsExist(MakeArrayView(&Item.Id, 1), Results));
	}
	TestEqual(TEXT("No read while down"), Fixture.Env.Service.Remote->NumPullCalls(), ReadCalls);
	TestEqual(TEXT("No lookup while down"), Fixture.Env.Service.Remote->NumExistsCalls(), FindCalls);
	TestEqual(TEXT("No job while down"), Fixture.Env.JobsStarted, 1);
	TestEqual(TEXT("No fake-clock time taken"), Fixture.Env.Clock, Clock);

	// Past the interval one pull queues exactly one job and still answers at once.
	Fixture.Env.Clock += LoreReconnectIntervalSeconds + 1.0;
	for (int32 Round = 0; Round < 3; ++Round)
	{
		TArray<FPullRequest> Requests;
		Requests.Emplace(Item.Id);
		TestFalse(TEXT("Pull fails while the job is pending"), Fixture.Pull(Requests));
	}
	TestEqual(TEXT("Exactly one reconnect job"), Fixture.Env.JobsStarted, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendReconnectAfterTransportFailureTest, "System.Virtualization.Lore.Backend.ReconnectAfterTransportFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendReconnectAfterTransportFailureTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture(ShortWaitEntry);
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	Fixture.Env.bManualRunner = true;
	Fixture.Env.Clock = 100.0;
	const FPayloadFixture Item = MakePayload(81);
	Fixture.Env.Service.Remote->AddPayload(Item.Id, Item.Payload.GetCompressed().ToShared());
	Fixture.Env.Service.Remote->SetTransportFailure(true);

	TArray<FPullRequest> Failing;
	Failing.Emplace(Item.Id);
	TestFalse(TEXT("The failing pull fails"), Fixture.Pull(Failing));

	Fixture.Env.Service.Remote->SetTransportFailure(false);
	Fixture.Env.Clock += LoreReconnectIntervalSeconds + 1.0;
	const int32 OpenCalls = Fixture.Env.Service.OpenCalls.load();

	TArray<FPullRequest> Pending;
	Pending.Emplace(Item.Id);
	TestFalse(TEXT("The pull that starts the job does not wait for it"), Fixture.Pull(Pending));
	TestEqual(TEXT("One background job"), Fixture.Env.JobsStarted, 2);
	TestEqual(TEXT("The job has not run yet"), Fixture.Env.Service.OpenCalls.load(), OpenCalls);

	Fixture.Env.RunPending();
	TestEqual(TEXT("The job opened a session"), Fixture.Env.Service.OpenCalls.load(), OpenCalls + 1);

	TArray<FPullRequest> Recovered;
	Recovered.Emplace(Item.Id);
	TestTrue(TEXT("PullData succeeds after the job finished"), Fixture.Pull(Recovered));
	TestTrue(TEXT("The payload is delivered"), Recovered[0].IsSuccess());
	TestEqual(TEXT("No further job"), Fixture.Env.JobsStarted, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendPullGivesReasonTest, "System.Virtualization.Lore.Backend.PullGivesReasonWithoutSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendPullGivesReasonTest::RunTest(const FString& Parameters)
{
	FLoreConnectionTestEnv Env;
	Env.Service.LoginState = ELoreLoginState::NotLoggedIn;
	FLoreBackend Backend(TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache"));
	Backend.SetEnvironmentForTesting(Env.Make());
	AsBase(Backend).Initialize(ShortWaitEntry);
	AsBase(Backend).TryConnect(true);

	// The manager puts this text into its Retry/Quit dialog.
	TArray<FPullRequest> Requests;
	Requests.Emplace(MakeMissingId(94).Id);
	FText Errors;
	TestFalse(TEXT("PullData fails"), AsBase(Backend).PullData(Requests, IVirtualizationBackend::EPullFlags::None, Errors));
	TestTrue(TEXT("The error names the reason"), Errors.ToString().Contains(TEXT("not logged in")));
	TestTrue(TEXT("The error says how to log in"), Errors.ToString().Contains(TEXT("lore login")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendOverloadedKeepsSessionTest, "System.Virtualization.Lore.Backend.OverloadedKeepsSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendOverloadedKeepsSessionTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture(ShortWaitEntry);
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	const FPayloadFixture Present = MakePayload(93);
	Fixture.Env.Service.Remote->AddPayload(Present.Id, Present.Payload.GetCompressed().ToShared());
	Fixture.Env.Service.Remote->SetOverloaded(true);
	AddExpectedMessagePlain(TEXT("the Lore store is overloaded: fake slow down"), ELogVerbosity::Display,
		EAutomationExpectedMessageFlags::Contains, 1);

	const FIoHash Ids[] = { Present.Id };
	TArray<bool> Results;
	TestFalse(TEXT("The overloaded call returns false"), AsBase(Fixture.Backend).DoPayloadsExist(Ids, Results));
	TestEqual(TEXT("The session is not closed"), Fixture.Env.Service.Remote->NumCloseCalls(), 0);

	// No reconnect and no waiting for the interval: the next call uses the same session.
	Fixture.Env.Service.Remote->SetOverloaded(false);
	TestTrue(TEXT("The next call succeeds"), AsBase(Fixture.Backend).DoPayloadsExist(Ids, Results));
	TestTrue(TEXT("Result of the next call"), Results == TArray<bool>({ true }));
	TestEqual(TEXT("No reconnect job"), Fixture.Env.JobsStarted, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendExistsTransportFailureTest, "System.Virtualization.Lore.Backend.ExistsTransportFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendExistsTransportFailureTest::RunTest(const FString& Parameters)
{
	FConnectedBackend Fixture(ShortWaitEntry);
	if (!TestTrue(TEXT("Connected"), Fixture.bConnected))
	{
		return false;
	}
	Fixture.Env.bManualRunner = true;
	Fixture.Env.Clock = 100.0;
	const FPayloadFixture Present = MakePayload(91);
	const FPayloadFixture Missing = MakeMissingId(92);
	Fixture.Env.Service.Remote->AddPayload(Present.Id, Present.Payload.GetCompressed().ToShared());
	Fixture.Env.Service.Remote->SetTransportFailure(true);

	const FIoHash Ids[] = { Present.Id, Missing.Id };
	TArray<bool> Results;
	TestFalse(TEXT("The failing call returns false"), AsBase(Fixture.Backend).DoPayloadsExist(Ids, Results));

	const int32 FindCalls = Fixture.Env.Service.Remote->NumExistsCalls();
	TestFalse(TEXT("Returns false while down"), AsBase(Fixture.Backend).DoPayloadsExist(Ids, Results));
	TestEqual(TEXT("No session call while down"), Fixture.Env.Service.Remote->NumExistsCalls(), FindCalls);

	Fixture.Env.Service.Remote->SetTransportFailure(false);
	Fixture.Env.Clock += LoreReconnectIntervalSeconds + 1.0;
	TestFalse(TEXT("The call that starts the job does not wait for it"), AsBase(Fixture.Backend).DoPayloadsExist(Ids, Results));
	TestEqual(TEXT("One background job"), Fixture.Env.JobsStarted, 2);
	Fixture.Env.RunPending();

	TestTrue(TEXT("DoPayloadsExist succeeds after recovery"), AsBase(Fixture.Backend).DoPayloadsExist(Ids, Results));
	TestTrue(TEXT("Results after recovery"), Results == TArray<bool>({ true, false }));
	return true;
}

struct FServiceOverrideScope
{
	explicit FServiceOverrideScope(ILoreService* Service) { SetLoreServiceForTesting(Service); }
	~FServiceOverrideScope() { SetLoreServiceForTesting(nullptr); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendDefaultServiceTest, "System.Virtualization.Lore.Backend.DefaultService",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendDefaultServiceTest::RunTest(const FString& Parameters)
{
	ILoreService& Production = GetLoreService();
	{
		FFakeLoreService FakeService;
		FServiceOverrideScope Scope(&FakeService);
		TestTrue(TEXT("A service set by a test is the one handed out"), &GetLoreService() == &FakeService);
		TestTrue(TEXT("The default environment uses it"), FLoreConnectionEnvironment::MakeDefault().Service == &FakeService);
	}
	TestTrue(TEXT("Without one the service that calls Lore is handed out again"), &GetLoreService() == &Production);

	// Never interactive, so Initialize starts no connect job: that job would read the login store of whoever runs the test.
	FLoreConnectionEnvironment Env = FLoreConnectionEnvironment::MakeDefault();
	Env.IsInteractive = []() { return false; };
	TestTrue(TEXT("The default environment uses the service that calls Lore"), Env.Service == &Production);

	FLoreBackend Backend(TEXT("Project"), TEXT("LoreCache"), TEXT("Lore - LoreCache"));
	Backend.SetEnvironmentForTesting(Env);
	TestTrue(TEXT("Initialize with the default environment succeeds"), AsBase(Backend).Initialize(ValidEntry));

	// Initialize loads LoreCore, so Lore can be called wherever the build has it.
	TestTrue(TEXT("Initialize loaded the LoreCore module"), FModuleManager::Get().IsModuleLoaded(TEXT("LoreCore")));
	FString Reason;
	TestEqual(TEXT("Lore is available where the build has it"), Production.IsAvailable(Reason), WITH_LORE != 0);
	TestEqual(TEXT("A reason exactly when it is not"), Reason.IsEmpty(), WITH_LORE != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendManagerGraphPullTest, "System.Virtualization.Lore.Backend.ManagerGraphPull",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendManagerGraphPullTest::RunTest(const FString& Parameters)
{
	// A graph named on the command line replaces the graph of this test, and the manager then stops the process.
	FString CmdLineGraph;
	if (FParse::Value(FCommandLine::Get(), TEXT("-VABackendGraph="), CmdLineGraph)
		|| FParse::Value(FCommandLine::Get(), TEXT("-VA-BackendGraph="), CmdLineGraph))
	{
		AddInfo(TEXT("A backend graph is set on the command line, skipping"));
		return true;
	}

	FFakeLoreService Fake;
	const FPayloadFixture Item = MakePayload(7);
	Fake.Remote->AddPayload(Item.Id, Item.Payload.GetCompressed().ToShared());
	FServiceOverrideScope Scope(&Fake);

	FConfigFile ConfigFile;
	ConfigFile.SetString(TEXT("Core.VirtualizationModule"), TEXT("BackendGraph"), TEXT("LoreTestGraph"));
	ConfigFile.SetString(TEXT("LoreTestGraph"), TEXT("PersistentStorageHierarchy"), TEXT("(Entry=Lore)"));
	ConfigFile.SetString(TEXT("LoreTestGraph"), TEXT("Lore"), TEXT("(Type=Lore, RemoteUrl=\"lores://host\", RepositoryName=\"a/b\")"));

	FVirtualizationManager Manager;
	IVirtualizationSystem& System = Manager;
	System.Initialize(FInitParams(TEXT("Test"), ConfigFile));

	TestTrue(TEXT("Manager mounted a backend"), System.IsEnabled());
	const FCompressedBuffer Pulled = System.PullData(Item.Id);
	TestTrue(TEXT("Payload pulled through the manager"), !Pulled.IsNull());
	TestEqual(TEXT("Raw hash equals the id"), Pulled.GetRawHash(), Item.Id);
	return true;
}

} // namespace UE::Virtualization

#endif // WITH_DEV_AUTOMATION_TESTS
