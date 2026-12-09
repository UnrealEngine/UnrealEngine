// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Cadence.Tests.TickOffsetBuffer: a connection's tick offset buffer sized by its input slack (cadence.TickOffset.DynamicBuffer). With
// CADENCE_TICKOFFSET_SOAK=1 in the environment also six-minute runs of every frame-time mode: the gate for a change to the sizing or its defaults.

#include "CadenceTestPawn.h"
#include "CadenceTestWorlds.h"

#include "Cadence/CadenceClientManager.h"
#include "Cadence/CadenceInputSubsystem.h"
#include "Cadence/CadenceNetInput.h"
#include "Cadence/CadenceSubsystem.h"
#include "Cadence/CadenceTickOffsetBuffer.h"
#include "Engine/ChildConnection.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tests/NetTestHelpers.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

BEGIN_DEFINE_CADENCE_SPEC(FCadenceTickOffsetBufferSpec, UE::Cadence::Tests::FSpecBase, "Cadence.Tests.TickOffsetBuffer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	/** What a stretch of input did to the buffer and how that input arrived. */
	struct FStretch
	{
		int32 Steps = 0;
		/** The fewest steps the buffer had at any second of the stretch. */
		int32 MinSteps = MAX_int32;
		float Ms = 0.0f;
		uint64 Changes = 0;
		int64 Arrivals = 0;
		double LateShare = 0.0;
	};

	TWeakObjectPtr<ACadenceTestPawn> ServerPawn;
	TWeakObjectPtr<ACadenceTestPawn> OwnerPawn;
	TWeakObjectPtr<APlayerController> ServerPC;
	TWeakObjectPtr<ACadenceClientManager> Manager;
	UEnhancedInputLocalPlayerSubsystem* OwnerInput = nullptr;
	FVector2D Stick = FVector2D::ZeroVector;
	/** While positive, the server sets the owner controller's buffer to this every frame, as a networked physics driver does. */
	float DriverBufferMs = 0.0f;
	float StepSeconds = 0.0f;
	int32 MaxSteps = 0;
	/** The static buffer of the worlds: what the controller holds before anything is sized. */
	float StockBufferMs = 0.0f;
	/** cadence.TickOffset.BufferShrinkSeconds as the worlds run with it. */
	float ShrinkSeconds = 0.0f;
	/** While positive, the fixed tick's worlds run this physics step (cadence.FixedDeltaTime) instead of the fixture's; and the step to put back after the test. */
	float FixedTickStepSeconds = 0.0f;
	TOptional<float> FixedTickStepBefore;
	/** While positive, the variable frame's controller holds this static buffer instead of the ceiling: a project that raised only Cadence's ceiling. */
	float VariableFrameStaticMs = 0.0f;
	/** Six steps at 30 Hz, so every link here has room under it both ways; and what ships. */
	static constexpr int32 RoomyCeilingMs = 200;
	static constexpr int32 ShippedCeilingMs = 90;
	int32 CeilingMs = RoomyCeilingMs;

	bool SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode, int32 DynamicBuffer, int32 InCeilingMs = RoomyCeilingMs);
	void TearDownWorlds();
	/** cadence.FixedDeltaTime with all its digits, and not through the fixture's cvar scope: that puts a float back from six digits, a slightly different step for every later test. */
	void SetFixedTickStep(float Seconds);
	void RestoreFixedTickStep();
	/** After SetUpWorlds: a shrink time of three seconds, for the tests of what the manager does with a sized buffer. Too short to judge the sizing by: it saws. */
	void UseQuickShrink();
	/** Seconds of frames with the stick as it is, counted in the fixed frame time: longer under the modes whose frames are longer. */
	void Run(float Seconds);
	/** Frames with the stick as it is until the server's clock moved Seconds on. */
	void RunServerSeconds(float Seconds);
	/** ServerSeconds of the stick held, or held and released for PulseSeconds in turn. */
	FStretch Measure(float ServerSeconds, float PulseSeconds = 0.0f);
	/** Holds the stick until the buffer is below the ceiling; false, with the error added, when it never gets there. */
	bool RunUntilShrunk();
	/** How far the owner's pawn is from the server's. */
	double PawnError() const;
	/** Two seconds of a held stick; false, with the error added, unless the server then holds the owner's stick, whose newest frame is returned. */
	bool HoldStick(uint64& OutNewestMoveFrame);
	/** One entry of Action's window as the manager's receive path hands it to the server's input subsystem. No frame runs in between, so ReadArrivalSlack is what the manager's next frame would read. */
	void ArriveWindowEntry(const UInputAction* Action, uint64 Frame, bool bActive);
	/** The newest entry of Action's window arrived for Frame. */
	void ArriveWindowHead(const UInputAction* Action, uint64 Frame);
	/** The least slack the owner's input was sampled with since the last call, NoArrivalSlack when there was none. */
	int32 ReadArrivalSlack();
	static constexpr int32 NoArrivalSlack = MAX_int32;
	/** The shipped ceiling and shrink time: the buffer starts at the static buffer, gives back only what the frame model's arrivals do not need, and then stands still. */
	void TestShippedSettings(UE::Cadence::Tests::FFrameTimes::EMode Mode, float PulseSeconds);
	/** Six minutes of the static buffer and then of the sized one on the same frame times, the last three judged. Returns the sized buffer's share of late arrivals in them, negative when the worlds did not come up. */
	double TestSoak(UE::Cadence::Tests::FFrameTimes::EMode Mode, int32 InCeilingMs, float PulseSeconds);
	uint64 Grows() const;
	uint64 Shrinks() const;
	bool IsVariableFrame() const
	{
		return CadenceMode == UE::Cadence::Tests::ECadenceMode::VariableTick;
	}
END_DEFINE_CADENCE_SPEC(FCadenceTickOffsetBufferSpec)

