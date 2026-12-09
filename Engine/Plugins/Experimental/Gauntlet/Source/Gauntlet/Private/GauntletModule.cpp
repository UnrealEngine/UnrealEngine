// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "GauntletModule.h"
#include "Engine/World.h"
#include "UObject/Package.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "GauntletTestController.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectIterator.h"
#include "Containers/Ticker.h"
#include "GameFramework/GameStateBase.h"
#include "UnrealClient.h"
#if WITH_RPC_REGISTRY
#include "ExternalRpcListenerMessage.h"
#include "HttpModule.h"
#include "HttpManager.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Interfaces/IPluginManager.h"
#include "ModuleDescriptor.h"

namespace GauntletStartupProgress
{
	static const TCHAR* Route = TEXT("startupprogress");
	static const TCHAR* Category = TEXT("StartupProgress");
	static const TCHAR* CompleteEvent = TEXT("EngineInitComplete");
	/** The first post: the listener answers it with the token of this launch, which every later report is signed with */
	static const TCHAR* HelloEvent = TEXT("Hello");
	/** Seconds between posts of one kind: the module-load throttle and the completion re-attempts */
	static constexpr double MinIntervalSecs = 1.0;
	/** Seconds a post may take before it counts as failed */
	static constexpr float PostTimeoutSecs = 5.0f;
	/** Seconds one completion attempt may take, post and interval together */
	static constexpr double AttemptSecs = PostTimeoutSecs + MinIntervalSecs;
	/** Seconds a commandlet, which never ticks a frame, spends on its completion report before it gives up */
	static constexpr double CommandletBudgetSecs = 4 * AttemptSecs;
}
#endif
#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#endif


class FGauntletModuleImpl
	: public FGauntletModule
	, public FGCObject

