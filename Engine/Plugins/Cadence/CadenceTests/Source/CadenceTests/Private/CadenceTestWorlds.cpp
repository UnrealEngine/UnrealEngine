// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceTestWorlds.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

#include "Cadence/CadenceSubsystem.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/InputSettings.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreDelegates.h"
#include "WorldTickDriver.h"

namespace UE::Cadence::Tests
{

FScopedGWorld::FScopedGWorld(UWorld* World)
{
	GWorld = World;
	const FWorldContext* Context = (World && GEngine) ? GEngine->GetWorldContextFromWorld(World) : nullptr;
	UE::SetPlayInEditorID(Context ? Context->PIEInstance : INDEX_NONE);
	GIsPlayInEditorWorld = Context && Context->WorldType == EWorldType::PIE;
}

FScopedCVars::~FScopedCVars()
{
	RestoreAll();
}

void FScopedCVars::SetInt(const TCHAR* Name, int32 Value)
{
	Set(Name, *FString::FromInt(Value));
}

void FScopedCVars::SetString(const TCHAR* Name, const TCHAR* Value)
{
	Set(Name, Value);
}

void FScopedCVars::Set(const TCHAR* Name, const TCHAR* Value)
{
	IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name, /*bTrackFrequentCalls*/ false);
	if (!CVar)
	{
		return;
	}
	const EConsoleVariableFlags SetPriority = GetSetPriority(*CVar);
	if (!Saved.ContainsByPredicate([Name](const FSaved& Entry) { return Entry.Name == Name; }))
	{
		Saved.Add({ Name, CVar->GetString(), static_cast<EConsoleVariableFlags>(static_cast<uint32>(CVar->GetFlags()) & ECVF_SetByMask), SetPriority });
	}
	CVar->Set(Value, SetPriority);
}

EConsoleVariableFlags FScopedCVars::GetSetPriority(const IConsoleVariable& CVar)
{
	// The priority it was last set at, and at least code priority: high enough to override whoever set it, and never higher, so code that
	// sets it at code priority after the restore still can (a console-priority set would pin it for the rest of the session).
	const uint32 Current = static_cast<uint32>(CVar.GetFlags()) & ECVF_SetByMask;
	return static_cast<EConsoleVariableFlags>(FMath::Max(Current, static_cast<uint32>(ECVF_SetByCode)));
}

void FScopedCVars::RestoreAll()
{
	for (int32 Index = Saved.Num() - 1; Index >= 0; --Index)
	{
		const FSaved& Entry = Saved[Index];
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*Entry.Name, /*bTrackFrequentCalls*/ false);
		if (CVar == nullptr)
		{
			continue;
		}
		// Set raised the priority: remove its entry, so the cvar falls back to the value and priority it had and lower-priority
		// settings (project settings, device profiles, scalability) still apply afterwards. Whatever is left wins, including a value set
		// at a higher priority (the console) while it was overridden.
		if (static_cast<uint32>(Entry.SetPriority) > static_cast<uint32>(Entry.Priority))
		{
			CVar->Unset(Entry.SetPriority);
			continue;
		}
		CVar->Set(*Entry.Value, Entry.SetPriority);
	}
	Saved.Reset();
}

const TCHAR* LexToString(ECadenceMode Mode)
{
	switch (Mode)
	{
	case ECadenceMode::FixedTick: return TEXT("FixedTick");
	case ECadenceMode::VariableTick: return TEXT("VariableTick");
	default: return TEXT("Off");
	}
}