bool FCadenceTickOffsetBufferSpec::SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode, int32 DynamicBuffer, int32 InCeilingMs)
{
	using namespace UE::Cadence::Tests;
	CeilingMs = InCeilingMs;
	ACadenceTestPawn::NextParams = FCadenceTestPawnParams();
	Stick = FVector2D::ZeroVector;
	DriverBufferMs = 0.0f;

	Fixture.LagFrames = 3;
	Fixture.FrameTimes.Reset(Mode);
	FFixtureOptions Options = FixtureOptions();
	Options.GameModeName = TEXT("/Script/CadenceTests.CadenceTestGameMode");
	if (!Fixture.SetUp(*this, Options))
	{
		return false;
	}
	/** After SetUp, so the spec decides and not the fixture pass (CADENCE_TEST_CVARS): off first, the test's value once the worlds are ready. */
	Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), 0);
	Fixture.CVars.SetInt(TEXT("cadence.TickOffset.BufferTime"), CeilingMs);
	if (FixedTickStepSeconds > 0.0f)
	{
		SetFixedTickStep(FixedTickStepSeconds);
	}
	Fixture.CVars.SetInt(TEXT("cadence.Debug.LogTickOffset"), 1);
	if (!Fixture.TickUntilEngaged(300))
	{
		AddError(TEXT("Cadence didn't engage on the server and the owner within 300 ticks"));
		return false;
	}

	const bool bPawns = Fixture.TickUntil([this]()
	{
		APlayerController* PC = Fixture.TestWorld->GetServerPlayerControllerOfClient(Fixture.ClientId);
		ACadenceTestPawn* Server = PC ? Cast<ACadenceTestPawn>(PC->GetPawn()) : nullptr;
		ServerPC = PC;
		ServerPawn = Server;
		OwnerPawn = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, Fixture.ClientId) : nullptr;
		return ServerPawn.IsValid() && OwnerPawn.IsValid() && ServerPawn->IsEnrolled() && OwnerPawn->IsEnrolled();
	}, 300);
	if (!bPawns)
	{
		AddError(TEXT("No enrolled test pawn on the server and the owner within 300 ticks"));
		return false;
	}

	for (TActorIterator<ACadenceClientManager> It(Fixture.ServerContext.World); It; ++It)
	{
		if (It->GetOwner() == ServerPC.Get())
		{
			Manager = *It;
		}
	}
	if (!Manager.IsValid())
	{
		AddError(TEXT("The server has no Cadence client manager for the owner's connection"));
		return false;
	}

	OwnerInput = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(Fixture.ClientContext.World->GetFirstLocalPlayerFromController());
	if (OwnerInput == nullptr)
	{
		AddError(TEXT("The owner has no Enhanced Input local player subsystem"));
		return false;
	}
	/** A client with several frames in a tick holds the stick through each of them, as the other modes hold it through the tick. */
	Fixture.BeforeFastClientFrame = [this]()
	{
		if (OwnerInput != nullptr && !Stick.IsNearlyZero())
		{
			OwnerInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(Stick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		}
	};

	StepSeconds = static_cast<float>(UCadenceSubsystem::GetPhysicsStepSeconds(Fixture.ServerContext.World));
	MaxSteps = FCadenceTickOffsetBuffer::StepsFor(static_cast<float>(CeilingMs), StepSeconds);
	const IConsoleVariable* ShrinkCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.TickOffset.BufferShrinkSeconds"));
	ShrinkSeconds = ShrinkCVar ? ShrinkCVar->GetFloat() : 0.0f;
	if (StepSeconds <= 0.0f || MaxSteps < 2 || ShrinkSeconds <= 0.0f)
	{
		AddError(FString::Printf(TEXT("The server's physics step (%.4f s), the %d ms ceiling (%d steps) or the shrink time (%.1f s) leave nothing to test"), StepSeconds, CeilingMs, MaxSteps, ShrinkSeconds));
		return false;
	}
	Fixture.Tick(30);
	/** The variable frame's static buffer is the controller's own, where the sizing starts from: put at the ceiling, where the fixed tick's is. */
	if (IsVariableFrame())
	{
		ServerPC->SetTickOffsetBufferTimeExternal((VariableFrameStaticMs > 0.0f) ? VariableFrameStaticMs : static_cast<float>(CeilingMs));
	}
	StockBufferMs = ServerPC->GetTickOffsetBufferTime();
	Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), DynamicBuffer);
	Fixture.Tick(2);
	return true;
}

void FCadenceTickOffsetBufferSpec::TearDownWorlds()
{
	OwnerInput = nullptr;
	ServerPawn.Reset();
	OwnerPawn.Reset();
	ServerPC.Reset();
	Manager.Reset();
	Fixture.TearDown();
}

void FCadenceTickOffsetBufferSpec::SetFixedTickStep(float Seconds)
{
	if (IConsoleVariable* StepCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.FixedDeltaTime")))
	{
		if (!FixedTickStepBefore.IsSet())
		{
			FixedTickStepBefore = StepCVar->GetFloat();
		}
		StepCVar->Set(*FString::Printf(TEXT("%.9g"), Seconds), ECVF_SetByCode);
	}
}

void FCadenceTickOffsetBufferSpec::RestoreFixedTickStep()
{
	IConsoleVariable* StepCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("cadence.FixedDeltaTime"));
	if (StepCVar != nullptr && FixedTickStepBefore.IsSet())
	{
		/** Taking the test's set away puts back the value and the priority the cvar had; it is set again only if that left another step. */
		StepCVar->Unset(ECVF_SetByCode);
		if (StepCVar->GetFloat() != FixedTickStepBefore.GetValue())
		{
			StepCVar->Set(*FString::Printf(TEXT("%.9g"), FixedTickStepBefore.GetValue()), ECVF_SetByCode);
		}
	}
	FixedTickStepBefore.Reset();
}

void FCadenceTickOffsetBufferSpec::UseQuickShrink()
{
	ShrinkSeconds = 3.0f;
	Fixture.CVars.SetString(TEXT("cadence.TickOffset.BufferShrinkSeconds"), TEXT("3"));
}