{
public:
	/** IModuleInterface interface */
	GAUNTLET_API void StartupModule() override;
	GAUNTLET_API void ShutdownModule() override;

	/** GauntletModule interface */
	GAUNTLET_API void	SetGameStateToTestStateMapping(const TMap<UClass*, FName>& Mapping) override;
	GAUNTLET_API void	SetWorldToTestStateMapping(const TMap<FString, FName>& Mapping) override;
	GAUNTLET_API void	BroadcastStateChange(FName NewState) override;
	FName	GetCurrentState() const override { return CurrentState; }
	double	GetTimeInCurrentState() const override { return TimeInCurrentState; }

	FString			GetCurrentMap() const { return CurrentMap; }

	void			SetScreenshotPeriod(float Period) override { ScreenshotPeriod = Period; }

	GAUNTLET_API void			MarkHeartbeatActive(const FString& OptionalStatusMessage = FString()) override;

	GAUNTLET_API UGauntletTestController*	GetTestController(UClass* ControllerClass) override;

protected:

	/**
	* FGCObject interface - add references to our UObject-inherited controllers to prevent
	* them being collected
	*/
	GAUNTLET_API void		AddReferencedObjects(FReferenceCollector& Collector) override;
	FString		GetReferencerName() const override
	{
		return TEXT("FGauntletModuleImpl");
	}

	/** Handler for PostMapChange delegate */
	GAUNTLET_API void		InnerPostMapChange(UWorld* World);

	/** Handler for PreMapChange delegate */
	GAUNTLET_API void		InnerPreMapChange(const FString& MapName);

	/** Tick callback */
	GAUNTLET_API void		InnerTick(const float TimeDelta);

	/** Performs actual initialization */
	GAUNTLET_API void		PerformInitialization();

	/** Loads all controllers based on command line arts */
	GAUNTLET_API void		LoadControllers();

	GAUNTLET_API void		TakeScreenshot();

	/** Prints a heartbeat message to the log */
	GAUNTLET_API void		LogHeartbeat();

#if WITH_RPC_REGISTRY
	/** Startup progress reporting: the game thread posts each step of engine init to the harness listener, so a wedge shows as silence */
	void					InitStartupProgressReporting();
	void					StopStartupProgressReporting();
	FHttpRequestPtr			ReportStartupProgress(const FString& Event, TFunction<void(int32, const FString&)> OnAnswered = nullptr);
	void					RequestStartupToken();
	void					CancelStartupHello();
	/** False once the listener refused the sender; OutToken stays empty until the hello is answered */
	bool					ReadStartupToken(FString& OutToken) const;
	void					OnStartupModuleLoaded(FName ModuleName, EModuleChangeReason Reason);
	void					OnStartupLoadingPhaseComplete(ELoadingPhase::Type Phase, bool bSuccess);
	void					OnStartupPostEngineInit();
	void					OnStartupModulesLoaded();
	void					OnStartupPreLoadMap(const FString& MapName);
	void					OnStartupPostLoadMap(UWorld* World);
	void					OnStartupEngineInitComplete();
	void					OnStartupFrame();
	bool					AdvanceStartupComplete();
#endif

private:

	/** Handle to our tick callback */
	FTSTicker::FDelegateHandle					TickHandle;

	/** Currently active controllers */
	TArray<TObjectPtr<UGauntletTestController>>	Controllers;

	/** True if a state has been set */
	bool							StateSet;

	FName							CurrentState;
	double							TimeInCurrentState;
	FString							CurrentMap;
	TMap<UClass*, FName>			GameStateStateMap;
	TMap<FString, FName>			MapGameStateMap;
	UClass*							CurrentGameStateClass;

	double							LastScreenshotTime;
	float							ScreenshotPeriod;

	/**
	 * Heartbeat Internal Members
	 */

	/** True if the next heartbeat is marked Active rather than Idle */
	bool bHeartbeatActive;
	/** How often to regularly log heartbeat messages, in seconds */
	float HeartbeatPeriod;
	/** Platform time in seconds of the last heartbeat. Used with HeartbeatPeriod. */
	float LastHeartbeatTime;
	/** Optional status message to include with Active heartbeats */
	FString HeartbeatStatus;

#if WITH_RPC_REGISTRY
	/** Listener (host:port) and the sender id from -externalrpclistenaddress / -gauntletstartupid; reporting stays off when either is missing */
	FString StartupListenerAddress;
	FString StartupSenderId;
	/** Signs every report (-gauntletstartupkey); see UnrealStartupProgress.IsSigned */
	FString StartupKey;
	/** Counts the posts, signed into each one, so the listener takes none of them twice */
	int64 StartupSequence;
	/** Platform time of the last progress post; throttles the per-module events */
	double LastStartupProgressTime;
	/** True while a report is being posted, so a module load the post itself triggers cannot re-enter it */
	bool bReportingStartupProgress;
	FDelegateHandle StartupModulesChangedHandle;
	FDelegateHandle StartupLoadingPhaseHandle;
	FDelegateHandle StartupPreLoadMapHandle;
	FDelegateHandle StartupPostLoadMapHandle;
	FDelegateHandle StartupFrameHandle;
	/** GFrameCounter when the frame hook went in; FEngineLoop::Tick bumps it after its OnEndFrame broadcast */
	uint64 StartupHookFrame = 0;

	struct FStartupPost
	{
		double PostedAt;
		FHttpRequestPtr Request;
	};
	/** Progress posts in flight, cancelled past their budget; see FExternalRpcListenerMessage::PostTo */
	TArray<FStartupPost> StartupPosts;
	void					CancelStartupPosts(double OlderThanSecs);

	/** The one post nothing follows: the frame tick repeats it, one request at a time, until the listener took it */
	struct FStartupCompleteState
	{
		FHttpRequestPtr InFlight;
		int32 AttemptIndex = 0;
		bool bDelivered = false;

		void Cancel()
		{
			if (InFlight.IsValid())
			{
				InFlight->CancelRequest();
				InFlight.Reset();
			}
		}
	};
	/** Shared so a completion that lands after module shutdown finds nothing to write to */
	TSharedPtr<FStartupCompleteState> StartupComplete;

	/** The token the listener issued for this launch; written on the HTTP thread by the hello answer, read on the game thread by every post */
	struct FStartupToken
	{
		FCriticalSection Lock;
		FString Value;
		/** Counts the hellos, so a cancelled one's late answer is dropped */
		int32 HelloIndex = 0;
		/** Set by a 404 to the hello: no slot for this sender, so nothing more is posted */
		bool bRefused = false;
	};
	TSharedPtr<FStartupToken> StartupToken;
	FHttpRequestPtr StartupHello;
	double StartupHelloSentAt;
#endif
};