void ApplyCadenceCVars(FScopedCVars& CVars, ECadenceMode Mode)
{
	static const TPair<const TCHAR*, int32> FixedTick[] = {
		{ TEXT("cadence.Enable"), 1 }, { TEXT("cadence.FrameModel"), 0 }, { TEXT("cadence.Input.Enable"), 1 },
		{ TEXT("cadence.Input.FilterBySubscription"), 0 }, { TEXT("cadence.StateReplication.Enable"), 1 },
		{ TEXT("cadence.PhysicsResim.DriveFromGameThread"), 1 }, { TEXT("cadence.GTResim.Enable"), 1 },
		{ TEXT("cadence.Resim.MarshalGameThreadWrites"), 1 }, { TEXT("cadence.Resim.AlwaysStepPhysics"), 1 },
	};
	static const TPair<const TCHAR*, int32> VariableTick[] = {
		{ TEXT("cadence.Enable"), 1 }, { TEXT("cadence.FrameModel"), 1 }, { TEXT("cadence.Input.Enable"), 1 },
		{ TEXT("cadence.Input.FilterBySubscription"), 0 }, { TEXT("cadence.StateReplication.Enable"), 1 },
		{ TEXT("cadence.PhysicsResim.DriveFromGameThread"), 0 }, { TEXT("cadence.GTResim.Enable"), 1 },
		{ TEXT("cadence.Resim.MarshalGameThreadWrites"), 0 }, { TEXT("cadence.Resim.AlwaysStepPhysics"), 0 },
		{ TEXT("cadence.VariableFrame.ResimAlways"), 1 },
	};

	TConstArrayView<TPair<const TCHAR*, int32>> ModeCVars;
	switch (Mode)
	{
	case ECadenceMode::FixedTick:
		ModeCVars = FixedTick;
		break;
	case ECadenceMode::VariableTick:
		ModeCVars = VariableTick;
		break;
	case ECadenceMode::Off:
		break;
	}
	for (const TPair<const TCHAR*, int32>& CVar : ModeCVars)
	{
		CVars.SetInt(CVar.Key, CVar.Value);
	}
}

TOptional<TSubclassOf<UPlayerInput>> SwapInCadencePlayerInput()
{
	UClass* CadencePlayerInputClass = LoadClass<UPlayerInput>(nullptr, TEXT("/Script/CadenceInput.CadencePlayerInput"));
	if (!CadencePlayerInputClass)
	{
		return {};
	}
	const TSubclassOf<UPlayerInput> Previous(UInputSettings::GetDefaultPlayerInputClass());
	UInputSettings::SetDefaultPlayerInputClass(CadencePlayerInputClass);
	return Previous;
}

const TCHAR* FFrameTimes::Name(EMode InMode)
{
	switch (InMode)
	{
	case EMode::VariableShared: return TEXT("variable tick shared");
	case EMode::VariableIndependent: return TEXT("variable tick independent");
	case EMode::VariableJitter: return TEXT("variable tick with jitter and loss");
	case EMode::VariableFast: return TEXT("variable tick with a fast client");
	default: return TEXT("fixed tick");
	}
}

void FFrameTimes::Reset(EMode InMode)
{
	Mode = InMode;
	ServerStream.Initialize(1337);
	ClientStream.Initialize(4242);
	ObserverStream.Initialize(7777);
	NetworkStream.Initialize(9001);
}

FFrameTimes::FFrameSet FFrameTimes::NextSet()
{
	FFrameSet Set;
	if (Mode == EMode::Fixed)
	{
		return Set;
	}
	if (Mode == EMode::VariableFast)
	{
		/** The server's frame; the fixture runs the clients through it in frames of their own, drawn as it goes. */
		Set.Server = ServerStream.FRandRange(FastServerMinSeconds, FastServerMaxSeconds);
		Set.Client = FastMinSeconds;
		Set.Observer = FastMinSeconds;
		return Set;
	}
	Set.Server = ServerStream.FRandRange(MinSeconds, MaxSeconds);
	Set.Client = (Mode == EMode::VariableIndependent) ? ClientStream.FRandRange(MinSeconds, MaxSeconds) : Set.Server;
	Set.Observer = (Mode == EMode::VariableIndependent) ? ObserverStream.FRandRange(MinSeconds, MaxSeconds) : Set.Client;
	return Set;
}

TPair<float, float> FFrameTimes::Next()
{
	const FFrameSet Set = NextSet();
	return { Set.Server, Set.Client };
}

