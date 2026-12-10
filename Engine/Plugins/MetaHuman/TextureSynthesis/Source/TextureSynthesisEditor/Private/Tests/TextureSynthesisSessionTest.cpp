// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ResourceSource.h"
#include "TextureSynthesisModel.h"
#include "TextureSynthesisSession.h"
#include "TextureSynthesisSessionTestTypes.h"
#include "TextureSynthesisTestUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::TextureSynthesis::Tests::Session
{
	const FName Basecolor(TEXT("Basecolor"));
	const TCHAR* const OverrideVariable = TEXT("TextureSynthesis.ModelSource");

	/** A session test config with a model of version InVersion imported, and a control that holds and records its models. */
	struct FSessionTestSetup
	{
		TStrongObjectPtr<UTextureSynthesisSessionTestConfig> Config;
		TSharedRef<FTextureSynthesisSessionTestControl> Control = MakeShared<FTextureSynthesisSessionTestControl>();

		~FSessionTestSetup()
		{
			// No load waits for the test once it ends.
			Control->ReleaseLoads();
			Control->CompleteRequests();
		}

		bool Create(FAutomationTestBase& InTest, const FString& InVersion = TEXT("asset-1"))
		{
			Config.Reset(NewObject<UTextureSynthesisSessionTestConfig>(GetTransientPackage()));
			Config->Control = Control;
			FString Error;
			const FString Folder = UTextureSynthesisSessionTestConfig::WriteModelFolder(TEXT("Asset"), InVersion);
			return TestTrueWithError(InTest, TEXT("The session test model imports"), !Folder.IsEmpty() && Config->ImportModel(Folder, Error), Error);
		}
	};

	/** A head of three corners whose first position has InX, so that the model's events tell heads apart. */
	FHeadMesh MakeHead(float InX)
	{
		FHeadMesh Head;
		Head.Positions = { FVector3f(InX, 0.0f, 0.0f), FVector3f(1.0f, 0.0f, 0.0f), FVector3f(0.0f, 0.0f, 1.0f) };
		Head.UVs = { FVector2f(0.0f, 0.0f), FVector2f(1.0f, 0.0f), FVector2f(0.0f, 1.0f) };
		return Head;
	}

	FTextureSynthesisSessionTestInputs MakeInputs(int32 InValue)
	{
		FTextureSynthesisSessionTestInputs Inputs;
		Inputs.Value = InValue;
		return Inputs;
	}

	TFuture<FTextureSynthesisResult> StartRequest(FTextureSynthesisSession& InSession, int32 InValue)
	{
		return InSession.StartTextureSynthesisRequestAsync(FConstStructView::Make(MakeInputs(InValue)), TArray<FName>({ Basecolor }));
	}

	/**
	 * Runs what the session waits for, as frames would: the game-thread tasks (the end of a load) and the core ticker (its
	 * head changes and requests), until InCondition holds or InSeconds pass. Returns InCondition.
	 */
	bool RunUntil(TFunctionRef<bool()> InCondition, double InSeconds = 10.0)
	{
		const double EndTime = FPlatformTime::Seconds() + InSeconds;
		while (!InCondition() && FPlatformTime::Seconds() < EndTime)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FTSTicker::GetCoreTicker().Tick(0.0f);
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return InCondition();
	}

	/** Runs a few rounds of the game-thread tasks and the core ticker, for work that is not expected to happen. */
	void RunRounds(int32 InRounds = 4)
	{
		for (int32 Round = 0; Round < InRounds; ++Round)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FTSTicker::GetCoreTicker().Tick(0.0f);
		}
	}

	/** Loads InSetup's model into a new session and waits for it. Null with an error when it does not load. */
	TSharedPtr<FTextureSynthesisSession> LoadSession(FAutomationTestBase& InTest, FSessionTestSetup& InSetup)
	{
		const TSharedRef<FTextureSynthesisSession> Session = FTextureSynthesisSession::Create(TEXT("SessionTest"));
		TFuture<FText> Loaded = Session->StartLoadAsync(InSetup.Config.Get(), FConstStructView());
		if (!InTest.TestTrue(TEXT("The model loads"), RunUntil([&Loaded] { return Loaded.IsReady(); })) || !TestTrueWithError(InTest, TEXT("The model loads without error"),
			Loaded.Get().IsEmpty(), Loaded.Get().ToString()))
		{
			return nullptr;
		}
		return Session;
	}
}