IMPLEMENT_MODULE(FGauntletModuleImpl, Gauntlet)

DEFINE_LOG_CATEGORY(LogGauntlet);

FName FGauntletStates::Initialized = TEXT("Gauntlet_Initialized");


void FGauntletModuleImpl::StartupModule()
{
	StateSet = false;
	CurrentGameStateClass = nullptr;
	TimeInCurrentState = 0;
	LastScreenshotTime = 0.0f;
	ScreenshotPeriod = 0.0f;
	bHeartbeatActive = false;
	HeartbeatPeriod = 0.0f;
	LastHeartbeatTime = 0.f;
	HeartbeatStatus = FString();
#if WITH_RPC_REGISTRY
	LastStartupProgressTime = 0.0;
	bReportingStartupProgress = false;
	StartupSequence = 0;
	StartupHelloSentAt = 0.0;
	StartupComplete = MakeShared<FStartupCompleteState>();
	InitStartupProgressReporting();
#endif

	if (IsRunningGame() || IsRunningDedicatedServer())
	{
		UE_LOGF(LogGauntlet, Display, "Gauntlet Initialized");
		FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FGauntletModuleImpl::PerformInitialization);
	}
#if WITH_EDITOR
	else
	{
		UE::Editor::PIE::OnPreBegin.AddLambda([this](bool bIsSimulating){ this->PerformInitialization(); });
	}
#endif
}

void FGauntletModuleImpl::PerformInitialization()
{
	if (Controllers.Num() == 0)
	{
		FCoreUObjectDelegates::PostLoadMapWithWorld.AddRaw(this, &FGauntletModuleImpl::InnerPostMapChange);
		FCoreUObjectDelegates::PreLoadMap.AddRaw(this, &FGauntletModuleImpl::InnerPreMapChange);

		FParse::Value(FCommandLine::Get(), TEXT("gauntlet.screenshotperiod="), ScreenshotPeriod);
		FParse::Value(FCommandLine::Get(), TEXT("gauntlet.heartbeatperiod="), HeartbeatPeriod);

		LoadControllers();

		float kTickRate = 1.0f;
		FParse::Value(FCommandLine::Get(), TEXT("gauntlet.tickrate="), kTickRate);


		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this, kTickRate](float TimeDelta)
		{
			// ticker passes in frame-delta, not tick delta...
			InnerTick(kTickRate);
			return true;
		}),
		kTickRate);
	}
}

void FGauntletModuleImpl::ShutdownModule()
{
	FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
	FCoreUObjectDelegates::PreLoadMap.RemoveAll(this);
	FCoreUObjectDelegates::PostLoadMapWithWorld.RemoveAll(this);
#if WITH_RPC_REGISTRY
	StopStartupProgressReporting();
	StartupComplete->Cancel();
	CancelStartupPosts(0.0);
	CancelStartupHello();
	FCoreDelegates::OnAllModuleLoadingPhasesComplete.RemoveAll(this);
	FCoreDelegates::OnFEngineLoopInitComplete.RemoveAll(this);
#endif

	if (TickHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickHandle);
		TickHandle.Reset();
	}

	UE_LOGF(LogGauntlet, Log, "Gauntlet Shutdown");

}

