// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Containers/AnsiString.h"
#include "Cooker/CookArtifact.h"
#include "Cooker/CookServerAccess.h"
#include "Cooker/DefaultCookHost.h"
#include "CookOnTheSide/CookOnTheFlyServer.h"
#include "CookTestProject.h"
#include "Dom/JsonObject.h"
#include "TestHarness.h"

namespace UE::Cook::Tests
{

static int32 GNumTestArtifacts = 0;

class FTestArtifact final : public ICookArtifact
{
public:
	FTestArtifact(const TCHAR* InName, int32 InNumJobs) : Name(InName), NumJobs(InNumJobs) { ++GNumTestArtifacts; }
	virtual ~FTestArtifact() override { --GNumTestArtifacts; }

	virtual FString GetArtifactName() const override { return FString("CookerTests") + Name; }
	virtual bool HasAsyncWork() const override { return NumJobs > 0; }
	virtual int32 GetNumRemainingAsyncJobs() const override { return NumJobs; }
	virtual void ProcessAsyncResults(float TimeSlice) override { NumJobs = 0; LastTimeSlice = TimeSlice; }
	virtual void OnMachineResourcesChanged(int32 InNumCores, int32 InNumCoresIncludingHyperthreads) override
	{
		NumCores = InNumCores;
		NumCoresIncludingHyperthreads = InNumCoresIncludingHyperthreads;
	}
	virtual void GetCookStats(FJsonObject& Stats) const override { Stats.SetNumberField(Name, NumJobs); }

	const TCHAR* Name;
	int32 NumJobs;
	float LastTimeSlice = -1.f;
	int32 NumCores = 0;
	int32 NumCoresIncludingHyperthreads = 0;
};

// Registers the test artifacts with the cook servers initialized while it exists.
struct FTestArtifacts
{
	using FArtifact = TRefCountPtr<ICookArtifact>;
	FAutoCookArtifact Idle{ [](UCookOnTheFlyServer&) -> FArtifact { return new FTestArtifact(TEXT("Idle"), 0); } };
	FAutoCookArtifact Busy{ [](UCookOnTheFlyServer&) -> FArtifact { return new FTestArtifact(TEXT("Busy"), 2); } };
	FAutoCookArtifact Busier{ [](UCookOnTheFlyServer&) -> FArtifact { return new FTestArtifact(TEXT("Busier"), 3); } };
};

static FTestArtifact* FindTestArtifact(const UCookOnTheFlyServer& Server, const TCHAR* ArtifactName)
{
	return static_cast<FTestArtifact*>(FCookServerAccess::FindArtifact(Server, ArtifactName));
}

TEST_CASE("Cooker::Artifacts::ServerAsksAllOfThem", "[Cooker]")
{
	FTestArtifacts Registered;
	{
		FDefaultCookHost Host;
		UCookOnTheFlyServer Server(Host);
		CHECK(FindTestArtifact(Server, TEXT("CookerTestsBusy")) == nullptr);
		CHECK(!Server.HasArtifactAsyncWork());
		CHECK(Server.GetNumRemainingArtifactAsyncJobs() == 0);

		Server.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None);
		FTestArtifact* Idle = FindTestArtifact(Server, TEXT("CookerTestsIdle"));
		FTestArtifact* Busy = FindTestArtifact(Server, TEXT("CookerTestsBusy"));
		FTestArtifact* Busier = FindTestArtifact(Server, TEXT("CookerTestsBusier"));
		REQUIRE(Idle);
		REQUIRE(Busy);
		REQUIRE(Busier);
		CHECK(FindTestArtifact(Server, TEXT("CookerTestsNotAdded")) == nullptr);
		CHECK(GNumTestArtifacts == 3);

		CHECK(Server.HasArtifactAsyncWork());
		CHECK(Server.GetNumRemainingArtifactAsyncJobs() == 5);

		FJsonObject Stats;
		Server.GetArtifactCookStats(Stats);
		CHECK(Stats.Values.Num() == 3);
		CHECK(Stats.GetNumberField(TEXT("Busier")) == 3);

		Server.OnMachineResourcesChanged(8, 16);
		for (const FTestArtifact* Artifact : { Idle, Busy, Busier })
		{
			CHECK(Artifact->NumCores == 8);
			CHECK(Artifact->NumCoresIncludingHyperthreads == 16);
		}

		// One busy artifact is enough for the server to have work.
		Busier->NumJobs = 0;
		CHECK(Server.HasArtifactAsyncWork());
		CHECK(Server.GetNumRemainingArtifactAsyncJobs() == 2);

		Server.ProcessArtifactAsyncResults(0.5f);
		CHECK(Idle->LastTimeSlice == 0.5f);
		CHECK(Busy->LastTimeSlice == 0.5f);
		CHECK(!Server.HasArtifactAsyncWork());
		CHECK(Server.GetNumRemainingArtifactAsyncJobs() == 0);
	}
	CHECK(GNumTestArtifacts == 0);
}

