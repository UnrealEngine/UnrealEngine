// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Compression/CompressedBuffer.h"
#include "Features/IModularFeatures.h"
#include "HAL/PlatformMisc.h"
#include "IO/IoHash.h"
#include "VirtualizationLoreSession.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "Virtualization/VirtualizationSystem.h"
#include "VirtualizationManager.h"

namespace UE::Virtualization
{

namespace
{

// Reads only: these tests never publish. The sample and unknown ids come from the manifests of the temp repository.
// They log in with a login store, so they run only against one the caller named with LORE_AUTH_PATH: never the user's own.
struct FLiveData
{
	FString RemoteUrl;
	FString RepositoryName;
	TArray<FIoHash> Sample;
	TArray<uint64> SampleSizes;
	TArray<FIoHash> Unknown;

	bool Load(FAutomationTestBase& Test)
	{
		const FString Entry = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_VA_LORE_LIVE_ENTRY"));
		const FString SamplePath = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_VA_LORE_LIVE_SAMPLE"));
		const FString UnknownPath = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_VA_LORE_LIVE_UNKNOWN"));
		if (!FParse::Value(*Entry, TEXT("RemoteUrl="), RemoteUrl) || !FParse::Value(*Entry, TEXT("RepositoryName="), RepositoryName)
			|| SamplePath.IsEmpty() || UnknownPath.IsEmpty() || FPlatformMisc::GetEnvironmentVariable(TEXT("LORE_AUTH_PATH")).IsEmpty())
		{
			Test.AddInfo(TEXT("UE_VA_LORE_LIVE_ENTRY, _SAMPLE, _UNKNOWN or LORE_AUTH_PATH is not set, skipping"));
			return false;
		}

		TArray<FString> SampleLines;
		TArray<FString> UnknownLines;
		if (!Test.TestTrue(TEXT("Sample file read"), FFileHelper::LoadFileToStringArray(SampleLines, *SamplePath))
			|| !Test.TestTrue(TEXT("Unknown file read"), FFileHelper::LoadFileToStringArray(UnknownLines, *UnknownPath)))
		{
			return false;
		}
		for (const FString& Line : SampleLines)
		{
			TArray<FString> Columns;
			Line.ParseIntoArray(Columns, TEXT("\t"));
			if (Columns.Num() >= 2 && Columns[0].Len() == 40)
			{
				Sample.Add(FIoHash(Columns[0]));
				SampleSizes.Add(FCString::Strtoui64(*Columns[1], nullptr, 10));
			}
		}
		for (const FString& Line : UnknownLines)
		{
			const FString Id = Line.TrimStartAndEnd();
			if (Id.Len() == 40)
			{
				Unknown.Add(FIoHash(Id));
			}
		}
		Test.TestEqual(TEXT("Sample count"), Sample.Num(), 1000);
		Test.TestEqual(TEXT("Unknown count"), Unknown.Num(), 50);
		return Sample.Num() == 1000 && Unknown.Num() == 50;
	}

	FString MakeEntry(const FString& Repository) const
	{
		return FString::Printf(TEXT("(Type=Lore, RemoteUrl=\"%s\", RepositoryName=\"%s\", ConnectWaitSeconds=30, Required=true)"), *RemoteUrl,
			*Repository);
	}