#if WITH_RPC_REGISTRY
void FGauntletModuleImpl::InitStartupProgressReporting()
{
	FParse::Value(FCommandLine::Get(), TEXT("externalrpclistenaddress="), StartupListenerAddress);
	FParse::Value(FCommandLine::Get(), TEXT("gauntletstartupid="), StartupSenderId);
	FParse::Value(FCommandLine::Get(), TEXT("gauntletstartupkey="), StartupKey);
	if (StartupListenerAddress.IsEmpty() || StartupSenderId.IsEmpty())
	{
		return;
	}
	StartupToken = MakeShared<FStartupToken>();

	// HTTP goes up before any hook, so the module loads HTTP's own startup triggers cannot post through a half-built module
	FHttpModule::Get();

	StartupModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddRaw(this, &FGauntletModuleImpl::OnStartupModuleLoaded);
	StartupLoadingPhaseHandle = IPluginManager::Get().OnLoadingPhaseComplete().AddRaw(this, &FGauntletModuleImpl::OnStartupLoadingPhaseComplete);
	// The default map loads between the last module event and init complete, so its two steps report as well
	StartupPreLoadMapHandle = FCoreUObjectDelegates::PreLoadMap.AddRaw(this, &FGauntletModuleImpl::OnStartupPreLoadMap);
	StartupPostLoadMapHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddRaw(this, &FGauntletModuleImpl::OnStartupPostLoadMap);
	FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FGauntletModuleImpl::OnStartupPostEngineInit);
	FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddRaw(this, &FGauntletModuleImpl::OnStartupModulesLoaded);
	FCoreDelegates::OnFEngineLoopInitComplete.AddRaw(this, &FGauntletModuleImpl::OnStartupEngineInitComplete);
	RequestStartupToken();
}

void FGauntletModuleImpl::RequestStartupToken()
{
	// One hello per budget, whether the last one is still out or failed at once, until the listener answers
	const bool bBudgetElapsed = FPlatformTime::Seconds() - StartupHelloSentAt > GauntletStartupProgress::AttemptSecs;
	int32 ThisHello;
	{
		FScopeLock TokenLock(&StartupToken->Lock);
		if (!StartupToken->Value.IsEmpty() || StartupToken->bRefused || (StartupToken->HelloIndex > 0 && !bBudgetElapsed))
		{
			return;
		}
		ThisHello = ++StartupToken->HelloIndex;
	}
	CancelStartupHello();
	StartupHelloSentAt = FPlatformTime::Seconds();
	TWeakPtr<FStartupToken> WeakToken = StartupToken;
	StartupHello = ReportStartupProgress(GauntletStartupProgress::HelloEvent, [WeakToken, ThisHello](int32 ResponseCode, const FString& ResponseBody)
	{
		TSharedPtr<FStartupToken> PinnedToken = WeakToken.Pin();
		if (PinnedToken.IsValid())
		{
			FScopeLock TokenLock(&PinnedToken->Lock);
			if (PinnedToken->HelloIndex == ThisHello)
			{
				if (EHttpResponseCodes::IsOk(ResponseCode))
				{
					PinnedToken->Value = ResponseBody;
				}
				else if (ResponseCode == EHttpResponseCodes::NotFound)
				{
					PinnedToken->bRefused = true;
				}
			}
		}
	});
}

void FGauntletModuleImpl::CancelStartupHello()
{
	if (StartupHello.IsValid())
	{
		StartupHello->CancelRequest();
		StartupHello.Reset();
	}
}