/**
 * One request runs at a time and only the newest waiting one starts next: a waiting request that a newer one replaces
 * completes at once with an error and never reaches the model, and the newest starts once the running one has ended.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisSessionNewestWinsTest, "TextureSynthesis.Session.NewestWins",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisSessionNewestWinsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::Session;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("A process-wide model override is set, which every session loads; skipping."));
		return true;
	}
	FSessionTestSetup Setup;
	if (!Setup.Create(*this))
	{
		return false;
	}
	const TSharedPtr<FTextureSynthesisSession> Session = LoadSession(*this, Setup);
	if (!Session)
	{
		return false;
	}
	Session->SetHeadMesh(MakeHead(1.0f), TEXT("Head"));
	Setup.Control->bHoldRequests = true;

	TFuture<FTextureSynthesisResult> First = StartRequest(*Session, 1);
	TestFalse(TEXT("A request returns before it runs"), First.IsReady());
	TestTrue(TEXT("The first request starts on the next tick"), RunUntil([&Session] { return Session->IsRequestRunning(); }));
	TFuture<FTextureSynthesisResult> Second = StartRequest(*Session, 2);
	TFuture<FTextureSynthesisResult> Third = StartRequest(*Session, 3);
	TestTrue(TEXT("A newer request replaces the waiting one at once"), Second.IsReady() && !Second.Get().IsValid()
		&& Second.Get().Error.ToString() == TEXT("A newer texture request (P3) replaced this one before it ran"));
	TestTrue(TEXT("The newest request waits while one runs"), Session->IsRequestRunning() && Session->IsRequestWaiting() && !Third.IsReady());
	RunRounds();
	TestFalse(TEXT("Nothing starts while the running request holds"), Third.IsReady() || First.IsReady());

	Setup.Control->CompleteRequests();
	TestTrue(TEXT("The running request completes"), RunUntil([&First] { return First.IsReady(); }));
	TestTrue(TEXT("The running request makes its image"), First.Get().IsValid() && First.Get().Images.FindRef(Basecolor).AsBGRA8()[0].R == 1);
	TestTrue(TEXT("The newest request starts once the running one ended"), RunUntil([&Session] { return Session->IsRequestRunning(); }));
	Setup.Control->CompleteRequests();
	TestTrue(TEXT("The newest request completes"), RunUntil([&Third] { return Third.IsReady(); }));
	TestTrue(TEXT("The newest request makes its image"), Third.Get().IsValid() && Third.Get().Images.FindRef(Basecolor).AsBGRA8()[0].R == 3);
	TestEqual(TEXT("The model ran the first and the newest request only"), Setup.Control->Events,
		TArray<FString>({ TEXT("set 1"), TEXT("start 1"), TEXT("finish 1"), TEXT("start 3"), TEXT("finish 3") }));
	TestFalse(TEXT("Nothing runs or waits afterwards"), Session->IsRequestRunning() || Session->IsRequestWaiting());
	return true;
}

/**
 * Every future the session returns is set exactly once: a refused request, a replaced load, a replaced request, and the
 * load, running and waiting requests of a session that is released.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisSessionEveryFutureOnceTest, "TextureSynthesis.Session.EveryFutureOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisSessionEveryFutureOnceTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::Session;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("A process-wide model override is set, which every session loads; skipping."));
		return true;
	}
	FSessionTestSetup Setup;
	if (!Setup.Create(*this))
	{
		return false;
	}

	// Each future counts the times its continuation runs, which is once per value set.
	TArray<TSharedRef<std::atomic<int32>>> Counts;
	const auto Count = [&Counts]<typename ValueType>(TFuture<ValueType>&& InFuture)
	{
		const TSharedRef<std::atomic<int32>> Calls = MakeShared<std::atomic<int32>>(0);
		Counts.Add(Calls);
		return InFuture.Next([Calls](ValueType InValue)
		{
			++*Calls;
			return InValue;
		});
	};

	TSharedPtr<FTextureSynthesisSession> Session = FTextureSynthesisSession::Create(TEXT("SessionTest"));
	TFuture<FTextureSynthesisResult> Refused = Count(StartRequest(*Session, 1));
	TestTrue(TEXT("A request before the load is refused at once"), Refused.IsReady() && Refused.Get().Error.ToString() == TEXT("The texture synthesis model is not loaded"));

	Setup.Control->bHoldLoads = true;
	TFuture<FText> Replaced = Count(Session->StartLoadAsync(Setup.Config.Get(), FConstStructView()));
	TFuture<FText> Loaded = Count(Session->StartLoadAsync(Setup.Config.Get(), FConstStructView()));
	TestTrue(TEXT("A load that a newer one replaces completes at once"), Replaced.IsReady()
		&& Replaced.Get().ToString() == TEXT("A newer load of the texture synthesis session replaced this one"));
	Setup.Control->ReleaseLoads();
	TestTrue(TEXT("The newer load completes"), RunUntil([&Loaded] { return Loaded.IsReady(); }) && Loaded.Get().IsEmpty());
	TestTrue(TEXT("The replaced load's model is dropped when it arrives"), RunUntil([&Setup] { return Setup.Control->NumLoadsEnded.load() == 2; }));
	RunRounds();
	TestTrue(TEXT("The session is ready with the newer load's model"), Session->IsReady() && Session->GetModelVersion() == TEXT("session-asset-1"));

	Session->SetHeadMesh(MakeHead(1.0f), TEXT("Head"));
	Setup.Control->bHoldRequests = true;
	TFuture<FTextureSynthesisResult> Running = Count(StartRequest(*Session, 2));
	RunUntil([&Session] { return Session->IsRequestRunning(); });
	TFuture<FTextureSynthesisResult> ReplacedRequest = Count(StartRequest(*Session, 3));
	TFuture<FTextureSynthesisResult> Waiting = Count(StartRequest(*Session, 4));
	Setup.Control->bHoldLoads = true;
	FTextureSynthesisSessionTestOptions Options;
	Options.Detail = 2;
	TFuture<FText> Loading = Count(Session->StartLoadAsync(Setup.Config.Get(), FConstStructView::Make(Options)));
	TestTrue(TEXT("A new load completes the waiting request at once"), Waiting.IsReady() && Waiting.Get().Error.ToString() == TEXT("The texture synthesis session loads another model"));

	Session.Reset();
	TestTrue(TEXT("Releasing the session completes the running request"), Running.IsReady() && Running.Get().Error.ToString() == TEXT("The texture synthesis session was released"));
	TestTrue(TEXT("Releasing the session completes the load"), Loading.IsReady() && Loading.Get().ToString() == TEXT("The texture synthesis session was released"));
	Setup.Control->ReleaseLoads();
	Setup.Control->CompleteRequests();
	RunUntil([&Setup] { return Setup.Control->NumLoadsEnded.load() == 3; });
	RunRounds();

	for (int32 Index = 0; Index < Counts.Num(); ++Index)
	{
		TestEqual(FString::Printf(TEXT("Future %d is set once"), Index), Counts[Index]->load(), 1);
	}
	TestTrue(TEXT("Every future is ready"), Refused.IsReady() && Replaced.IsReady() && Loaded.IsReady() && Running.IsReady() && ReplacedRequest.IsReady()
		&& Waiting.IsReady() && Loading.IsReady());
	return true;
}

/**
 * Shutdown with a load and with a request in flight: the load's future completes at once and its model is dropped when
 * it arrives; the running request's future completes at once and its task, which the session waits for, has ended when
 * Shutdown returns; the session serves nothing afterwards.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisSessionShutdownInFlightTest, "TextureSynthesis.Session.ShutdownInFlight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisSessionShutdownInFlightTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::Session;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("A process-wide model override is set, which every session loads; skipping."));
		return true;
	}
	FSessionTestSetup Setup;
	if (!Setup.Create(*this))
	{
		return false;
	}

	// A load in flight.
	{
		Setup.Control->bHoldLoads = true;
		const TSharedRef<FTextureSynthesisSession> Session = FTextureSynthesisSession::Create(TEXT("SessionTest"));
		TFuture<FText> Loading = Session->StartLoadAsync(Setup.Config.Get(), FConstStructView());
		TestTrue(TEXT("The load waits on its task"), Session->IsLoading() && !Loading.IsReady());
		Session->Shutdown();
		TestTrue(TEXT("Shutdown completes the load at once"), Loading.IsReady() && Loading.Get().ToString() == TEXT("The texture synthesis session was shut down"));
		Setup.Control->ReleaseLoads();
		TestTrue(TEXT("The load's task ends"), RunUntil([&Setup] { return Setup.Control->NumLoadsEnded.load() == 1; }));
		RunRounds();
		TestFalse(TEXT("The model of a load that ends after shutdown is dropped"), Session->IsReady() || Session->GetModel().IsValid());
		Setup.Control->bHoldLoads = false;
	}

	// A request in flight.
	const TSharedPtr<FTextureSynthesisSession> Session = LoadSession(*this, Setup);
	if (!Session)
	{
		return false;
	}
	Session->SetHeadMesh(MakeHead(1.0f), TEXT("Head"));
	Setup.Control->bHoldRequests = true;
	TFuture<FTextureSynthesisResult> Running = StartRequest(*Session, 1);
	TestTrue(TEXT("The request runs"), RunUntil([&Session] { return Session->IsRequestRunning(); }));
	TFuture<FTextureSynthesisResult> Waiting = StartRequest(*Session, 2);
	Session->Shutdown();
	TestTrue(TEXT("Shutdown completes the running request at once"), Running.IsReady() && Running.Get().Error.ToString() == TEXT("The texture synthesis session was shut down"));
	TestTrue(TEXT("Shutdown completes the waiting request at once"), Waiting.IsReady() && Waiting.Get().Error.ToString() == TEXT("The texture synthesis session was shut down"));
	TestEqual(TEXT("Shutdown waited for the running request's task"), Setup.Control->CompleteRequests(), 0);
	TestFalse(TEXT("The session serves nothing more"), Session->IsReady() || Session->IsRequestRunning() || Session->IsRequestWaiting());
	TFuture<FText> Again = Session->StartLoadAsync(Setup.Config.Get(), FConstStructView());
	TestTrue(TEXT("A shut-down session loads no more"), Again.IsReady() && Again.Get().ToString() == TEXT("The texture synthesis session was shut down"));
	TFuture<FTextureSynthesisResult> After = StartRequest(*Session, 3);
	TestTrue(TEXT("A shut-down session refuses requests at once"), After.IsReady() && !After.Get().IsValid());
	RunRounds();
	TestEqual(TEXT("The model finished no request of the shut-down session"), Setup.Control->Events, TArray<FString>({ TEXT("set 1"), TEXT("start 1") }));
	return true;
}

/**
 * The head reaches the model only between requests: a head set or updated while a request runs is applied after it has
 * ended and before the next one starts, so that a running request and the model agree about the head. A new model gets
 * the last head again.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisSessionHeadBetweenRequestsTest, "TextureSynthesis.Session.HeadBetweenRequests",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisSessionHeadBetweenRequestsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::Session;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("A process-wide model override is set, which every session loads; skipping."));
		return true;
	}
	FSessionTestSetup Setup;
	if (!Setup.Create(*this))
	{
		return false;
	}
	const TSharedPtr<FTextureSynthesisSession> Session = LoadSession(*this, Setup);
	if (!Session)
	{
		return false;
	}

	TFuture<FTextureSynthesisResult> NoHead = StartRequest(*Session, 1);
	TestTrue(TEXT("A request without a head fails"), RunUntil([&NoHead] { return NoHead.IsReady(); }) && !NoHead.Get().IsValid()
		&& NoHead.Get().Error.ToString() == TEXT("Texture synthesis has no head to make a texture for: no head mesh is set"));

	Session->SetHeadMesh(MakeHead(1.0f), TEXT("Head"));
	Setup.Control->bHoldRequests = true;
	TFuture<FTextureSynthesisResult> First = StartRequest(*Session, 2);
	TestTrue(TEXT("The first request runs"), RunUntil([&Session] { return Session->IsRequestRunning(); }));
	Session->UpdateHeadMesh(MakeHead(2.0f), TEXT("Head"));
	TFuture<FTextureSynthesisResult> Second = StartRequest(*Session, 3);
	RunRounds();
	TestEqual(TEXT("A head change waits while a request runs"), Setup.Control->Events, TArray<FString>({ TEXT("set 1"), TEXT("start 2") }));
	Setup.Control->CompleteRequests();
	TestTrue(TEXT("The second request runs"), RunUntil([&First, &Session] { return First.IsReady() && Session->IsRequestRunning(); }));
	Setup.Control->CompleteRequests();
	TestTrue(TEXT("The second request completes"), RunUntil([&Second] { return Second.IsReady(); }) && Second.Get().IsValid());
	TestEqual(TEXT("The head change is applied between the requests"), Setup.Control->Events,
		TArray<FString>({ TEXT("set 1"), TEXT("start 2"), TEXT("finish 2"), TEXT("update 2"), TEXT("start 3"), TEXT("finish 3") }));

	// Other options load a new model, which gets the last head before its first request.
	Setup.Control->bHoldRequests = false;
	Setup.Control->Events.Reset();
	FTextureSynthesisSessionTestOptions Options;
	Options.Detail = 2;
	TFuture<FText> Reloaded = Session->StartLoadAsync(Setup.Config.Get(), FConstStructView::Make(Options));
	TestTrue(TEXT("The model loads again"), RunUntil([&Reloaded] { return Reloaded.IsReady(); }) && Reloaded.Get().IsEmpty());
	TFuture<FTextureSynthesisResult> AfterReload = StartRequest(*Session, 4);
	TestTrue(TEXT("A request after the reload completes"), RunUntil([&AfterReload] { return AfterReload.IsReady(); }) && AfterReload.Get().IsValid());
	TestEqual(TEXT("The new model gets the last head first"), Setup.Control->Events, TArray<FString>({ TEXT("set 2"), TEXT("start 4"), TEXT("finish 4") }));
	return true;
}

/**
 * A load that fails: its future gives the reason, the session is not ready, reports no version or model and refuses
 * requests; a failed load of a ready session releases the model it had. A config without model files fails at once.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisSessionFailedLoadTest, "TextureSynthesis.Session.FailedLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisSessionFailedLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::Session;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("A process-wide model override is set, which every session loads; skipping."));
		return true;
	}
	FSessionTestSetup Setup;
	if (!Setup.Create(*this))
	{
		return false;
	}
	const TSharedPtr<FTextureSynthesisSession> Session = LoadSession(*this, Setup);
	if (!Session)
	{
		return false;
	}

	AddExpectedMessage(TEXT("session state Loading -> Failed"), EAutomationExpectedMessageFlags::Contains, 1);
	Setup.Control->bFailLoads = true;
	FTextureSynthesisSessionTestOptions Options;
	Options.Detail = 2;
	TFuture<FText> Failed = Session->StartLoadAsync(Setup.Config.Get(), FConstStructView::Make(Options));
	TestTrue(TEXT("The failed load completes"), RunUntil([&Failed] { return Failed.IsReady(); }));
	TestEqual(TEXT("The failed load gives the reason"), Failed.Get().ToString(),
		FString::Printf(TEXT("The texture synthesis model did not load: %s"), FTextureSynthesisSessionTestControl::LoadError));
	TestFalse(TEXT("A failed load leaves the session not ready"), Session->IsReady());
	TestTrue(TEXT("A failed load releases the model it had"), Session->GetModelVersion().IsEmpty() && !Session->GetModel().IsValid() && Session->GetConfig() == nullptr);
	TFuture<FTextureSynthesisResult> Refused = StartRequest(*Session, 1);
	TestTrue(TEXT("A failed session refuses requests at once"), Refused.IsReady() && Refused.Get().Error.ToString() == TEXT("The texture synthesis model is not loaded"));
	Setup.Control->bFailLoads = false;

	// Options of another struct, and a config that holds no model, fail at once.
	AddExpectedMessage(TEXT("session state Idle -> Failed"), EAutomationExpectedMessageFlags::Contains, 1);
	const FTextureSynthesisSessionTestInputs WrongOptions;
	TFuture<FText> WrongStruct = Session->StartLoadAsync(Setup.Config.Get(), FConstStructView::Make(WrongOptions));
	TestTrue(TEXT("Options of another struct fail at once"), WrongStruct.IsReady() && WrongStruct.Get().ToString().Contains(TEXT("but the model")));
	const TStrongObjectPtr<UTextureSynthesisSessionTestConfig> Empty(NewObject<UTextureSynthesisSessionTestConfig>(GetTransientPackage()));
	const TSharedRef<FTextureSynthesisSession> EmptySession = FTextureSynthesisSession::Create(TEXT("SessionTest"));
	TFuture<FText> NoFiles = EmptySession->StartLoadAsync(Empty.Get(), FConstStructView());
	TestTrue(TEXT("A config without model files fails at once"), NoFiles.IsReady() && NoFiles.Get().ToString().Contains(TEXT("holds no model files")));
	TestFalse(TEXT("A session without model files is not ready"), EmptySession->IsReady());

	// A failed session loads a model again.
	TFuture<FText> Again = Session->StartLoadAsync(Setup.Config.Get(), FConstStructView());
	TestTrue(TEXT("A failed session loads again"), RunUntil([&Again] { return Again.IsReady(); }) && Again.Get().IsEmpty() && Session->IsReady());
	return true;
}

/**
 * The developer override of the process (TextureSynthesis.ModelSource, a loose folder) wins over the config asset, both for
 * the session's load and for the installed model version that UTextureSynthesisConfig::GetInstalledModelVersion reads
 * without a load, so that the two agree; an override that names no folder fails both with the same reason.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisSessionOverrideTest, "TextureSynthesis.Session.ModelSourceOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisSessionOverrideTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::Session;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("A process-wide model override is set; not tested."));
		return true;
	}
	FSessionTestSetup Setup;
	if (!Setup.Create(*this))
	{
		return false;
	}
	FString Error;
	TestEqual(TEXT("Without an override the installed version is the asset's"), Setup.Config->GetInstalledModelVersion(FConstStructView(), Error), FString(TEXT("session-asset-1")));

	const FString Folder = UTextureSynthesisSessionTestConfig::WriteModelFolder(TEXT("Override"), TEXT("override-7"));
	if (!TestFalse(TEXT("The override folder is written"), Folder.IsEmpty()))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Folder, /*bRequireExists*/ false, /*bTree*/ true);
	};
	{
		const FScopedStringConsoleVariable Override(OverrideVariable, Folder);
		TestEqual(TEXT("The installed version reads the override"), Setup.Config->GetInstalledModelVersion(FConstStructView(), Error), FString(TEXT("session-override-7")));
		const TSharedPtr<FTextureSynthesisSession> Session = LoadSession(*this, Setup);
		TestTrue(TEXT("The session loads the override"), Session && Session->GetModelVersion() == TEXT("session-override-7"));

		// An override that names no folder: the load and the installed version fail with the same reason.
		const FString Missing = Folder / TEXT("Missing");
		const FScopedStringConsoleVariable MissingOverride(OverrideVariable, Missing);
		// The session's state line repeats the reason of TS's warning; a line counts for the first expected message it matches.
		AddExpectedMessage(TEXT("session state Ready -> Failed"), EAutomationExpectedMessageFlags::Contains, 1);
		AddExpectedMessage(TEXT("is not a folder"), EAutomationExpectedMessageFlags::Contains, 0);
		FString MissingError;
		const FString MissingVersion = Setup.Config->GetInstalledModelVersion(FConstStructView(), MissingError);
		TestTrue(TEXT("The installed version of a missing override is unknown"), MissingVersion.IsEmpty() && MissingError.Contains(Missing));
		if (Session)
		{
			TFuture<FText> Failed = Session->StartLoadAsync(Setup.Config.Get(), FConstStructView());
			TestTrue(TEXT("A load with a missing override fails at once with the same reason"), Failed.IsReady() && Failed.Get().ToString() == MissingError);
		}
	}
	TestEqual(TEXT("Without the override the installed version is the asset's again"), Setup.Config->GetInstalledModelVersion(FConstStructView(), Error),
		FString(TEXT("session-asset-1")));
	const TSharedPtr<FTextureSynthesisSession> AssetSession = LoadSession(*this, Setup);
	TestTrue(TEXT("Without the override the session loads the asset"), AssetSession && AssetSession->GetModelVersion() == TEXT("session-asset-1"));
	return true;
}

#endif