	/** The smallest sample ids keep the downloaded volume modest. */
	TArray<FIoHash> SmallestSample(int32 Count) const
	{
		TArray<int32> Order;
		for (int32 Index = 0; Index < Sample.Num(); ++Index)
		{
			Order.Add(Index);
		}
		Order.Sort([this](int32 A, int32 B) { return SampleSizes[A] < SampleSizes[B]; });
		TArray<FIoHash> Out;
		for (int32 Index = 0; Index < Count && Index < Order.Num(); ++Index)
		{
			Out.Add(Sample[Order[Index]]);
		}
		return Out;
	}
};

TUniquePtr<IVirtualizationBackend> CreateLoreBackend(const FString& Entry, bool& bOutInitialized)
{
	const TArray<IVirtualizationBackendFactory*> Factories =
		IModularFeatures::Get().GetModularFeatureImplementations<IVirtualizationBackendFactory>(FName("VirtualizationBackendFactory"));
	for (IVirtualizationBackendFactory* Factory : Factories)
	{
		if (Factory->GetName() == FName("Lore"))
		{
			TUniquePtr<IVirtualizationBackend> Backend = Factory->CreateInstance(TEXT("Project"), TEXT("LoreLive"));
			bOutInitialized = Backend && Backend->Initialize(Entry);
			return Backend;
		}
	}
	bOutInitialized = false;
	return nullptr;
}

} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendLiveLoginStateTest, "System.Virtualization.Lore.Live.LoginState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendLiveLoginStateTest::RunTest(const FString& Parameters)
{
	FString RemoteUrl;
	const FString Entry = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_VA_LORE_LIVE_ENTRY"));
	const FString Expect = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_VA_LORE_LIVE_EXPECT_LOGIN"));
	if (!FParse::Value(*Entry, TEXT("RemoteUrl="), RemoteUrl) || Expect.IsEmpty()
		|| FPlatformMisc::GetEnvironmentVariable(TEXT("LORE_AUTH_PATH")).IsEmpty())
	{
		AddInfo(TEXT("UE_VA_LORE_LIVE_ENTRY, UE_VA_LORE_LIVE_EXPECT_LOGIN and LORE_AUTH_PATH are required, skipping"));
		return true;
	}

	ELoreLoginState Want = ELoreLoginState::Unknown;
	if (Expect == TEXT("LoggedIn")) { Want = ELoreLoginState::LoggedIn; }
	else if (Expect == TEXT("Expired")) { Want = ELoreLoginState::Expired; }
	else if (Expect == TEXT("NotLoggedIn")) { Want = ELoreLoginState::NotLoggedIn; }
	else { AddError(TEXT("UE_VA_LORE_LIVE_EXPECT_LOGIN must be LoggedIn, Expired or NotLoggedIn")); return false; }

	FModuleManager::Get().LoadModule(TEXT("LoreCore"));
	FString Reason;
	if (!TestTrue(*FString::Printf(TEXT("Lore is available (%s)"), *Reason), GetLoreService().IsAvailable(Reason)))
	{
		return false;
	}
	TestEqual(TEXT("The login check matches the login store"), static_cast<int32>(GetLoreService().GetLoginState(RemoteUrl)),
		static_cast<int32>(Want));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendLiveExistsSampleTest, "System.Virtualization.Lore.Live.ExistsSample",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendLiveExistsSampleTest::RunTest(const FString& Parameters)
{
	FLiveData Data;
	if (!Data.Load(*this))
	{
		return true;
	}

	bool bInitialized = false;
	const TUniquePtr<IVirtualizationBackend> Backend = CreateLoreBackend(Data.MakeEntry(Data.RepositoryName), bInitialized);
	if (!TestTrue(TEXT("Backend created and initialized"), bInitialized)
		|| !TestTrue(TEXT("Connected"), Backend->TryConnect(true) == IVirtualizationBackend::EConnectionStatus::Connected))
	{
		return false;
	}

	// The remote is a store that others use: a few hundred ids show that one call answers many.
	const int32 NumKnown = 250;
	TArray<FIoHash> Ids(Data.Sample.GetData(), NumKnown);
	Ids.Append(Data.Unknown);
	TArray<bool> Results;
	if (!TestTrue(TEXT("One call answers"), Backend->DoPayloadsExist(Ids, Results))
		|| !TestEqual(TEXT("One result per id"), Results.Num(), Ids.Num()))
	{
		return false;
	}

	int32 Found = 0;
	int32 Missing = 0;
	for (int32 Index = 0; Index < Results.Num(); ++Index)
	{
		Found += Index < NumKnown && Results[Index];
		Missing += Index >= NumKnown && !Results[Index];
	}
	TestEqual(TEXT("All asked sample ids exist"), Found, NumKnown);
	TestEqual(TEXT("No unknown id exists"), Missing, Data.Unknown.Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendLivePullSampleTest, "System.Virtualization.Lore.Live.PullSample",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendLivePullSampleTest::RunTest(const FString& Parameters)
{
	FLiveData Data;
	if (!Data.Load(*this))
	{
		return true;
	}

	bool bInitialized = false;
	const TUniquePtr<IVirtualizationBackend> Backend = CreateLoreBackend(Data.MakeEntry(Data.RepositoryName), bInitialized);
	if (!TestTrue(TEXT("Backend created and initialized"), bInitialized)
		|| !TestTrue(TEXT("Connected"), Backend->TryConnect(true) == IVirtualizationBackend::EConnectionStatus::Connected))
	{
		return false;
	}

	TArray<FPullRequest> Requests;
	for (const FIoHash& Id : Data.SmallestSample(100))
	{
		Requests.Emplace(Id);
	}
	FText Errors;
	TestTrue(TEXT("PullData succeeds"), Backend->PullData(Requests, IVirtualizationBackend::EPullFlags::None, Errors));
	TestTrue(TEXT("No error text"), Errors.IsEmpty());

	int32 Matching = 0;
	for (const FPullRequest& Request : Requests)
	{
		Matching += Request.IsSuccess() && Request.GetPayload().GetRawHash() == Request.GetIdentifier();
	}
	TestEqual(TEXT("Every pulled payload has the raw hash of its id"), Matching, Requests.Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendLivePullUnknownTest, "System.Virtualization.Lore.Live.PullUnknown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendLivePullUnknownTest::RunTest(const FString& Parameters)
{
	FLiveData Data;
	if (!Data.Load(*this))
	{
		return true;
	}

	bool bInitialized = false;
	const TUniquePtr<IVirtualizationBackend> Backend = CreateLoreBackend(Data.MakeEntry(Data.RepositoryName), bInitialized);
	if (!TestTrue(TEXT("Backend created and initialized"), bInitialized)
		|| !TestTrue(TEXT("Connected"), Backend->TryConnect(true) == IVirtualizationBackend::EConnectionStatus::Connected))
	{
		return false;
	}

	TArray<FPullRequest> Requests;
	for (const FIoHash& Id : Data.Unknown)
	{
		Requests.Emplace(Id);
	}
	FText Errors;
	TestTrue(TEXT("PullData succeeds"), Backend->PullData(Requests, IVirtualizationBackend::EPullFlags::None, Errors));
	TestTrue(TEXT("No error text"), Errors.IsEmpty());

	int32 Untouched = 0;
	for (const FPullRequest& Request : Requests)
	{
		Untouched += !Request.IsSuccess() && Request.GetPayload().IsNull();
	}
	TestEqual(TEXT("No request got a payload"), Untouched, Requests.Num());
	TestTrue(TEXT("Still connected"), Backend->TryConnect(false) == IVirtualizationBackend::EConnectionStatus::Connected);

	// A second call proves the session survived the misses.
	TArray<bool> Results;
	TestTrue(TEXT("Exists still answers"), Backend->DoPayloadsExist(MakeArrayView(Data.Sample.GetData(), 1), Results) && Results.Num() == 1
		&& Results[0]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendLiveUnknownRepositoryTest, "System.Virtualization.Lore.Live.UnknownRepository",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendLiveUnknownRepositoryTest::RunTest(const FString& Parameters)
{
	FLiveData Data;
	if (!Data.Load(*this))
	{
		return true;
	}

	AddExpectedError(TEXT("example/does-not-exist"), EAutomationExpectedErrorFlags::Contains, 1);
	bool bInitialized = false;
	const TUniquePtr<IVirtualizationBackend> Backend = CreateLoreBackend(Data.MakeEntry(TEXT("example/does-not-exist")), bInitialized);
	if (!TestTrue(TEXT("Backend created and initialized"), bInitialized))
	{
		return false;
	}
	TestTrue(TEXT("Connect ends in Error"), Backend->TryConnect(true) == IVirtualizationBackend::EConnectionStatus::Error);
	TArray<bool> Results;
	TestFalse(TEXT("Exists fails while down"), Backend->DoPayloadsExist(MakeArrayView(Data.Sample.GetData(), 1), Results));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLoreBackendLiveManagerPullTest, "System.Virtualization.Lore.Live.ManagerPull",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FLoreBackendLiveManagerPullTest::RunTest(const FString& Parameters)
{
	// A graph named on the command line replaces the graph of this test, and the manager then stops the process.
	FString CmdLineGraph;
	if (FParse::Value(FCommandLine::Get(), TEXT("-VABackendGraph="), CmdLineGraph)
		|| FParse::Value(FCommandLine::Get(), TEXT("-VA-BackendGraph="), CmdLineGraph))
	{
		AddInfo(TEXT("A backend graph is set on the command line, skipping"));
		return true;
	}

	FLiveData Data;
	if (!Data.Load(*this))
	{
		return true;
	}

	// The only persistent backend is Lore: no Perforce backend and no Perforce environment is involved.
	FConfigFile ConfigFile;
	ConfigFile.SetString(TEXT("Core.VirtualizationModule"), TEXT("BackendGraph"), TEXT("LoreLiveGraph"));
	ConfigFile.SetString(TEXT("LoreLiveGraph"), TEXT("PersistentStorageHierarchy"), TEXT("(Entry=Lore)"));
	ConfigFile.SetString(TEXT("LoreLiveGraph"), TEXT("Lore"), *Data.MakeEntry(Data.RepositoryName));

	FVirtualizationManager Manager;
	IVirtualizationSystem& System = Manager;
	System.Initialize(FInitParams(TEXT("Test"), ConfigFile));
	if (!TestTrue(TEXT("Manager mounted a backend"), System.IsEnabled()))
	{
		return false;
	}

	int32 Pulled = 0;
	const TArray<FIoHash> Ids = Data.SmallestSample(3);
	for (const FIoHash& Id : Ids)
	{
		const FCompressedBuffer Payload = System.PullData(Id);
		Pulled += !Payload.IsNull() && Payload.GetRawHash() == Id;
	}
	TestEqual(TEXT("Every payload pulled through the manager matches its id"), Pulled, Ids.Num());
	return true;
}

} // namespace UE::Virtualization

#endif // WITH_DEV_AUTOMATION_TESTS