void FGauntletModuleImpl::StopStartupProgressReporting()
{
	if (StartupModulesChangedHandle.IsValid())
	{
		FModuleManager::Get().OnModulesChanged().Remove(StartupModulesChangedHandle);
		StartupModulesChangedHandle.Reset();
	}
	if (StartupLoadingPhaseHandle.IsValid())
	{
		IPluginManager::Get().OnLoadingPhaseComplete().Remove(StartupLoadingPhaseHandle);
		StartupLoadingPhaseHandle.Reset();
	}
	if (StartupPreLoadMapHandle.IsValid())
	{
		FCoreUObjectDelegates::PreLoadMap.Remove(StartupPreLoadMapHandle);
		StartupPreLoadMapHandle.Reset();
	}
	if (StartupPostLoadMapHandle.IsValid())
	{
		FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(StartupPostLoadMapHandle);
		StartupPostLoadMapHandle.Reset();
	}
	if (StartupFrameHandle.IsValid())
	{
		FCoreDelegates::OnEndFrame.Remove(StartupFrameHandle);
		StartupFrameHandle.Reset();
	}
}

void FGauntletModuleImpl::CancelStartupPosts(double OlderThanSecs)
{
	// A finished request ignores the cancel, so the list holds at most a budget's worth of posts
	const double Now = FPlatformTime::Seconds();
	for (int32 Index = StartupPosts.Num() - 1; Index >= 0; --Index)
	{
		if (Now - StartupPosts[Index].PostedAt >= OlderThanSecs)
		{
			StartupPosts[Index].Request->CancelRequest();
			StartupPosts.RemoveAt(Index);
		}
	}
}

void FGauntletModuleImpl::OnStartupModuleLoaded(FName ModuleName, EModuleChangeReason Reason)
{
	// One post per second shows the loading loop is moving; the harness reads silence, not names, so the throttle loses nothing.
	// The thread check comes first: the timestamp is the game thread's
	if (IsInGameThread() && Reason == EModuleChangeReason::ModuleLoaded
		&& FPlatformTime::Seconds() - LastStartupProgressTime >= GauntletStartupProgress::MinIntervalSecs)
	{
		ReportStartupProgress(FString::Printf(TEXT("Module %s"), *ModuleName.ToString()));
	}
}

void FGauntletModuleImpl::OnStartupLoadingPhaseComplete(ELoadingPhase::Type Phase, bool bSuccess)
{
	ReportStartupProgress(FString::Printf(TEXT("Phase %s"), ELoadingPhase::ToString(Phase)));
}

void FGauntletModuleImpl::OnStartupPostEngineInit()
{
	ReportStartupProgress(TEXT("PostEngineInit"));
}

void FGauntletModuleImpl::OnStartupModulesLoaded()
{
	ReportStartupProgress(TEXT("ModulesLoaded"));
	// A commandlet never reaches FEngineLoop::Init or a frame, so it ticks HTTP itself until the listener took the report or its budget ran out
	if (IsRunningCommandlet())
	{
		StopStartupProgressReporting();
		const double Deadline = FPlatformTime::Seconds() + GauntletStartupProgress::CommandletBudgetSecs;
		while (!AdvanceStartupComplete() && FPlatformTime::Seconds() < Deadline)
		{
			FHttpModule::Get().GetHttpManager().Tick(0.0f);
			FPlatformProcess::Sleep(0.01f);
		}
		StartupComplete->Cancel();
		CancelStartupPosts(0.0);
		CancelStartupHello();
	}
}

void FGauntletModuleImpl::OnStartupPreLoadMap(const FString& MapName)
{
	ReportStartupProgress(FString::Printf(TEXT("PreLoadMap %s"), *MapName));
}

void FGauntletModuleImpl::OnStartupPostLoadMap(UWorld* World)
{
	ReportStartupProgress(TEXT("PostLoadMap"));
}

void FGauntletModuleImpl::OnStartupEngineInitComplete()
{
	// Later subscribers of this broadcast still run inside FEngineLoop::Init, so this post restarts their silence budget; a completed frame is
	// the proof of a live game thread, since a wedge inside the first tick is a startup hang too
	ReportStartupProgress(TEXT("EngineLoopInitBroadcast"));
	StopStartupProgressReporting();
	StartupHookFrame = GFrameCounter;
	StartupFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FGauntletModuleImpl::OnStartupFrame);
}