FFrameTimes::FNetworkTick FFrameTimes::NextNetwork(uint32 LagFrames)
{
	FNetworkTick Tick;
	Tick.ServerDelayFrames = LagFrames;
	Tick.ClientDelayFrames = LagFrames;
	if (Mode != EMode::VariableJitter || LagFrames == 0)
	{
		return Tick;
	}
	const int32 MinFrames = FMath::Max(1, (static_cast<int32>(LagFrames) + 1) / 2);
	Tick.ServerDelayFrames = static_cast<uint32>(NetworkStream.RandRange(MinFrames, static_cast<int32>(LagFrames)));
	Tick.ClientDelayFrames = static_cast<uint32>(NetworkStream.RandRange(MinFrames, static_cast<int32>(LagFrames)));
	Tick.bServerDrop = NetworkStream.FRand() < DropChance;
	Tick.bClientDrop = NetworkStream.FRand() < DropChance;
	return Tick;
}

void TickFrame(UE::Net::FTestWorlds& TestWorld, UWorld* ServerWorld, UWorld* ClientWorld, uint32 LagFrames, float DeltaSeconds)
{
	TestWorld.SetTickInSeconds(DeltaSeconds);
	FCoreDelegates::OnBeginFrame.Broadcast();
	UE::WorldTickDriver::NotifyEngineFrameBegin();
	TestWorld.TickGlobalSystems([&]()
	{
		{
			FScopedGWorld ServerGWorld(ServerWorld);
#if DO_ENABLE_NET_TEST
			LagFrames > 0 ? TestWorld.TickServerAndDelay(LagFrames) : TestWorld.TickServer();
#else
			TestWorld.TickServer();
#endif
			FTSTicker::GetCoreTicker().Tick(DeltaSeconds);
		}
		if (ClientWorld)
		{
			FScopedGWorld ClientGWorld(ClientWorld);
#if DO_ENABLE_NET_TEST
			LagFrames > 0 ? TestWorld.TickClientsAndDelay(LagFrames) : TestWorld.TickClients();
#else
			TestWorld.TickClients();
#endif
		}
	});
	UE::WorldTickDriver::NotifyEngineFrameEnd();
	FCoreDelegates::OnEndFrame.Broadcast();
	GFrameCounter++;
}

void FFixture::Fail(const TCHAR* What)
{
	if (Test)
	{
		Test->AddError(FString::Printf(TEXT("Fixture setup: %s"), What));
	}
}

bool FFixture::SetUp(FAutomationTestBase& InTest, const FFixtureOptions& Options)
{
	Test = &InTest;
	ClientId = 0;
	ApplyCadenceCVars(CVars, Options.CadenceMode);
	if (Options.bSwapPlayerInput)
	{
		SavedPlayerInputClass = SwapInCadencePlayerInput();
		if (!SavedPlayerInputClass.IsSet())
		{
			Fail(TEXT("/Script/CadenceInput.CadencePlayerInput could not be loaded"));
			return false;
		}
	}

	TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(Options.MapName, Options.GameModeName, EReplicationSystem::Iris);
	TestWorld->SetDescription(InTest.GetTestFullName());
	if (!TestWorld->Server.IsLoaded())
	{
		Fail(*FString::Printf(TEXT("the server world could not load %s"), Options.MapName));
		return false;
	}
	ServerContext = TestWorld->Server.GetTestContext();
	if (Options.OnWorldsCreated)
	{
		Options.OnWorldsCreated(*TestWorld);
	}
	if (!Options.bConnectClient)
	{
		return true;
	}
	return ConnectClient() && (!Options.bConnectObserver || ConnectObserver());
}

bool FFixture::ConnectClient()
{
	int32 NewClientId = INDEX_NONE;
	{
		FScopedGWorld ServerGWorld(TestWorld->Server.GetWorld());
		NewClientId = TestWorld->ConnectNewClient();
	}
	if (NewClientId == INDEX_NONE)
	{
		Fail(TEXT("FTestWorlds::ConnectNewClient() failed to connect a client"));
		return false;
	}
	ClientId = static_cast<uint32>(NewClientId);
	ClientContext = TestWorld->Clients[ClientId].GetTestContext();
	Tick();
	return true;
}