TEST_CASE("Cooker::Artifacts::EachServerHasItsOwn", "[Cooker]")
{
	FDefaultCookHost Host;
	{
		FTestArtifacts Registered;
		UCookOnTheFlyServer First(Host);
		First.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None);
		{
			UCookOnTheFlyServer Second(Host);
			Second.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None);
			CHECK(GNumTestArtifacts == 6);
			CHECK(FindTestArtifact(First, TEXT("CookerTestsBusy")) != FindTestArtifact(Second, TEXT("CookerTestsBusy")));

			Second.ProcessArtifactAsyncResults(0.f);
			CHECK(!Second.HasArtifactAsyncWork());
			CHECK(First.GetNumRemainingArtifactAsyncJobs() == 5);
		}
		CHECK(GNumTestArtifacts == 3);
		CHECK(FindTestArtifact(First, TEXT("CookerTestsBusy")) != nullptr);
	}

	// A server initialized after the registration is gone does not get the artifacts.
	UCookOnTheFlyServer Later(Host);
	Later.Initialize(ECookMode::CookByTheBook, ECookInitializationFlags::None);
	CHECK(GNumTestArtifacts == 0);
	CHECK(FindTestArtifact(Later, TEXT("CookerTestsBusy")) == nullptr);
}

// Records the points of a cook it is called at.
static FAnsiString GCalls;
static int32 GNumSettingsVersionsCalls = 0;

class FRecordingArtifact final : public ICookArtifact
{
public:
	virtual FString GetArtifactName() const override { return "CookerTestsRecorder"; }
	virtual void OnSessionPlatformsSelected(FBeginCookContext&) override { GCalls += "SessionPlatformsSelected "; }
	virtual void OnBeginCookSettingsLoaded(FBeginCookContext&) override { GCalls += "SettingsLoaded "; }
	virtual void OnBeginCookStartAsyncWork(FBeginCookContext&) override { GCalls += "StartAsyncWork "; }
	virtual void OnBeginCookSandboxReady(FBeginCookContext&) override { GCalls += "SandboxReady "; }
	virtual void OnBeginCookPackageWritersReady(FBeginCookContext&) override { GCalls += "PackageWritersReady "; }
	virtual void AddPollables() override { GCalls += "AddPollables "; }
	virtual void OnEndCookRegisterChunkDataGenerators() override { GCalls += "RegisterChunkDataGenerators "; }
	virtual void OnEndCookBeforeCollect() override { GCalls += "BeforeCollect "; }
	virtual void OnEndCookAfterCollect() override { GCalls += "AfterCollect "; }
	virtual void OnEndCookSavePlatform(const ITargetPlatform* TargetPlatform) override { GCalls += TargetPlatform ? "SavePlatform " : "SaveNoPlatform "; }
	virtual void OnEndCookShutdown() override { GCalls += "EndCookShutdown "; }
	virtual void OnShutdownCookByTheBook() override { GCalls += "ShutdownCookByTheBook "; }
	virtual void AddSettingsVersions(const ITargetPlatform* TargetPlatform, TMap<FString, FString>& Versions) const override
	{
		GNumSettingsVersionsCalls += TargetPlatform ? 1 : 0;
	}
};

// Registers the recording artifact for as long as it exists.
struct FCallRecorder
{
	FCallRecorder()
	{
		GCalls.Reset();
		GNumSettingsVersionsCalls = 0;
	}

	FAutoCookArtifact Artifact{ [](UCookOnTheFlyServer&) -> TRefCountPtr<ICookArtifact> { return new FRecordingArtifact; } };
};

static const ANSICHAR* const GBeginCookCalls = "SessionPlatformsSelected SettingsLoaded StartAsyncWork "
	"SandboxReady PackageWritersReady AddPollables ";
static const ANSICHAR* const GEndCookCalls = "RegisterChunkDataGenerators BeforeCollect AfterCollect SavePlatform EndCookShutdown "
	"ShutdownCookByTheBook ";

TEST_CASE("Cooker::Artifacts::CookByTheBookCallsThemInOrder", "[Cooker]")
{
	FCookTestProject Project;
	Project.SaveAsset(TEXT("A"), 1);

	{
		FCallRecorder Recorder;
		REQUIRE(Project.Cook({ TEXT("A") }).Num() == 1);
		CHECK(GCalls == FAnsiString(GBeginCookCalls) + GEndCookCalls);
		CHECK(GNumSettingsVersionsCalls > 0);
	}

	// A cook that finds nothing to do makes the same calls.
	FCallRecorder Recorder;
	REQUIRE(Project.Cook({ TEXT("A") }).IsEmpty());
	CHECK(GCalls == FAnsiString(GBeginCookCalls) + GEndCookCalls);
}

TEST_CASE("Cooker::Artifacts::CancelledCookShutsDown", "[Cooker]")
{
	FCookTestProject Project;
	Project.SaveAsset(TEXT("A"), 1, TEXT("B"));
	Project.SaveAsset(TEXT("B"), 1);

	{
		FCallRecorder Recorder;
		Project.OnCookStarted = [](UCookOnTheFlyServer& Server) { Server.CancelCookByTheBook(); };
		CHECK(Project.Cook({ TEXT("A") }).IsEmpty());
		// What the begin of the cook set for the process is restored, and nothing of the end of a cook is called.
		CHECK(GCalls == FAnsiString(GBeginCookCalls) + "ShutdownCookByTheBook ");
	}

	// The cancelled cook left nothing behind that a later cook takes for cooked.
	Project.OnCookStarted = nullptr;
	CHECK(Project.Cook({ TEXT("A") }).Num() == 2);
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