void FGauntletModuleImpl::OnStartupFrame()
{
	// The first end broadcast still belongs to the hook's frame: the counter moves after it, as do its later subscribers; the post keeps the
	// silence budget fresh for the second frame
	if (GFrameCounter == StartupHookFrame)
	{
		ReportStartupProgress(TEXT("FirstFrameEnd"));
		return;
	}
	if (AdvanceStartupComplete())
	{
		FCoreDelegates::OnEndFrame.Remove(StartupFrameHandle);
		StartupFrameHandle.Reset();
	}
}

bool FGauntletModuleImpl::ReadStartupToken(FString& OutToken) const
{
	FScopeLock TokenLock(&StartupToken->Lock);
	OutToken = StartupToken->Value;
	return !StartupToken->bRefused;
}

bool FGauntletModuleImpl::AdvanceStartupComplete()
{
	FString Token;
	FStartupCompleteState& State = *StartupComplete;
	// Once the completion landed, or nothing will be taken, the slot is final and any post still out is moot
	if (State.bDelivered || !ReadStartupToken(Token))
	{
		CancelStartupPosts(0.0);
		return true;
	}
	// After the hooks are gone this tick is the only prune of posts past their budget
	CancelStartupPosts(GauntletStartupProgress::PostTimeoutSecs);
	const double SinceLastPost = FPlatformTime::Seconds() - LastStartupProgressTime;
	if (State.InFlight.IsValid())
	{
		if (SinceLastPost <= GauntletStartupProgress::AttemptSecs)
		{
			return false;
		}
		// -NoTimeouts disables the request timer, so an attempt past its budget is cancelled here before the next one
		State.Cancel();
	}
	else if (State.AttemptIndex > 0 && SinceLastPost < GauntletStartupProgress::MinIntervalSecs)
	{
		return false;
	}
	if (Token.IsEmpty())
	{
		RequestStartupToken();
		return false;
	}
	const int32 ThisAttempt = ++State.AttemptIndex;
	TWeakPtr<FStartupCompleteState> WeakState = StartupComplete;
	State.InFlight = ReportStartupProgress(GauntletStartupProgress::CompleteEvent, [WeakState, ThisAttempt](int32 ResponseCode, const FString&)
	{
		TSharedPtr<FStartupCompleteState> PinnedState = WeakState.Pin();
		if (PinnedState.IsValid() && PinnedState->AttemptIndex == ThisAttempt)
		{
			PinnedState->InFlight.Reset();
			// 404 means the listener keeps no slot for this process, so nobody is waiting for the report; it is done as much as a 200
			PinnedState->bDelivered = EHttpResponseCodes::IsOk(ResponseCode) || ResponseCode == EHttpResponseCodes::NotFound;
		}
	});
	return false;
}

FHttpRequestPtr FGauntletModuleImpl::ReportStartupProgress(const FString& Event, TFunction<void(int32, const FString&)> OnAnswered)
{
	// StartupToken is null when reporting never started; the HTTP thread sends, so a wedged game thread stops the stream without blocking here
	if (!StartupToken.IsValid() || !IsInGameThread() || bReportingStartupProgress)
	{
		return nullptr;
	}
	FString Token;
	if (!ReadStartupToken(Token))
	{
		return nullptr;
	}
	// Nothing is taken without the launch token, so until it is known a progress post is spent on asking for it instead
	const bool bHello = Event == GauntletStartupProgress::HelloEvent;
	if (Token.IsEmpty() && !bHello)
	{
		RequestStartupToken();
		return nullptr;
	}
	TGuardValue<bool> ReportGuard(bReportingStartupProgress, true);
	LastStartupProgressTime = FPlatformTime::Seconds();
	// Only the completion is answered on the game thread; it alone runs after the first frame
	const bool bProgressPost = !OnAnswered;

	// Bounded so an unreachable listener never piles up requests or holds the HTTP shutdown flush
	const FString Body = FExternalRpcListenerMessage::BuildBody(StartupSenderId, GauntletStartupProgress::Category, Event, StartupKey, Token,
		++StartupSequence);
	FHttpRequestPtr Request = FExternalRpcListenerMessage::PostTo(StartupListenerAddress, GauntletStartupProgress::Route, Body,
		GauntletStartupProgress::PostTimeoutSecs, MoveTemp(OnAnswered), bProgressPost || bHello);
	if (!Request.IsValid())
	{
		UE_LOGF(LogGauntlet, Verbose, "Startup progress post did not start: %ls", *Event);
	}
	else if (bProgressPost)
	{
		StartupPosts.Add({ LastStartupProgressTime, Request });
		CancelStartupPosts(GauntletStartupProgress::PostTimeoutSecs);
	}
	return Request;
}
#endif // WITH_RPC_REGISTRY