void FCadenceTickOffsetBufferSpec::Run(float Seconds)
{
	const int32 NumFrames = FMath::CeilToInt(Seconds / UE::Cadence::Tests::FFrameTimes::FixedSeconds);
	for (int32 Index = 0; Index < NumFrames; ++Index)
	{
		if (!Stick.IsNearlyZero())
		{
			OwnerInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(Stick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		}
		if (DriverBufferMs > 0.0f && ServerPC.IsValid())
		{
			ServerPC->SetTickOffsetBufferTime(DriverBufferMs);
		}
		Fixture.Tick(1);
	}
}

void FCadenceTickOffsetBufferSpec::RunServerSeconds(float Seconds)
{
	const double End = Fixture.ServerContext.World->GetTimeSeconds() + static_cast<double>(Seconds);
	while (Fixture.ServerContext.World->GetTimeSeconds() < End)
	{
		Run(UE::Cadence::Tests::FFrameTimes::FixedSeconds);
	}
}

FCadenceTickOffsetBufferSpec::FStretch FCadenceTickOffsetBufferSpec::Measure(float ServerSeconds, float PulseSeconds)
{
	const uint64 ChangesBefore = Grows() + Shrinks();
	Manager->ResetTickOffsetSlackStats();
	FStretch Stretch;
	/** A second at a time, or a pulse and its pause, so the fewest steps along the way are seen. */
	const float ChunkSeconds = (PulseSeconds > 0.0f) ? 2.0f * PulseSeconds : 1.0f;
	for (float Done = 0.0f; Done < ServerSeconds; Done += ChunkSeconds)
	{
		Stick = FVector2D(1.0, 0.0);
		RunServerSeconds((PulseSeconds > 0.0f) ? PulseSeconds : ChunkSeconds);
		if (PulseSeconds > 0.0f)
		{
			Stick = FVector2D::ZeroVector;
			RunServerSeconds(PulseSeconds);
		}
		Stretch.MinSteps = FMath::Min(Stretch.MinSteps, Manager->GetTickOffsetBufferSteps());
	}
	const ACadenceClientManager::FSlackStats& Stats = Manager->GetTickOffsetSlackStats();
	Stretch.Steps = Manager->GetTickOffsetBufferSteps();
	Stretch.Ms = Manager->GetTickOffsetBufferTimeMs();
	Stretch.Changes = Grows() + Shrinks() - ChangesBefore;
	Stretch.Arrivals = Stats.Count;
	Stretch.LateShare = (Stats.Count > 0) ? static_cast<double>(Stats.Late) / static_cast<double>(Stats.Count) : 0.0;
	return Stretch;
}

bool FCadenceTickOffsetBufferSpec::RunUntilShrunk()
{
	Stick = FVector2D(1.0, 0.0);
	const int32 MaxSeconds = FMath::CeilToInt(3.0f * ShrinkSeconds) + 5;
	for (int32 Second = 0; Second < MaxSeconds && Manager->GetTickOffsetBufferSteps() >= MaxSteps; ++Second)
	{
		RunServerSeconds(1.0f);
	}
	if (Manager->GetTickOffsetBufferSteps() >= MaxSteps)
	{
		AddError(FString::Printf(TEXT("The buffer never left the ceiling of %d steps in %d s of a held stick"), MaxSteps, MaxSeconds));
		return false;
	}
	return true;
}

double FCadenceTickOffsetBufferSpec::PawnError() const
{
	return FMath::Abs(OwnerPawn->GetActorLocation().X - ServerPawn->GetActorLocation().X);
}

bool FCadenceTickOffsetBufferSpec::HoldStick(uint64& OutNewestMoveFrame)
{
	Stick = FVector2D(1.0, 0.0);
	Run(2.0f);
	const UCadenceInputSubsystem* Input = Fixture.ServerContext.World->GetSubsystem<UCadenceInputSubsystem>();
	const APlayerState* PS = ServerPC->GetPlayerState<APlayerState>();
	if (Input == nullptr || PS == nullptr || Input->ReadNewestEntry(PS->GetPlayerId(), ACadenceTestPawn::GetMoveAction(), OutNewestMoveFrame) == nullptr)
	{
		AddError(TEXT("The server holds no input of the owner after 2 s of a held stick"));
		return false;
	}
	return true;
}

void FCadenceTickOffsetBufferSpec::ArriveWindowEntry(const UInputAction* Action, uint64 Frame, bool bActive)
{
	FCadenceNetInputEntry Entry;
	Entry.Frame = static_cast<uint32>(Frame);
	Entry.ValueType = static_cast<uint8>(EInputActionValueType::Axis2D);
	Entry.Value = bActive ? FVector(1.0, 0.0, 0.0) : FVector::ZeroVector;
	UCadenceInputSubsystem::IngestReplicatedServerInput(ServerPC.Get(), Action, Frame, Entry);
}

void FCadenceTickOffsetBufferSpec::ArriveWindowHead(const UInputAction* Action, uint64 Frame)
{
	UCadenceInputSubsystem* Input = Fixture.ServerContext.World->GetSubsystem<UCadenceInputSubsystem>();
	const APlayerState* PS = ServerPC->GetPlayerState<APlayerState>();
	if (Input != nullptr && PS != nullptr)
	{
		Input->NoteServerInputWindowHead(PS->GetPlayerId(), Action, Frame);
	}
}

int32 FCadenceTickOffsetBufferSpec::ReadArrivalSlack()
{
	UCadenceInputSubsystem* Input = Fixture.ServerContext.World->GetSubsystem<UCadenceInputSubsystem>();
	const APlayerState* PS = ServerPC->GetPlayerState<APlayerState>();
	int32 Steps = 0;
	return (Input != nullptr && PS != nullptr && Input->ConsumeServerInputSlack(PS->GetPlayerId(), Steps)) ? Steps : NoArrivalSlack;
}

void FCadenceTickOffsetBufferSpec::TestShippedSettings(UE::Cadence::Tests::FFrameTimes::EMode Mode, float PulseSeconds)
{
	using namespace UE::Cadence::Tests;
	if (!SetUpWorlds(Mode, 1, ShippedCeilingMs))
	{
		return;
	}
	TestEqual(TEXT("the buffer starts at the static buffer"), Manager->GetTickOffsetBufferSteps(), MaxSteps);

	/** Time for the one step there is to give back, then as long again in which nothing may move. */
	const FStretch First = Measure(2.0f * ShrinkSeconds, PulseSeconds);
	const FStretch Second = Measure(1.5f * ShrinkSeconds, PulseSeconds);
	AddInfo(FString::Printf(TEXT("TICKOFFSETSHIPPED|model=%s|frames=%s|pulse=%.1f|ceiling=%d|steps=%d then %d|ms=%.1f|changes=%llu then %llu|late=%.4f then %.4f|arrivals=%lld then %lld"),
		LexToString(CadenceMode), FFrameTimes::Name(Mode), PulseSeconds, MaxSteps, First.Steps, Second.Steps, Second.Ms, First.Changes, Second.Changes, First.LateShare, Second.LateShare, First.Arrivals, Second.Arrivals));

	/** On steady frames a fixed tick client sends one frame a step and has a step to spare; a variable frame client's later frames of a step need it, and jittered frame times need more than the ceiling. */
	const bool bSteadyFrames = Mode != FFrameTimes::EMode::VariableIndependent;
	const int32 ExpectedSteps = (Mode == FFrameTimes::EMode::Fixed && !IsVariableFrame()) ? MaxSteps - 1 : MaxSteps;
	TestEqual(TEXT("the buffer gave back the step this frame model has to spare, and no more"), Second.Steps, ExpectedSteps);
	TestEqual(TEXT("and then stood still"), Second.Changes, static_cast<uint64>(0));
	TestTrue(FString::Printf(TEXT("input arrived for the buffer to judge (%lld arrivals)"), Second.Arrivals), Second.Arrivals > 0);
	if (bSteadyFrames)
	{
		TestTrue(FString::Printf(TEXT("the input arrives in time, the idle frames of a resumed stick included (%.4f late)"), Second.LateShare), Second.LateShare <= 0.005);
	}
	TestEqual(TEXT("the steps are the milliseconds rounded up, as the handshake rounds them"), Second.Steps, FCadenceTickOffsetBuffer::StepsFor(Second.Ms, StepSeconds));
	if (IsVariableFrame())
	{
		TestEqual(TEXT("the controller's buffer is the sized one for the stock handshake"), ServerPC->GetTickOffsetBufferTime(), Manager->GetTickOffsetBufferTimeMs());
	}
	else
	{
		TestEqual(TEXT("the fixed tick writes nothing to the controller"), ServerPC->GetTickOffsetBufferTime(), StockBufferMs);
	}

	Stick = FVector2D::ZeroVector;
	RunServerSeconds(1.5f);
	TestTrue(FString::Printf(TEXT("the owner rests where the server stopped (%.2f cm)"), PawnError()), PawnError() < 3.0);
}

double FCadenceTickOffsetBufferSpec::TestSoak(UE::Cadence::Tests::FFrameTimes::EMode Mode, int32 InCeilingMs, float PulseSeconds)
{
	using namespace UE::Cadence::Tests;
	struct FSoak
	{
		FString Minutes;
		uint64 Changes = 0;
		double LateShare = 0.0;
	};
	/** Six minutes, of which the last three are judged: by then the buffer is where the link needs it. */
	auto Soak = [this, Mode, InCeilingMs, PulseSeconds](int32 DynamicBuffer) -> TOptional<FSoak>
	{
		if (!SetUpWorlds(Mode, DynamicBuffer, InCeilingMs))
		{
			return TOptional<FSoak>();
		}
		FSoak Result;
		int64 Arrivals = 0;
		double Late = 0.0;
		for (int32 Minute = 0; Minute < 6; ++Minute)
		{
			const FStretch Stretch = Measure(60.0f, PulseSeconds);
			Result.Minutes += FString::Printf(TEXT("|m%d steps=%d changes=%llu late=%.4f"), Minute, Stretch.Steps, Stretch.Changes, Stretch.LateShare);
			if (Minute >= 3)
			{
				Result.Changes += Stretch.Changes;
				Arrivals += Stretch.Arrivals;
				Late += Stretch.LateShare * static_cast<double>(Stretch.Arrivals);
			}
		}
		Result.LateShare = (Arrivals > 0) ? Late / static_cast<double>(Arrivals) : 0.0;
		return Result;
	};

	/** The static buffer first, over the same minutes of the same frame times: a link's need drifts, so only the same stretch compares. */
	const TOptional<FSoak> Unsized = Soak(0);
	if (!Unsized.IsSet())
	{
		return -1.0;
	}
	TearDownWorlds();
	const TOptional<FSoak> Sized = Soak(1);
	if (!Sized.IsSet())
	{
		return -1.0;
	}
	Stick = FVector2D::ZeroVector;
	RunServerSeconds(2.0f);
	AddInfo(FString::Printf(TEXT("TICKOFFSETSOAK|model=%s|frames=%s|pulse=%.1f|ceiling=%d steps|stepMs=%.2f|shrinkSeconds=%.0f%s|last three minutes changes=%llu late=%.4f, static late=%.4f|rest=%.2f"),
		LexToString(CadenceMode), FFrameTimes::Name(Mode), PulseSeconds, MaxSteps, StepSeconds * 1000.0f, ShrinkSeconds, *Sized->Minutes, Sized->Changes, Sized->LateShare, Unsized->LateShare, PawnError()));

	/** Independent frame times let the two clocks wander, so what that link needs moves between steps and the buffer follows it; on every other link it settles. */
	const uint64 MaxChanges = (Mode == FFrameTimes::EMode::VariableIndependent) ? 6 : 2;
	TestTrue(FString::Printf(TEXT("the buffer does not saw: %llu changes in the last three minutes, of %llu at most"), Sized->Changes, MaxChanges), Sized->Changes <= MaxChanges);
	TestTrue(FString::Printf(TEXT("its input is no later than under the static buffer: %.4f late against %.4f"), Sized->LateShare, Unsized->LateShare), Sized->LateShare <= Unsized->LateShare + 0.01);
	TestTrue(FString::Printf(TEXT("never past the ceiling (%d of %d steps)"), Manager->GetTickOffsetBufferSteps(), MaxSteps), Manager->GetTickOffsetBufferSteps() <= MaxSteps);
	return Sized->LateShare;
}

uint64 FCadenceTickOffsetBufferSpec::Grows() const
{
	const UCadenceInputSubsystem* Input = Fixture.ServerContext.World->GetSubsystem<UCadenceInputSubsystem>();
	return Input ? Input->NetStats.TickOffsetBufferGrows : 0;
}

uint64 FCadenceTickOffsetBufferSpec::Shrinks() const
{
	const UCadenceInputSubsystem* Input = Fixture.ServerContext.World->GetSubsystem<UCadenceInputSubsystem>();
	return Input ? Input->NetStats.TickOffsetBufferShrinks : 0;
}

void FCadenceTickOffsetBufferSpec::Define()
{
	using namespace UE::Cadence::Tests;

	AfterEach([this]()
	{
		TearDownWorlds();
		RestoreFixedTickStep();
		FixedTickStepSeconds = 0.0f;
		VariableFrameStaticMs = 0.0f;
	});

	DefineForEachCadenceMode([this]()
	{
		for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent })
		{
			const FString Suffix = FString::Printf(TEXT(" (%s)"), Mode == FFrameTimes::EMode::Fixed ? TEXT("Fixed") : TEXT("VariableIndependent"));

			It(*(TEXT("off, the static buffer stands and nothing is written") + Suffix), [this, Mode]()
			{
				if (!SetUpWorlds(Mode, 0))
				{
					return;
				}
				Stick = FVector2D(1.0, 0.0);
				Run(5.0f);
				TestEqual(TEXT("the manager sizes nothing"), Manager->GetTickOffsetBufferSteps(), static_cast<int32>(INDEX_NONE));
				TestEqual(TEXT("the controller keeps its static buffer"), ServerPC->GetTickOffsetBufferTime(), StockBufferMs);
				TestEqual(TEXT("no grow or shrink was counted"), Grows() + Shrinks(), static_cast<uint64>(0));
			});

			It(*(TEXT("the static buffer is the lead input arrives with: every step of buffer is a step of slack, under both frame models") + Suffix), [this, Mode]()
			{
				struct FLead
				{
					double MeanSlack = 0.0;
					int32 MinSlack = 0;
					int32 MaxSlack = 0;
					double LateShare = 0.0;
					double SamplesPerStep = 0.0;
				};
				/** The slack of a held stick's arrivals with the buffer at BufferMs, after the dilation settled on it. */
				auto LeadAt = [this, Mode](int32 BufferMs) -> TOptional<FLead>
				{
					if (!SetUpWorlds(Mode, 0))
					{
						return TOptional<FLead>();
					}
					/** The fixed tick's handshake reads the cvar; the variable frame's is the controller's own, which reads the controller's buffer. */
					Fixture.CVars.SetInt(TEXT("cadence.TickOffset.BufferTime"), BufferMs);
					if (IsVariableFrame())
					{
						ServerPC->SetTickOffsetBufferTimeExternal(static_cast<float>(BufferMs));
					}
					Stick = FVector2D(1.0, 0.0);
					Run(10.0f);
					Manager->ResetTickOffsetSlackStats();
					const double SecondsBefore = Fixture.ServerContext.World->GetTimeSeconds();
					Run(8.0f);
					const ACadenceClientManager::FSlackStats& Stats = Manager->GetTickOffsetSlackStats();
					const double Steps = (Fixture.ServerContext.World->GetTimeSeconds() - SecondsBefore) / static_cast<double>(StepSeconds);
					if (Stats.Count == 0 || Steps <= 0.0)
					{
						AddError(TEXT("No input arrival was sampled in 8 s of a held stick"));
						return TOptional<FLead>();
					}
					FLead Lead;
					Lead.MeanSlack = static_cast<double>(Stats.Sum) / static_cast<double>(Stats.Count);
					Lead.MinSlack = Stats.Min;
					Lead.MaxSlack = Stats.Max;
					Lead.LateShare = static_cast<double>(Stats.Late) / static_cast<double>(Stats.Count);
					Lead.SamplesPerStep = static_cast<double>(Stats.Count) / Steps;
					return Lead;
				};
				const TOptional<FLead> Small = LeadAt(66);
				if (!Small.IsSet())
				{
					return;
				}
				const float Step = StepSeconds;
				TearDownWorlds();
				const TOptional<FLead> Large = LeadAt(200);
				if (!Large.IsSet())
				{
					return;
				}
				const int32 StepsSmall = FCadenceTickOffsetBuffer::StepsFor(66.0f, Step);
				const int32 StepsLarge = FCadenceTickOffsetBuffer::StepsFor(200.0f, Step);
				AddInfo(FString::Printf(TEXT("TICKOFFSETLEAD|model=%s|frames=%s|stepMs=%.2f|buffer66=%d steps mean=%.2f min=%d max=%d late=%.3f perStep=%.2f|buffer200=%d steps mean=%.2f min=%d max=%d late=%.3f perStep=%.2f|consumed66=%.2f|consumed200=%.2f"),
					LexToString(CadenceMode), FFrameTimes::Name(Mode), Step * 1000.0f, StepsSmall, Small->MeanSlack, Small->MinSlack, Small->MaxSlack, Small->LateShare, Small->SamplesPerStep,
					StepsLarge, Large->MeanSlack, Large->MinSlack, Large->MaxSlack, Large->LateShare, Large->SamplesPerStep, StepsSmall - Small->MeanSlack, StepsLarge - Large->MeanSlack));
				TestTrue(FString::Printf(TEXT("the buffer steps apart (%d) are the slack apart (%.2f)"), StepsLarge - StepsSmall, Large->MeanSlack - Small->MeanSlack), FMath::Abs((Large->MeanSlack - Small->MeanSlack) - static_cast<double>(StepsLarge - StepsSmall)) <= 1.0);
				/** Slack 0 is an entry for the next frame to apply, so a buffer of N steps shows as N - 1 at best; the rest is what the pipeline spends. */
				TestTrue(FString::Printf(TEXT("the pipeline spends under three steps of the buffer (%.2f at 200 ms)"), StepsLarge - Large->MeanSlack), StepsLarge - Large->MeanSlack <= 3.0);
				/** The fixed tick sends one frame a step. The variable frame sends one a client frame, two a step at these frame times, and the later one has less slack: each must be a sample. */
				if (Mode == FFrameTimes::EMode::Fixed)
				{
					const double ExpectedPerStep = IsVariableFrame() ? 2.0 : 1.0;
					TestTrue(FString::Printf(TEXT("every client frame's arrival is a slack sample, and nothing else is (%.2f a step of %.0f)"), Large->SamplesPerStep, ExpectedPerStep), FMath::Abs(Large->SamplesPerStep - ExpectedPerStep) <= 0.15);
				}
			});

			It(*(TEXT("at the shipped settings a held stick gives back only the step the frame model has to spare, and the buffer then stands still") + Suffix), [this, Mode]()
			{
				TestShippedSettings(Mode, 0.0f);
			});

			It(*(TEXT("at the shipped settings a stick held and released in turn does the same: the idle frames a resumed stick sends are not late input") + Suffix), [this, Mode]()
			{
				TestShippedSettings(Mode, 0.5f);
			});
		}

		It(TEXT("each action's window is sampled on its own: the frames another action reached do not hide a first arrival"), [this]()
		{
			uint64 NewestMoveFrame = 0;
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 0) || !HoldStick(NewestMoveFrame))
			{
				return;
			}
			const UInputAction* Move = ACadenceTestPawn::GetMoveAction();
			const TStrongObjectPtr<UInputAction> Other(NewObject<UInputAction>(GetTransientPackage()));

			/** Past every frame the owner's own stick reached. */
			const uint64 Frame = NewestMoveFrame + 10;
			ReadArrivalSlack();
			ArriveWindowEntry(Move, Frame, true);
			const int32 MoveSlack = ReadArrivalSlack();
			if (!TestNotEqual(TEXT("a frame's first arrival is a sample"), MoveSlack, NoArrivalSlack))
			{
				return;
			}
			ArriveWindowEntry(Other.Get(), Frame - 2, true);
			TestEqual(TEXT("another action's first arrival for an older frame is a sample of its own"), ReadArrivalSlack(), MoveSlack - 2);
			ArriveWindowEntry(Other.Get(), Frame - 2, true);
			TestEqual(TEXT("its re-send is not"), ReadArrivalSlack(), NoArrivalSlack);
			ArriveWindowEntry(Other.Get(), Frame - 1, false);
			TestEqual(TEXT("an idle entry's first arrival is not"), ReadArrivalSlack(), NoArrivalSlack);
			ArriveWindowHead(Other.Get(), Frame - 1);
			TestEqual(TEXT("the newest entry of its window is, idle or not"), ReadArrivalSlack(), MoveSlack - 1);
			ArriveWindowHead(Other.Get(), Frame - 2);
			TestEqual(TEXT("the newest entry of an older window is not"), ReadArrivalSlack(), NoArrivalSlack);
			ArriveWindowEntry(Move, Frame + 4, true);
			ArriveWindowEntry(Other.Get(), Frame + 2, true);
			TestEqual(TEXT("the least slack of the actions is the connection's"), ReadArrivalSlack(), MoveSlack + 2);
		});

		It(TEXT("a client cannot grow a slack stream for every action it can name: the streams are capped as the input rings are"), [this]()
		{
			uint64 NewestMoveFrame = 0;
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 0) || !HoldStick(NewestMoveFrame))
			{
				return;
			}
			const UInputAction* Move = ACadenceTestPawn::GetMoveAction();
			const uint64 Frame = NewestMoveFrame + 10;
			ReadArrivalSlack();
			ArriveWindowEntry(Move, Frame, true);
			const int32 MoveSlack = ReadArrivalSlack();
			if (!TestNotEqual(TEXT("a frame's first arrival is a sample"), MoveSlack, NoArrivalSlack))
			{
				return;
			}

			/** Entries for the newest frame the server applied the owner's input at are late and, with no edge in them, leave no ring: only the cap on the streams themselves bounds them. */
			const uint64 AppliedFrame = static_cast<uint64>(static_cast<int64>(Frame) - 1 - static_cast<int64>(MoveSlack));
			TArray<TStrongObjectPtr<UInputAction>> Actions;
			int32 NumSampled = 0;
			int32 LastSampled = INDEX_NONE;
			for (int32 Index = 0; Index < UE::Cadence::MaxInputActionsPerSource + 4; ++Index)
			{
				Actions.Emplace(NewObject<UInputAction>(GetTransientPackage()));
				ArriveWindowEntry(Actions.Last().Get(), AppliedFrame, true);
				if (ReadArrivalSlack() != NoArrivalSlack)
				{
					++NumSampled;
					LastSampled = Index;
				}
			}
			TestTrue(FString::Printf(TEXT("the first of the actions each got a stream (%d sampled, the last of them action %d)"), NumSampled, LastSampled), NumSampled > 0 && LastSampled == NumSampled - 1);
			TestTrue(FString::Printf(TEXT("with the stick's stream they stay within the cap of %d (%d sampled)"), UE::Cadence::MaxInputActionsPerSource, NumSampled), NumSampled < UE::Cadence::MaxInputActionsPerSource);
			ArriveWindowEntry(Move, Frame + 1, true);
			TestEqual(TEXT("an action that has its stream is still sampled"), ReadArrivalSlack(), MoveSlack + 1);
		});

		It(TEXT("an action the input ring cap refuses gets no slack stream"), [this]()
		{
			uint64 NewestMoveFrame = 0;
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 0) || !HoldStick(NewestMoveFrame))
			{
				return;
			}
			UCadenceInputSubsystem* Input = Fixture.ServerContext.World->GetSubsystem<UCadenceInputSubsystem>();
			const int32 PlayerId = ServerPC->GetPlayerState<APlayerState>()->GetPlayerId();
			const UInputAction* Move = ACadenceTestPawn::GetMoveAction();
			const uint64 Frame = NewestMoveFrame + 10;
			ReadArrivalSlack();
			ArriveWindowEntry(Move, Frame, true);
			const int32 MoveSlack = ReadArrivalSlack();
			if (!TestNotEqual(TEXT("a frame's first arrival is a sample"), MoveSlack, NoArrivalSlack))
			{
				return;
			}

			/** A late entry with no edge in it leaves a stream and no ring: this action has its stream before the rings fill up. */
			const uint64 AppliedFrame = static_cast<uint64>(static_cast<int64>(Frame) - 1 - static_cast<int64>(MoveSlack));
			const TStrongObjectPtr<UInputAction> Early(NewObject<UInputAction>(GetTransientPackage()));
			ArriveWindowEntry(Early.Get(), AppliedFrame, true);
			TestEqual(TEXT("while there is room an action's late entry is a sample"), ReadArrivalSlack(), -1);

			/** Rings with no window, as input that reaches the server another way leaves them: the source's rings are full while it has few streams. */
			AddExpectedMessagePlain(TEXT("Input ring refused"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			TArray<TStrongObjectPtr<UInputAction>> Actions;
			for (int32 Index = 0; Index < UE::Cadence::MaxInputActionsPerSource; ++Index)
			{
				Actions.Emplace(NewObject<UInputAction>(GetTransientPackage()));
				Input->IngestEntry(PlayerId, Frame, Actions.Last().Get(), FCadenceInputEntry());
			}

			const TStrongObjectPtr<UInputAction> Refused(NewObject<UInputAction>(GetTransientPackage()));
			ArriveWindowEntry(Refused.Get(), Frame, true);
			TestEqual(TEXT("an action with no ring left for it is not sampled"), ReadArrivalSlack(), NoArrivalSlack);
			ArriveWindowHead(Early.Get(), AppliedFrame);
			TestEqual(TEXT("nor is the newest entry of the window of one that had its stream before the rings were full"), ReadArrivalSlack(), NoArrivalSlack);
			ArriveWindowEntry(Early.Get(), Frame, true);
			TestEqual(TEXT("nor a new frame of that window"), ReadArrivalSlack(), NoArrivalSlack);
			ArriveWindowEntry(Move, Frame + 1, true);
			TestEqual(TEXT("an action that has its ring is"), ReadArrivalSlack(), MoveSlack + 1);
		});

		/** What the manager does with a sized buffer: a short shrink time gets one sized at once. */
		for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent })
		{
			const FString Suffix = FString::Printf(TEXT(" (%s)"), Mode == FFrameTimes::EMode::Fixed ? TEXT("Fixed") : TEXT("VariableIndependent"));

			It(*(TEXT("an idle player holds the buffer where it is") + Suffix), [this, Mode]()
			{
				if (!SetUpWorlds(Mode, 1))
				{
					return;
				}
				UseQuickShrink();
				if (!RunUntilShrunk())
				{
					return;
				}
				/** The release and its re-sends still arrive for a moment; past them nothing does. */
				Stick = FVector2D::ZeroVector;
				RunServerSeconds(2.0f);
				const int32 Before = Manager->GetTickOffsetBufferSteps();
				const float BeforeMs = Manager->GetTickOffsetBufferTimeMs();
				const uint64 ChangesBefore = Grows() + Shrinks();
				RunServerSeconds(5.0f * ShrinkSeconds);
				TestEqual(TEXT("five shrink times without input change no step"), Manager->GetTickOffsetBufferSteps(), Before);
				TestEqual(TEXT("nor a millisecond"), Manager->GetTickOffsetBufferTimeMs(), BeforeMs);
				TestEqual(TEXT("no grow or shrink was counted"), Grows() + Shrinks(), ChangesBefore);
			});

			It(*(TEXT("turned off again, the controller has the static buffer back") + Suffix), [this, Mode]()
			{
				if (!SetUpWorlds(Mode, 1))
				{
					return;
				}
				UseQuickShrink();
				if (!RunUntilShrunk())
				{
					return;
				}
				if (IsVariableFrame())
				{
					TestTrue(FString::Printf(TEXT("the controller held the sized buffer (%.1f ms of %.1f)"), ServerPC->GetTickOffsetBufferTime(), StockBufferMs), ServerPC->GetTickOffsetBufferTime() < StockBufferMs);
				}
				Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), 0);
				RunServerSeconds(0.2f);
				TestEqual(TEXT("the manager sizes nothing"), Manager->GetTickOffsetBufferSteps(), static_cast<int32>(INDEX_NONE));
				TestEqual(TEXT("the controller holds the buffer it had before the sizing"), ServerPC->GetTickOffsetBufferTime(), StockBufferMs);
				TestEqual(TEXT("the manager counts no driver"), Manager->HasTickOffsetBufferDriver(), false);
			});

			It(*(TEXT("when Cadence stops, the controller has the static buffer back and not the sized one") + Suffix), [this, Mode]()
			{
				if (!SetUpWorlds(Mode, 1))
				{
					return;
				}
				UseQuickShrink();
				if (!RunUntilShrunk())
				{
					return;
				}
				/** Cadence disengages and destroys its managers at once, as the predicts circuit breaker does: nothing sizes the buffer after that. */
				AddExpectedMessagePlain(TEXT("this client has cadence.Enable 0"), ELogVerbosity::All, EAutomationExpectedMessageFlags::Contains, -1);
				/** The client's calls to the manager that were in flight when the server destroyed it. */
				for (const TCHAR* InFlightCall : { TEXT("Rejected RPC"), TEXT("Skipping RPC due missing object"), TEXT("Object resolution FAILED"), TEXT("ResolveFunctionAndObject") })
				{
					AddExpectedMessagePlain(InFlightCall, ELogVerbosity::All, EAutomationExpectedMessageFlags::Contains, -1);
				}
				Fixture.CVars.SetInt(TEXT("cadence.Enable"), 0);
				RunServerSeconds(0.5f);
				TestFalse(TEXT("the connection's manager is gone"), Manager.IsValid());
				TestEqual(TEXT("the controller holds the buffer it had before the sizing"), ServerPC->GetTickOffsetBufferTime(), StockBufferMs);
			});
		}

		It(TEXT("input that starts landing late grows the buffer, never past the ceiling, and the buffer comes back when the link has settled"), [this]()
		{
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 1))
			{
				return;
			}
			UseQuickShrink();
			/** Down to what the link needs, so the slower link has no slack left to hide in. */
			const int32 Before = Measure(10.0f * ShrinkSeconds).Steps;
			const uint64 GrowsBefore = Grows();
			/** Four frames slower each way: the entries the owner stamps for the old delay land two steps after their frames ran. */
			Fixture.LagFrames = 7;
			RunServerSeconds(2.0f);
			const int32 After = Manager->GetTickOffsetBufferSteps();
			TestTrue(FString::Printf(TEXT("the buffer grew within two seconds (%d -> %d steps)"), Before, After), After > Before && Grows() > GrowsBefore);
			TestTrue(FString::Printf(TEXT("never past the ceiling (%d of %d)"), After, MaxSteps), After <= MaxSteps);
			/** The tick offset takes the client to the new delay, so the link needs what it needed before. */
			const int32 Settled = Measure(15.0f * ShrinkSeconds).MinSteps;
			TestTrue(FString::Printf(TEXT("the buffer came back to where it was when the link had settled (%d before, %d after the lateness, %d at its fewest since)"), Before, After, Settled), Settled <= Before);
			TestTrue(FString::Printf(TEXT("the server holds the stick (%.2f)"), ServerPawn->HeldInput.X), FMath::IsNearlyEqual(ServerPawn->HeldInput.X, 1.0, 0.01));
		});

		It(TEXT("a networked physics driver's buffer wins while it writes, and the sizing continues from it when it stops"), [this]()
		{
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 1))
			{
				return;
			}
			UseQuickShrink();
			if (!RunUntilShrunk())
			{
				return;
			}
			/** A buffer this link has slack under, so what the sizing does after the driver is its own continuation and not a correction. */
			const float DriverMs = 120.0f;
			const uint64 ChangesBefore = Grows() + Shrinks();
			DriverBufferMs = DriverMs;
			RunServerSeconds(2.0f);
			const int32 DriverSteps = FCadenceTickOffsetBuffer::StepsFor(DriverMs, StepSeconds);
			TestTrue(TEXT("the manager sees the driver"), Manager->HasTickOffsetBufferDriver());
			TestEqual(TEXT("the connection's buffer is the driver's"), Manager->GetTickOffsetBufferSteps(), DriverSteps);
			TestEqual(TEXT("to the millisecond"), Manager->GetTickOffsetBufferTimeMs(), DriverMs);
			TestEqual(TEXT("Cadence wrote nothing over the driver's value"), ServerPC->GetTickOffsetBufferTime(), DriverMs);
			TestEqual(TEXT("following the driver counts no grow or shrink"), Grows() + Shrinks(), ChangesBefore);

			/** The driver stops; past the grace of a second Cadence sizes again, from the driver's value. */
			DriverBufferMs = 0.0f;
			RunServerSeconds(0.5f);
			TestTrue(TEXT("inside the grace the driver still wins"), Manager->HasTickOffsetBufferDriver());
			TestEqual(TEXT("and its value stands"), ServerPC->GetTickOffsetBufferTime(), DriverMs);
			RunServerSeconds(1.0f);
			TestFalse(TEXT("past the grace the driver is gone"), Manager->HasTickOffsetBufferDriver());
			TestEqual(TEXT("the sizing continues in the driver's step"), Manager->GetTickOffsetBufferSteps(), DriverSteps);
			TestTrue(FString::Printf(TEXT("coming down from its milliseconds (%.2f of %.2f)"), Manager->GetTickOffsetBufferTimeMs(), DriverMs), Manager->GetTickOffsetBufferTimeMs() < DriverMs);
			if (IsVariableFrame())
			{
				TestEqual(TEXT("the controller's buffer is Cadence's again"), ServerPC->GetTickOffsetBufferTime(), Manager->GetTickOffsetBufferTimeMs());
			}
		});

		It(TEXT("the buffer never comes down below cadence.TickOffset.BufferMinTime"), [this]()
		{
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 1))
			{
				return;
			}
			UseQuickShrink();
			/** Above what either frame model needs on this link, so the floor is what stops the buffer. */
			const float FloorMs = 120.0f;
			Fixture.CVars.SetString(TEXT("cadence.TickOffset.BufferMinTime"), TEXT("120"));
			const FStretch Stretch = Measure(10.0f * ShrinkSeconds);
			TestEqual(TEXT("the buffer stops at the floor"), Stretch.Ms, FloorMs);
			TestEqual(TEXT("which is its steps"), Stretch.Steps, FCadenceTickOffsetBuffer::StepsFor(FloorMs, StepSeconds));
			TestTrue(FString::Printf(TEXT("having come down to it (%d of %d steps)"), Stretch.Steps, MaxSteps), Stretch.Steps < MaxSteps);
		});
	});

	DefineForCadenceMode(ECadenceMode::VariableTick, [this]()
	{
		It(TEXT("the sizing starts from the controller's own static buffer, not from the Cadence ceiling above it, and gives it back"), [this]()
		{
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 0))
			{
				return;
			}
			/** The variable frame's static buffer is np2's, on the controller; cadence.TickOffset.BufferTime is above it here. */
			const float ControllerMs = 90.0f;
			ServerPC->SetTickOffsetBufferTimeExternal(ControllerMs);
			Stick = FVector2D(1.0, 0.0);
			RunServerSeconds(1.0f);
			Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), 1);
			RunServerSeconds(0.5f);
			TestEqual(TEXT("the sized buffer is in the controller's step, so turning the sizing on moved no client"), Manager->GetTickOffsetBufferSteps(), FCadenceTickOffsetBuffer::StepsFor(ControllerMs, StepSeconds));
			TestTrue(FString::Printf(TEXT("at or under its milliseconds (%.2f of %.2f)"), Manager->GetTickOffsetBufferTimeMs(), ControllerMs), Manager->GetTickOffsetBufferTimeMs() <= ControllerMs);
			TestEqual(TEXT("no grow or shrink was counted"), Grows() + Shrinks(), static_cast<uint64>(0));
			Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), 0);
			RunServerSeconds(0.2f);
			TestEqual(TEXT("turned off, the controller has its own buffer back, not the Cadence ceiling"), ServerPC->GetTickOffsetBufferTime(), ControllerMs);
		});

		It(TEXT("a controller whose own static buffer is above the Cadence ceiling keeps it: the ceiling is never under the static buffer"), [this]()
		{
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 0, ShippedCeilingMs))
			{
				return;
			}
			const float ControllerMs = 150.0f;
			ServerPC->SetTickOffsetBufferTimeExternal(ControllerMs);
			Stick = FVector2D(1.0, 0.0);
			RunServerSeconds(1.0f);
			Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), 1);
			RunServerSeconds(0.5f);
			TestEqual(TEXT("the sized buffer is in the controller's step, above the ceiling cvar: turning the sizing on moved no client"), Manager->GetTickOffsetBufferSteps(), FCadenceTickOffsetBuffer::StepsFor(ControllerMs, StepSeconds));
			TestTrue(FString::Printf(TEXT("at or under its milliseconds (%.2f of %.2f)"), Manager->GetTickOffsetBufferTimeMs(), ControllerMs), Manager->GetTickOffsetBufferTimeMs() <= ControllerMs && Manager->GetTickOffsetBufferTimeMs() > static_cast<float>(ShippedCeilingMs));
			TestEqual(TEXT("no grow or shrink was counted"), Grows() + Shrinks(), static_cast<uint64>(0));
		});

		It(TEXT("a split-screen connection's controllers share the sized buffer, follow another controller's driver, and each gets its own buffer back"), [this]()
		{
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, 0))
			{
				return;
			}
			UNetConnection* Connection = Manager->GetOwningConnection();
			if (Connection == nullptr)
			{
				AddError(TEXT("The owner's manager has no connection"));
				return;
			}
			/** A second controller on the owner's connection, as a split-screen player's child connection holds it. No world frame runs while it is there: the manager is ticked by hand. */
			APlayerController* SecondPC = Fixture.ServerContext.World->SpawnActor<APlayerController>();
			const TStrongObjectPtr<UChildConnection> Child(NewObject<UChildConnection>(GetTransientPackage()));
			if (SecondPC == nullptr || !Child.IsValid())
			{
				AddError(TEXT("No second controller or child connection on the server"));
				return;
			}
			Child->OwningActor = SecondPC;
			Connection->Children.Add(Child.Get());
			ON_SCOPE_EXIT
			{
				Connection->Children.Remove(Child.Get());
				Child->OwningActor = nullptr;
				SecondPC->Destroy();
			};

			const float FirstMs = 90.0f;
			const float SecondMs = 150.0f;
			ServerPC->SetTickOffsetBufferTimeExternal(FirstMs);
			SecondPC->SetTickOffsetBufferTimeExternal(SecondMs);
			Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), 1);
			Manager->Tick(StepSeconds);
			TestEqual(TEXT("the connection's static buffer is the largest of its controllers'"), Manager->GetTickOffsetBufferTimeMs(), SecondMs);
			TestEqual(TEXT("the first controller holds the sized buffer"), ServerPC->GetTickOffsetBufferTime(), Manager->GetTickOffsetBufferTimeMs());
			TestEqual(TEXT("and so does the second"), SecondPC->GetTickOffsetBufferTime(), Manager->GetTickOffsetBufferTimeMs());

			Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), 0);
			Manager->Tick(StepSeconds);
			TestEqual(TEXT("turned off, the first controller has its own buffer back, not the largest"), ServerPC->GetTickOffsetBufferTime(), FirstMs);
			TestEqual(TEXT("and the second has its own"), SecondPC->GetTickOffsetBufferTime(), SecondMs);

			/** A networked physics driver sizes the second controller's buffer. */
			const float DriverMs = 120.0f;
			Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), 1);
			Manager->Tick(StepSeconds);
			SecondPC->SetTickOffsetBufferTime(DriverMs);
			Manager->Tick(StepSeconds);
			TestTrue(TEXT("the manager sees the driver"), Manager->HasTickOffsetBufferDriver());
			TestEqual(TEXT("the driver's controller keeps the driver's value"), SecondPC->GetTickOffsetBufferTime(), DriverMs);
			TestEqual(TEXT("and the other controller follows it: the connection's handshakes share one target"), ServerPC->GetTickOffsetBufferTime(), DriverMs);

			Fixture.CVars.SetInt(TEXT("cadence.TickOffset.DynamicBuffer"), 0);
			Manager->Tick(StepSeconds);
			TestEqual(TEXT("turned off, the driver's controller keeps what the driver wrote"), SecondPC->GetTickOffsetBufferTime(), DriverMs);
			TestEqual(TEXT("and the other has its own buffer back, not the driver's"), ServerPC->GetTickOffsetBufferTime(), FirstMs);
		});

		/** Under the variable frame every client frame sends its step's input, several a step from a fast client, and each arrival is a sample. */
		It(TEXT("at the shipped settings a client that runs several frames a physics step keeps the whole static buffer, its input in time (VariableFast)"), [this]()
		{
			TestShippedSettings(FFrameTimes::EMode::VariableFast, 0.0f);
		});
	});

	if (!FPlatformMisc::GetEnvironmentVariable(TEXT("CADENCE_TICKOFFSET_SOAK")).IsEmpty())
	{
		DefineForEachCadenceMode([this]()
		{
			const FFrameTimes::EMode Modes[] = { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent, FFrameTimes::EMode::VariableJitter, FFrameTimes::EMode::VariableFast, FFrameTimes::EMode::VariableSlow, FFrameTimes::EMode::HitchClient, FFrameTimes::EMode::HitchServer, FFrameTimes::EMode::ConstantSlow };
			for (const FFrameTimes::EMode Mode : Modes)
			{
				for (const int32 Ceiling : { RoomyCeilingMs, ShippedCeilingMs })
				{
					It(*FString::Printf(TEXT("soak: six minutes of a held stick, %s, %d ms ceiling"), FFrameTimes::Name(Mode), Ceiling), [this, Mode, Ceiling]()
					{
						TestSoak(Mode, Ceiling, 0.0f);
					});
				}
			}
			for (const FFrameTimes::EMode Mode : { FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableIndependent })
			{
				for (const int32 Ceiling : { RoomyCeilingMs, ShippedCeilingMs })
				{
					It(*FString::Printf(TEXT("soak: six minutes of a stick held and released in turn, %s, %d ms ceiling"), FFrameTimes::Name(Mode), Ceiling), [this, Mode, Ceiling]()
					{
						TestSoak(Mode, Ceiling, 0.5f);
					});
				}
			}
		});

		/** The static buffer at the shipped 90 ms under a roomy ceiling, which only the variable frame can have: the controller's buffer is its own. Late input grows the buffer past the static one only if the ceiling could have saved it. */
		DefineForCadenceMode(ECadenceMode::VariableTick, [this]()
		{
			It(TEXT("soak: six minutes of a held stick, a hitching client, 90 ms static buffer under a 200 ms ceiling"), [this]()
			{
				VariableFrameStaticMs = static_cast<float>(ShippedCeilingMs);
				if (TestSoak(FFrameTimes::EMode::HitchClient, RoomyCeilingMs, 0.0f) >= 0.0)
				{
					TestEqual(TEXT("hitches no buffer under the ceiling could cover leave the buffer at the static one"), Manager->GetTickOffsetBufferSteps(), FCadenceTickOffsetBuffer::StepsFor(VariableFrameStaticMs, StepSeconds));
				}
			});

			It(TEXT("soak: six minutes of a held stick, a client at 120 ms frames, 90 ms static buffer under a 200 ms ceiling"), [this]()
			{
				VariableFrameStaticMs = static_cast<float>(ShippedCeilingMs);
				const double LateShare = TestSoak(FFrameTimes::EMode::ConstantSlow, RoomyCeilingMs, 0.0f);
				if (LateShare >= 0.0)
				{
					TestTrue(FString::Printf(TEXT("the buffer grew past the static one to what the client needs (%d steps)"), Manager->GetTickOffsetBufferSteps()), Manager->GetTickOffsetBufferSteps() > FCadenceTickOffsetBuffer::StepsFor(VariableFrameStaticMs, StepSeconds));
					TestTrue(FString::Printf(TEXT("where its input arrives in time (%.4f late)"), LateShare), LateShare <= 0.02);
				}
			});
		});

		/** The fixed tick's step is cadence.FixedDeltaTime: the same sizing at twice the rate, where the same milliseconds round up to twice the steps. */
		DefineForCadenceMode(ECadenceMode::FixedTick, [this]()
		{
			It(TEXT("soak: six minutes of a held stick at a 60 Hz physics step, 90 ms ceiling"), [this]()
			{
				FixedTickStepSeconds = 1.0f / 60.0f;
				TestSoak(FFrameTimes::EMode::Fixed, ShippedCeilingMs, 0.0f);
				TestTrue(FString::Printf(TEXT("the worlds ran at the 60 Hz step (%.5f s), where the ceiling is %d steps"), StepSeconds, MaxSteps), FMath::IsNearlyEqual(StepSeconds, 1.0f / 60.0f, 1.e-4f) && MaxSteps == 6);
			});
		});
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