bool FFixture::ConnectObserver()
{
	int32 NewClientId = INDEX_NONE;
	{
		FScopedGWorld ServerGWorld(TestWorld->Server.GetWorld());
		NewClientId = TestWorld->ConnectNewClient();
	}
	if (NewClientId == INDEX_NONE)
	{
		Fail(TEXT("FTestWorlds::ConnectNewClient() failed to connect the observer"));
		return false;
	}
	ObserverId = NewClientId;
	ObserverContext = TestWorld->Clients[ObserverId].GetTestContext();
	Tick();
	return true;
}

void FFixture::Tick(int32 NumTicks)
{
	for (int32 Index = 0; Index < NumTicks; ++Index)
	{
		const FFrameTimes::FFrameSet Times = FrameTimes.NextSet();
		LastFrameSet = Times;
		TickOnce(Times.Server, Times.Client, Times.Observer, FrameTimes.NextNetwork(LagFrames));
	}
}

void FFixture::TickTimes(float ServerSeconds, float ClientSeconds)
{
	FFrameTimes::FNetworkTick Network;
	Network.ServerDelayFrames = LagFrames;
	Network.ClientDelayFrames = LagFrames;
	LastFrameSet = { ServerSeconds, ClientSeconds, ClientSeconds };
	TickOnce(ServerSeconds, ClientSeconds, ClientSeconds, Network);
}

void FFixture::TickClientWorld(const UE::Net::FTestWorldInstance::FContext& Context, int32 Id, float Seconds, const FFrameTimes::FNetworkTick& Network)
{
	if (Context.World == nullptr || Id == INDEX_NONE)
	{
		return;
	}
	FScopedGWorld ClientGWorld(Context.World);
	TestWorld->SetTickInSeconds(Seconds);
	UE::Net::FTestWorlds::FTickParams Params;
#if DO_ENABLE_NET_TEST
	Params.bDropPackets = Network.bClientDrop;
	Params.NumFramesToDelay = Network.bClientDrop ? 0 : Network.ClientDelayFrames;
#endif
	TestWorld->TickClient(Id, Params);
}

void FFixture::TickOnce(float ServerSeconds, float ClientSeconds, float ObserverSeconds, const FFrameTimes::FNetworkTick& Network)
{
	FCoreDelegates::OnBeginFrame.Broadcast();
	UE::WorldTickDriver::NotifyEngineFrameBegin();
	/** Global systems tick once per frame, at the server's frame time. */
	TestWorld->SetTickInSeconds(ServerSeconds);
	TestWorld->TickGlobalSystems([&]()
	{
		{
			FScopedGWorld ServerGWorld(ServerContext.World);
			TestWorld->SetTickInSeconds(ServerSeconds);
#if DO_ENABLE_NET_TEST
			if (Network.bServerDrop)
			{
				TestWorld->TickServerAndDrop();
			}
			else
			{
				Network.ServerDelayFrames > 0 ? TestWorld->TickServerAndDelay(Network.ServerDelayFrames) : TestWorld->TickServer();
			}
#else
			TestWorld->TickServer();
#endif
			FTSTicker::GetCoreTicker().Tick(ServerSeconds);
		}
		if (FrameTimes.Mode == FFrameTimes::EMode::VariableFast)
		{
			/** A fast client runs several frames inside one of the server's: 2 to 5 ms frames until the server's time is spent, the observer likewise from its own stream. */
			for (float Remaining = ServerSeconds; Remaining > 0.0f;)
			{
				const float Dt = FMath::Min(Remaining, FrameTimes.ClientStream.FRandRange(FFrameTimes::FastMinSeconds, FFrameTimes::FastMaxSeconds));
				if (BeforeFastClientFrame)
				{
					BeforeFastClientFrame();
				}
				TickClientWorld(ClientContext, static_cast<int32>(ClientId), Dt, Network);
				/** Each fast frame is its own engine frame: a world ticked twice on one GFrameCounter skips every tick function it already ran. */
				GFrameCounter++;
				Remaining -= Dt;
			}
			for (float Remaining = ServerSeconds; Remaining > 0.0f;)
			{
				const float Dt = FMath::Min(Remaining, FrameTimes.ObserverStream.FRandRange(FFrameTimes::FastMinSeconds, FFrameTimes::FastMaxSeconds));
				TickClientWorld(ObserverContext, ObserverId, Dt, Network);
				GFrameCounter++;
				Remaining -= Dt;
			}
		}
		else
		{
			TickClientWorld(ClientContext, static_cast<int32>(ClientId), ClientSeconds, Network);
			TickClientWorld(ObserverContext, ObserverId, ObserverSeconds, Network);
		}
		TestWorld->SetTickInSeconds(ServerSeconds);
	});
	UE::WorldTickDriver::NotifyEngineFrameEnd();
	FCoreDelegates::OnEndFrame.Broadcast();
	GFrameCounter++;
}