void FGauntletModuleImpl::LoadControllers()
{
	FString ControllerString;

	FParse::Value(FCommandLine::Get(), TEXT("gauntlet="), ControllerString, false);

	if (ControllerString.Len())
	{
		TArray<FString> ControllerNames;

		ControllerString.ParseIntoArrayWS(ControllerNames, TEXT(","));

		TSet<FString> ControllersToCreate;

		for (const FString& Name : ControllerNames)
		{
			UClass* TestClass = nullptr;

			for (TObjectIterator<UClass> It; It; ++It)
			{
				UClass* Class = *It;

				FString FullName = Name;

				// Search for SomethingTestController and ControllerSomethingTest. The last is legacy
				FString PartialName1 = Name + TEXT("Controller");
				FString PartialName2 = FString(TEXT("Controller")) + Name;

				if (Class->IsChildOf<UGauntletTestController>())
				{
					FString ClassName = Class->GetName();
					if (ClassName == FullName || ClassName.EndsWith(PartialName1) || ClassName.EndsWith(PartialName2))
					{
						// Gauntlet has a couple of test classes, so need to differentiate between "GauntletFooTest" and "GameFooTest".
						// that will both be launched via -gauntlet=FooTest
						bool GauntletDefault = ClassName.StartsWith(TEXT("Gauntlet"));

						TestClass = Class;

						// If not gauntlet stop searching
						if (!GauntletDefault)
						{
							break;
						}
					}
				}
			}			

			checkf(TestClass, TEXT("Could not find class for controller %s"), *Name);

			UGauntletTestController* NewController = NewObject<UGauntletTestController>(GetTransientPackage(), TestClass);

			check(NewController);

			UE_LOGF(LogGauntlet, Display, "Added Gauntlet controller %ls", *Name);

			// Important - add the controller first! Some controllers may trigger GC's which would
			// then result in them being collected...
			Controllers.Add(NewController);
		}
	}

	for (auto Controller : Controllers)
	{
		Controller->OnInit();
	}
}


void FGauntletModuleImpl::SetGameStateToTestStateMapping(const TMap<UClass*, FName>& Mapping)
{
	GameStateStateMap  = Mapping;
}

void FGauntletModuleImpl::SetWorldToTestStateMapping(const TMap<FString, FName>& Mapping)
{
	MapGameStateMap = Mapping;
}

void FGauntletModuleImpl::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (auto& Controller : Controllers)
	{
		Collector.AddReferencedObject(Controller);
	}
}

void FGauntletModuleImpl::BroadcastStateChange(FName NewState)
{
	if (NewState == CurrentState && StateSet)
	{
		return;
	}

	for (auto Controller : Controllers)
	{
		Controller->OnStateChange(CurrentState, NewState);
	}

	CurrentState = NewState;
	StateSet = true;
	TimeInCurrentState = 0.0;

	UE_LOGF(LogGauntlet, Display, "Changed state to %ls", *NewState.ToString());
}