bool FFixture::TickUntil(TFunctionRef<bool()> Predicate, int32 MaxTicks)
{
	for (int32 Index = 0; Index < MaxTicks; ++Index)
	{
		Tick();
		if (Predicate())
		{
			return true;
		}
	}
	return false;
}

bool FFixture::TickUntilEngaged(int32 MaxTicks)
{
	return TickUntil([this]()
	{
		return UCadenceSubsystem::GetActiveFor(ServerContext.World) != nullptr && (ClientContext.World == nullptr || UCadenceSubsystem::GetActiveFor(ClientContext.World) != nullptr)
			&& (ObserverContext.World == nullptr || UCadenceSubsystem::GetActiveFor(ObserverContext.World) != nullptr);
	}, MaxTicks);
}

void FFixture::TearDown()
{
	BeforeFastClientFrame = nullptr;
	if (TestWorld.IsValid() && ServerContext.World)
	{
		Tick();
	}
	TestWorld = nullptr;
	ServerContext = {};
	ClientContext = {};
	ObserverContext = {};
	ClientId = 0;
	ObserverId = INDEX_NONE;
	LagFrames = 0;
	if (SavedPlayerInputClass.IsSet())
	{
		UInputSettings::SetDefaultPlayerInputClass(SavedPlayerInputClass.GetValue());
		SavedPlayerInputClass.Reset();
	}
	CVars.RestoreAll();
	Test = nullptr;
}

FSpecBase::FSpecBase(const FString& InName)
	: FAutomationSpecBase(InName, false)
{
}

void FSpecBase::DefineForEachCadenceMode(TFunction<void()> InnerTests)
{
	DefineForCadenceModes({ ECadenceMode::FixedTick, ECadenceMode::VariableTick }, MoveTemp(InnerTests));
}

void FSpecBase::DefineForCadenceMode(ECadenceMode Mode, TFunction<void()> InnerTests)
{
	DefineForCadenceModes({ Mode }, MoveTemp(InnerTests));
}

void FSpecBase::DefineForCadenceModes(TConstArrayView<ECadenceMode> Modes, TFunction<void()> InnerTests)
{
	TArray<FString> Names;
	for (ECadenceMode Mode : Modes)
	{
		Names.Add(LexToString(Mode));
	}
	Describe(Names, [this, Modes, InnerTests](int32 Iteration)
	{
		const ECadenceMode Mode = Modes[Iteration];
		BeforeEach([this, Mode]()
		{
			CadenceMode = Mode;
			BeforeEachModeTest();
		});
		InnerTests();
	});
}

FFixtureOptions FSpecBase::FixtureOptions() const
{
	FFixtureOptions Options;
	Options.CadenceMode = CadenceMode;
	return Options;
}

FWorldsSpecBase::FWorldsSpecBase(const FString& InName)
	: FSpecBase(InName)
{
}

bool FWorldsSpecBase::SetUpWorlds()
{
	return Fixture.SetUp(*this, FixtureOptions());
}

void FWorldsSpecBase::BeforeEachModeTest()
{
	SetUpWorlds();
}

} // namespace UE::Cadence::Tests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