void FGauntletModuleImpl::InnerPreMapChange(const FString& MapName)
{
	for (auto Controller : Controllers)
	{
		Controller->OnPreMapChange();
	}
}

void FGauntletModuleImpl::InnerPostMapChange(UWorld* World)
{
	if (!World)
	{
		// Failed to load requested map
		for (auto Controller : Controllers)
		{
			Controller->OnPostMapChange(World);
		}

		return;
	}

	CurrentMap = World->GetMapName();

	for (auto Controller : Controllers)
	{
		Controller->OnPostMapChange(World);
	}

	// process mappings
	if (MapGameStateMap.Contains(CurrentMap))
	{
		BroadcastStateChange(MapGameStateMap[CurrentMap]);
	}
}

// FTickableGameObject interface
void FGauntletModuleImpl::InnerTick(const float TimeDelta)
{
    QUICK_SCOPE_CYCLE_COUNTER(STAT_FGauntletModuleImpl_InnerTick);
	
	UWorld* World = GWorld;

#if WITH_EDITOR
	UEditorEngine* EditorEngine = Cast<UEditorEngine>(GEngine);
	if (GIsEditor && EditorEngine != nullptr && EditorEngine->PlayWorld != nullptr)
	{
		// lets use PlayWorld during PIE/Simulate
		World = EditorEngine->PlayWorld;
	}
#endif

    if (!World)
    {
        return;
    }

    if (AGameStateBase* GameState = World->GetGameState())
	{
		if (GameState->GetClass() != CurrentGameStateClass)
		{
			CurrentGameStateClass = GameState->GetClass();

			FName NextState;

			for (const auto& KP : GameStateStateMap)
			{
				if (CurrentGameStateClass->IsChildOf(KP.Key))
				{
					NextState = KP.Value;

					if (CurrentGameStateClass == KP.Key)
					{
						break;
					}
				}
			}

			if (!NextState.IsNone())
			{
				BroadcastStateChange(NextState);
			}
		}

		if (ScreenshotPeriod > 0.0f && (FPlatformTime::Seconds() - LastScreenshotTime) > ScreenshotPeriod)
		{
			TakeScreenshot();
			LastScreenshotTime = FPlatformTime::Seconds();
		}

		if (HeartbeatPeriod > 0.0f && (FPlatformTime::Seconds() - LastHeartbeatTime) > HeartbeatPeriod)
		{
			LogHeartbeat();
		}
	}

	TimeInCurrentState += TimeDelta;

	for (auto Controller : Controllers)
	{
		Controller->OnTick(TimeDelta);
	}
}

void FGauntletModuleImpl::TakeScreenshot()
{
	FScreenshotRequest::RequestScreenshot(true);
}

void FGauntletModuleImpl::LogHeartbeat()
{
	FString HeartbeatMessage = bHeartbeatActive ? FString("GauntletHeartbeat: Active") : FString("GauntletHeartbeat: Idle");
	UE_LOGF(LogGauntlet, Display, "%ls %ls", *HeartbeatMessage, *HeartbeatStatus);
	bHeartbeatActive = false;
	HeartbeatStatus.Empty();
	LastHeartbeatTime = FPlatformTime::Seconds();
}

void FGauntletModuleImpl::MarkHeartbeatActive(const FString& OptionalStatusMessage /*= FString()*/)
{
	bHeartbeatActive = true;
	// If a status message is given, heartbeat immediately so that the message is printed at the relevant time.
	if (!OptionalStatusMessage.IsEmpty())
	{
		HeartbeatStatus = OptionalStatusMessage;
		LogHeartbeat();
	}
}

UGauntletTestController* FGauntletModuleImpl::GetTestController(UClass* ControllerClass)
{
	for (auto Controller : Controllers)
	{
		if (Controller->IsA(ControllerClass))
		{
			return Controller;
		}
	}

	return nullptr;
}
