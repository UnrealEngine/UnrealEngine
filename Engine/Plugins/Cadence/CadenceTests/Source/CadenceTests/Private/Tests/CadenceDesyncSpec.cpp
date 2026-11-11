// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadenceTestPawn.h"
#include "CadenceTestWorlds.h"

#include "Cadence/CadenceReports.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/PlayerController.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace UE::Cadence::Tests::Private::DesyncSpec
{
	/** A matrix run (CADENCE_DESYNC_MATRIX in the environment) measures every variant and mode and judges nothing; the regression run judges the shipped defaults. */
	static bool IsMatrixRun()
	{
		static const bool bMatrix = !FPlatformMisc::GetEnvironmentVariable(TEXT("CADENCE_DESYNC_MATRIX")).IsEmpty();
		return bMatrix;
	}

	/** Regression ceilings in cm per phase: the shipped defaults' maxHead measured on 2026-10-31 plus half again, so a change that moves a local player's correction fails here first. */
	struct FHeadCeilings
	{
		double Press = 0.0;
		double Steady = 0.0;
		double Release = 0.0;
		double Tail = 0.0;
	};

	static FHeadCeilings CeilingsFor(const TCHAR* Scenario, FFrameTimes::EMode Mode)
	{
		/** The fast client is reported, not judged: its rows are their own baseline until a run improves them. */
		if (Mode == FFrameTimes::EMode::VariableFast)
		{
			return FHeadCeilings{ 99.0, 99.0, 99.0, 99.0 };
		}
		const bool bIndependent = (Mode == FFrameTimes::EMode::VariableIndependent);
		if (FCString::Strcmp(Scenario, TEXT("HeldLinear")) == 0)
		{
			return bIndependent ? FHeadCeilings{ 0.12, 0.12, 0.13, 0.05 } : FHeadCeilings{ 0.18, 0.05, 0.14, 0.05 };
		}
		if (FCString::Strcmp(Scenario, TEXT("HeldVehicle")) == 0)
		{
			return bIndependent ? FHeadCeilings{ 0.23, 0.18, 0.89, 0.12 } : FHeadCeilings{ 0.14, 0.09, 0.53, 0.09 };
		}
		if (FCString::Strcmp(Scenario, TEXT("Pulses")) == 0)
		{
			return bIndependent ? FHeadCeilings{ 0.13, 0.00, 0.00, 0.00 } : FHeadCeilings{ 0.18, 0.00, 0.00, 0.00 };
		}
		if (FCString::Strcmp(Scenario, TEXT("Dilation")) == 0)
		{
			return bIndependent ? FHeadCeilings{ 0.10, 0.12, 0.00, 0.00 } : FHeadCeilings{ 0.19, 0.05, 0.00, 0.00 };
		}
		return FHeadCeilings{ 99.0, 99.0, 99.0, 99.0 };
	}

	/** The switches a variant sets; a matrix run takes every scenario through each variant, so the table shows what each change buys. */
	struct FVariantFlags
	{
		int32 SubStepInput = 0;
		int32 SubStepWeightLevels = 0;
		int32 SubStepWeightPress = 0;
		int32 StampFractionBits = 6;
		int32 StepWithPhysicsClock = 0;
		int32 AlignEveryAuthoritativeSlot = 0;
		float SkipResimWithinCm = 0.0f;
		/** Whether the test pawn's push to its owner carries the held stick and velocity; the pawn's own switch, not a cvar. */
		bool bPushOpaque = false;
	};

	struct FCVarSet
	{
		FString Name;
		TArray<TPair<FString, FString>> CVars;
		bool bPushOpaque = false;
	};

	static FCVarSet MakeVariant(const TCHAR* Name, const FVariantFlags& Flags)
	{
		FCVarSet Set;
		Set.Name = Name;
		Set.bPushOpaque = Flags.bPushOpaque;
		Set.CVars = {
			{ TEXT("cadence.VariableFrame.SubStepInput"), FString::FromInt(Flags.SubStepInput) },
			{ TEXT("cadence.VariableFrame.SubStepWeightLevels"), FString::FromInt(Flags.SubStepWeightLevels) },
			{ TEXT("cadence.VariableFrame.SubStepWeightPress"), FString::FromInt(Flags.SubStepWeightPress) },
			{ TEXT("cadence.VariableFrame.StampFractionBits"), FString::FromInt(Flags.StampFractionBits) },
			{ TEXT("cadence.VariableFrame.StepWithPhysicsClock"), FString::FromInt(Flags.StepWithPhysicsClock) },
			{ TEXT("cadence.VariableFrame.AlignEveryAuthoritativeSlot"), FString::FromInt(Flags.AlignEveryAuthoritativeSlot) },
			{ TEXT("cadence.VariableFrame.SkipResimWithinCm"), FString::SanitizeFloat(Flags.SkipResimWithinCm) },
			{ TEXT("cadence.VariableFrame.SkipResimWithinDeg"), TEXT("1.0") },
		};
		return Set;
	}

	/** The cumulative ladder first, then the swaps on the full set, then each change alone on stock. */
	static TConstArrayView<FCVarSet> GetVariants()
	{
		/** The regression run: the shipped defaults, no switch set, the pawn pushing its held stick and velocity. */
		static const TArray<FCVarSet> Defaults = []()
		{
			FCVarSet Set;
			Set.Name = TEXT("Default");
			Set.bPushOpaque = true;
			return TArray<FCVarSet>{ Set };
		}();
		if (!IsMatrixRun())
		{
			return Defaults;
		}
		static const TArray<FCVarSet> Variants = []()
		{
			TArray<FCVarSet> Sets;
			FVariantFlags Flags;
			Sets.Add(MakeVariant(TEXT("Stock"), Flags));
			Flags.SubStepInput = 1;
			Sets.Add(MakeVariant(TEXT("SubStep"), Flags));
			Flags.StampFractionBits = 10;
			Flags.AlignEveryAuthoritativeSlot = 1;
			Sets.Add(MakeVariant(TEXT("Stamp"), Flags));
			Flags.StepWithPhysicsClock = 1;
			Sets.Add(MakeVariant(TEXT("Clock"), Flags));
			Flags.bPushOpaque = true;
			const FVariantFlags All = Flags;
			Sets.Add(MakeVariant(TEXT("All"), All));
			Flags = All;
			Flags.SkipResimWithinCm = 0.5f;
			Sets.Add(MakeVariant(TEXT("Skip"), Flags));
			Flags = All;
			Flags.SubStepWeightLevels = 1;
			Sets.Add(MakeVariant(TEXT("Weighted"), Flags));
			Flags.SkipResimWithinCm = 0.5f;
			Sets.Add(MakeVariant(TEXT("WeightedSkip"), Flags));
			Flags = All;
			Flags.SubStepWeightLevels = 1;
			Flags.SubStepWeightPress = 1;
			Sets.Add(MakeVariant(TEXT("WeightedPress"), Flags));
			Flags = FVariantFlags();
			Flags.SubStepInput = 1;
			Flags.SubStepWeightLevels = 1;
			Sets.Add(MakeVariant(TEXT("OnlyWeighted"), Flags));
			Flags = FVariantFlags();
			Flags.bPushOpaque = true;
			Sets.Add(MakeVariant(TEXT("OnlyOpaque"), Flags));
			Flags = FVariantFlags();
			Flags.StampFractionBits = 10;
			Flags.AlignEveryAuthoritativeSlot = 1;
			Sets.Add(MakeVariant(TEXT("OnlyStamp"), Flags));
			Flags = FVariantFlags();
			Flags.StepWithPhysicsClock = 1;
			Sets.Add(MakeVariant(TEXT("OnlyClock"), Flags));
			return Sets;
		}();
		return Variants;
	}

	static const FCVarSet& FindVariant(const TCHAR* Name)
	{
		for (const FCVarSet& Variant : GetVariants())
		{
			if (Variant.Name == Name)
			{
				return Variant;
			}
		}
		return GetVariants()[0];
	}

	static TConstArrayView<FFrameTimes::EMode> GetModes()
	{
		/** Independent first: it is the only mode that measures success, since outside PIE the two sides never share frame times; shared frame times are a matrix-only reference. */
		static const FFrameTimes::EMode Modes[] = { FFrameTimes::EMode::VariableIndependent, FFrameTimes::EMode::Fixed, FFrameTimes::EMode::VariableFast, FFrameTimes::EMode::VariableShared };
		return IsMatrixRun() ? TConstArrayView<FFrameTimes::EMode>(Modes) : TConstArrayView<FFrameTimes::EMode>(Modes, 3);
	}

	static const TCHAR* ModeName(FFrameTimes::EMode Mode)
	{
		switch (Mode)
		{
		case FFrameTimes::EMode::VariableShared: return TEXT("VariableShared");
		case FFrameTimes::EMode::VariableIndependent: return TEXT("VariableIndependent");
		case FFrameTimes::EMode::VariableJitter: return TEXT("VariableJitter");
		case FFrameTimes::EMode::VariableFast: return TEXT("VariableFast");
		default: return TEXT("Fixed");
		}
	}

	/** What the client reported while a phase ran: every correction it compared and every resim it drove or skipped. */
	struct FProbe
	{
		TArray<FCadenceCorrectionReport> Corrections;
		TArray<FCadenceResimReport> Resims;
		/** Called for a resim that moved the head by more than BigCm, with the report, while set. */
		TFunction<void(const FCadenceResimReport&)> OnBigResim;
		double BigCm = 1.0;

		void Start(const UWorld* InClientWorld)
		{
			ClientWorld = InClientWorld;
			CorrectionHandle = UE::Cadence::Reports::OnCorrection().AddLambda([this](const FCadenceCorrectionReport& Report)
			{
				if (Report.World == ClientWorld)
				{
					Corrections.Add(Report);
				}
			});
			ResimHandle = UE::Cadence::Reports::OnResim().AddLambda([this](const FCadenceResimReport& Report)
			{
				if (Report.World == ClientWorld)
				{
					Resims.Add(Report);
					if (OnBigResim && Report.MaxHeadCorrectionCm > BigCm)
					{
						OnBigResim(Report);
					}
				}
			});
		}

		void Stop()
		{
			UE::Cadence::Reports::OnCorrection().Remove(CorrectionHandle);
			UE::Cadence::Reports::OnResim().Remove(ResimHandle);
			CorrectionHandle.Reset();
			ResimHandle.Reset();
			ClientWorld = nullptr;
			OnBigResim = nullptr;
			Reset();
		}

		void Reset()
		{
			Corrections.Reset();
			Resims.Reset();
		}

		double MaxHead() const
		{
			double Max = 0.0;
			for (const FCadenceResimReport& Resim : Resims)
			{
				Max = FMath::Max(Max, Resim.MaxHeadCorrectionCm);
			}
			return Max;
		}

		uint64 MaxHeadFrame() const
		{
			const FCadenceResimReport* Worst = nullptr;
			for (const FCadenceResimReport& Resim : Resims)
			{
				if (Worst == nullptr || Resim.MaxHeadCorrectionCm > Worst->MaxHeadCorrectionCm)
				{
					Worst = &Resim;
				}
			}
			return Worst ? Worst->HeadFrame : 0;
		}

		double MeanHead() const
		{
			double Sum = 0.0;
			for (const FCadenceResimReport& Resim : Resims)
			{
				Sum += Resim.MaxHeadCorrectionCm;
			}
			return Resims.IsEmpty() ? 0.0 : Sum / Resims.Num();
		}

		double MaxPosErr() const
		{
			double Max = 0.0;
			for (const FCadenceCorrectionReport& Correction : Corrections)
			{
				Max = FMath::Max(Max, Correction.PosErrCm);
			}
			return Max;
		}

		double MeanPosErr() const
		{
			double Sum = 0.0;
			for (const FCadenceCorrectionReport& Correction : Corrections)
			{
				Sum += Correction.PosErrCm;
			}
			return Corrections.IsEmpty() ? 0.0 : Sum / Corrections.Num();
		}

		int32 NumHeadAbove(double Cm) const
		{
			int32 Num = 0;
			for (const FCadenceResimReport& Resim : Resims)
			{
				Num += (Resim.MaxHeadCorrectionCm > Cm) ? 1 : 0;
			}
			return Num;
		}

		int32 NumSkipped() const
		{
			int32 Num = 0;
			for (const FCadenceResimReport& Resim : Resims)
			{
				Num += Resim.bSkipped ? 1 : 0;
			}
			return Num;
		}

		int32 NumReplayedFrames() const
		{
			int32 Num = 0;
			for (const FCadenceResimReport& Resim : Resims)
			{
				Num += Resim.ReplayedFrames;
			}
			return Num;
		}

	private:
		const UWorld* ClientWorld = nullptr;
		FDelegateHandle CorrectionHandle;
		FDelegateHandle ResimHandle;
	};

	/** One frame of both sides, kept for the dump that follows a large correction. */
	struct FTimelineRecord
	{
		uint64 ClientFrame = 0;
		uint64 ClientStamp = 0;
		double ClientX = 0.0;
		double ClientStick = 0.0;
		uint64 ServerStamp = 0;
		double ServerX = 0.0;
		double ServerStick = 0.0;
	};
}

/** Where a client's prediction of its own kinematic pawn departs from the server's under the variable frame, per cause. */
BEGIN_DEFINE_SPEC(FCadenceDesyncSpec, "Cadence.Tests.VariableFrame.Desync", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	UE::Cadence::Tests::FFixture Fixture;
	UE::Cadence::Tests::Private::DesyncSpec::FProbe Probe;
	TWeakObjectPtr<ACadenceTestPawn> ServerPawn;
	TWeakObjectPtr<ACadenceTestPawn> ClientPawn;
	UEnhancedInputLocalPlayerSubsystem* ClientInput = nullptr;
	/** The stick the client injects before every frame; zero injects nothing, which releases the action. */
	FVector2D Stick = FVector2D::ZeroVector;
	FString ScenarioName;
	FString VariantName;
	FString ModeLabel;
	FString PhaseLabel;
	TArray<UE::Cadence::Tests::Private::DesyncSpec::FTimelineRecord> Timeline;
	int32 NumDumps = 0;

	/** Cvars, worlds, Cadence engaged and a pawn possessed and enrolled on both sides; false (with an error) if any fails. */
	/** Judges a phase's head correction against its ceiling, or only reports it in a matrix run. */
	void Judge(const TCHAR* What, double HeadCm, double CeilingCm);

	bool SetUpScenario(const TCHAR* Scenario, const UE::Cadence::Tests::Private::DesyncSpec::FCVarSet& Variant, UE::Cadence::Tests::FFrameTimes::EMode Mode, const FCadenceTestPawnParams& Params, TConstArrayView<TPair<const TCHAR*, const TCHAR*>> ExtraCVars = {});

	/** NumFrames frames, injecting the stick before each and recording both sides after each. */
	void Run(int32 NumFrames);

	/** Starts a phase: clears the probe and names the phase for the dumps. */
	void BeginPhase(const TCHAR* Phase);

	/** Logs one machine-readable line for the phase and returns the probe's largest head correction. */
	double Report(int32 Frames);

	/** Logs the last frames of both sides and the last corrections, once a large correction happened. */
	void DumpTimeline(const FCadenceResimReport& Resim);
END_DEFINE_SPEC(FCadenceDesyncSpec)

bool FCadenceDesyncSpec::SetUpScenario(const TCHAR* Scenario, const UE::Cadence::Tests::Private::DesyncSpec::FCVarSet& Variant, UE::Cadence::Tests::FFrameTimes::EMode Mode, const FCadenceTestPawnParams& Params, TConstArrayView<TPair<const TCHAR*, const TCHAR*>> ExtraCVars)
{
	using namespace UE::Cadence::Tests;
	ScenarioName = Scenario;
	VariantName = Variant.Name;
	ModeLabel = Private::DesyncSpec::ModeName(Mode);
	PhaseLabel = TEXT("setup");
	FCadenceTestPawnParams PawnParams = Params;
	PawnParams.bPushOpaque = Variant.bPushOpaque;
	ACadenceTestPawn::NextParams = PawnParams;
	Stick = FVector2D::ZeroVector;
	Timeline.Reset();
	NumDumps = 0;

	Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
	for (const TPair<FString, FString>& CVar : Variant.CVars)
	{
		Fixture.CVars.SetString(*CVar.Key, *CVar.Value);
	}
	for (const TPair<const TCHAR*, const TCHAR*>& CVar : ExtraCVars)
	{
		Fixture.CVars.SetString(CVar.Key, CVar.Value);
	}
	Fixture.LagFrames = 3;
	Fixture.FrameTimes.Reset(Mode);

	FFixtureOptions Options;
	Options.GameModeName = TEXT("/Script/CadenceTests.CadenceTestGameMode");
	if (!Fixture.SetUp(*this, Options))
	{
		return false;
	}

	UWorld* ServerWorld = Fixture.ServerContext.World;
	UWorld* ClientWorld = Fixture.ClientContext.World;
	const bool bEngaged = Fixture.TickUntil([ServerWorld, ClientWorld]()
	{
		return UCadenceSubsystem::GetActiveFor(ServerWorld) != nullptr && UCadenceSubsystem::GetActiveFor(ClientWorld) != nullptr;
	}, 300);
	if (!bEngaged)
	{
		AddError(TEXT("Cadence didn't engage on both sides within 300 ticks"));
		return false;
	}

	const bool bPawns = Fixture.TickUntil([this]()
	{
		const APlayerController* ServerPC = Fixture.TestWorld->GetServerPlayerControllerOfClient(Fixture.ClientId);
		ACadenceTestPawn* Server = ServerPC ? Cast<ACadenceTestPawn>(ServerPC->GetPawn()) : nullptr;
		ACadenceTestPawn* Client = Server ? Fixture.TestWorld->FindReplicatedObjectOnClient(Server, Fixture.ClientId) : nullptr;
		ServerPawn = Server;
		ClientPawn = Client;
		return Server != nullptr && Client != nullptr && Server->IsEnrolled() && Client->IsEnrolled();
	}, 300);
	if (!bPawns)
	{
		AddError(FString::Printf(TEXT("No enrolled test pawn on both sides within 300 ticks (server %s, client %s)"),
			ServerPawn.IsValid() ? (ServerPawn->IsEnrolled() ? TEXT("enrolled") : TEXT("not enrolled")) : TEXT("none"),
			ClientPawn.IsValid() ? (ClientPawn->IsEnrolled() ? TEXT("enrolled") : TEXT("not enrolled")) : TEXT("none")));
		return false;
	}

	ClientInput = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(ClientWorld->GetFirstLocalPlayerFromController());
	if (ClientInput == nullptr)
	{
		AddError(TEXT("The client has no Enhanced Input local player subsystem"));
		return false;
	}
	/** A fast client runs several frames per tick and holds the stick through each of them, as the other modes hold it through the tick. */
	Fixture.BeforeFastClientFrame = [this]()
	{
		if (ClientInput != nullptr && !Stick.IsNearlyZero())
		{
			ClientInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(Stick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		}
	};

	Probe.Start(ClientWorld);
	Probe.OnBigResim = [this](const FCadenceResimReport& Resim) { DumpTimeline(Resim); };
	return true;
}

void FCadenceDesyncSpec::Run(int32 NumFrames)
{
	for (int32 Index = 0; Index < NumFrames; ++Index)
	{
		if (ClientInput != nullptr && !Stick.IsNearlyZero())
		{
			ClientInput->InjectInputForAction(ACadenceTestPawn::GetMoveAction(), FInputActionValue(Stick), TArray<UInputModifier*>(), TArray<UInputTrigger*>());
		}
		Fixture.Tick(1);

		UE::Cadence::Tests::Private::DesyncSpec::FTimelineRecord Record;
		if (const UCadenceSubsystem* ClientCadence = UCadenceSubsystem::GetActiveFor(Fixture.ClientContext.World))
		{
			Record.ClientFrame = ClientCadence->GetCadenceFrameNumber();
			Record.ClientStamp = ClientCadence->GetPhysicsStateFrame();
		}
		if (const UCadenceSubsystem* ServerCadence = UCadenceSubsystem::GetActiveFor(Fixture.ServerContext.World))
		{
			Record.ServerStamp = ServerCadence->GetPhysicsStateFrame();
		}
		if (ClientPawn.IsValid())
		{
			Record.ClientX = ClientPawn->GetActorLocation().X;
			Record.ClientStick = ClientPawn->HeldInput.X;
		}
		if (ServerPawn.IsValid())
		{
			Record.ServerX = ServerPawn->GetActorLocation().X;
			Record.ServerStick = ServerPawn->HeldInput.X;
		}
		Timeline.Add(Record);
		if (Timeline.Num() > 48)
		{
			Timeline.RemoveAt(0, Timeline.Num() - 48, EAllowShrinking::No);
		}
	}
}

void FCadenceDesyncSpec::BeginPhase(const TCHAR* Phase)
{
	PhaseLabel = Phase;
	Probe.Reset();
}

double FCadenceDesyncSpec::Report(int32 Frames)
{
	const double MaxHead = Probe.MaxHead();
	AddInfo(FString::Printf(TEXT("DESYNC|scenario=%s|variant=%s|mode=%s|phase=%s|frames=%d|resims=%d|corrections=%d|maxPos=%.3f|meanPos=%.3f|maxHead=%.3f|meanHead=%.3f|headAbove1cm=%d|maxHeadFrame=%llu|serverX=%.1f|clientX=%.1f|skipped=%d|replayed=%d"),
		*ScenarioName, *VariantName, *ModeLabel, *PhaseLabel, Frames, Probe.Resims.Num(), Probe.Corrections.Num(), Probe.MaxPosErr(), Probe.MeanPosErr(), MaxHead, Probe.MeanHead(), Probe.NumHeadAbove(1.0),
		static_cast<unsigned long long>(Probe.MaxHeadFrame()), ServerPawn.IsValid() ? ServerPawn->GetActorLocation().X : 0.0, ClientPawn.IsValid() ? ClientPawn->GetActorLocation().X : 0.0,
		Probe.NumSkipped(), Probe.NumReplayedFrames()));
	return MaxHead;
}

void FCadenceDesyncSpec::DumpTimeline(const FCadenceResimReport& Resim)
{
	/** The first two per scenario are enough to see the pattern. */
	if (NumDumps >= 2 || PhaseLabel == TEXT("setup"))
	{
		return;
	}
	++NumDumps;
	AddInfo(FString::Printf(TEXT("TIMELINE|%s|%s|%s|%s|resim rewind=%llu head=%llu replayed=%d maxHead=%.3f"), *ScenarioName, *VariantName, *ModeLabel, *PhaseLabel,
		static_cast<unsigned long long>(Resim.RewindFrame), static_cast<unsigned long long>(Resim.HeadFrame), Resim.ReplayedFrames, Resim.MaxHeadCorrectionCm));
	const int32 First = FMath::Max(0, Timeline.Num() - 12);
	for (int32 Index = First; Index < Timeline.Num(); ++Index)
	{
		const UE::Cadence::Tests::Private::DesyncSpec::FTimelineRecord& Record = Timeline[Index];
		int64 ClientStep = 0;
		double ClientFraction = 0.0;
		int64 ServerStep = 0;
		double ServerFraction = 0.0;
		UCadenceSubsystem::DecodeStamp(static_cast<int64>(Record.ClientStamp), ClientStep, ClientFraction);
		UCadenceSubsystem::DecodeStamp(static_cast<int64>(Record.ServerStamp), ServerStep, ServerFraction);
		AddInfo(FString::Printf(TEXT("TIMELINE|  lf=%llu client %lld+%.3f x=%.2f stick=%.1f | server %lld+%.3f x=%.2f stick=%.1f"),
			static_cast<unsigned long long>(Record.ClientFrame), static_cast<long long>(ClientStep), ClientFraction, Record.ClientX, Record.ClientStick,
			static_cast<long long>(ServerStep), ServerFraction, Record.ServerX, Record.ServerStick));
	}
	const int32 FirstCorrection = FMath::Max(0, Probe.Corrections.Num() - 4);
	for (int32 Index = FirstCorrection; Index < Probe.Corrections.Num(); ++Index)
	{
		const FCadenceCorrectionReport& Correction = Probe.Corrections[Index];
		int64 ServerStep = 0;
		double ServerFraction = 0.0;
		UCadenceSubsystem::DecodeStamp(static_cast<int64>(Correction.ServerFrame), ServerStep, ServerFraction);
		AddInfo(FString::Printf(TEXT("TIMELINE|  correction sf=%lld+%.3f lf=%llu posErr=%.3f"), static_cast<long long>(ServerStep), ServerFraction, static_cast<unsigned long long>(Correction.LocalFrame), Correction.PosErrCm));
	}
}

void FCadenceDesyncSpec::Judge(const TCHAR* What, double HeadCm, double CeilingCm)
{
	/** A matrix run measures and reports; the regression run judges. */
	if (UE::Cadence::Tests::Private::DesyncSpec::IsMatrixRun())
	{
		AddInfo(FString::Printf(TEXT("%s: corrected by %.3f cm"), What, HeadCm));
		return;
	}
	TestTrue(FString::Printf(TEXT("%s is corrected by under %.2f cm (%.3f)"), What, CeilingCm, HeadCm), HeadCm < CeilingCm);
}

void FCadenceDesyncSpec::Define()
{
	using namespace UE::Cadence::Tests;
	using namespace UE::Cadence::Tests::Private::DesyncSpec;

	AfterEach([this]()
	{
		Probe.Stop();
		ClientInput = nullptr;
		ServerPawn.Reset();
		ClientPawn.Reset();
		Fixture.TearDown();
	});

	for (const FCVarSet& Variant : GetVariants())
	{
		for (const FFrameTimes::EMode Mode : GetModes())
		{
			const FString Suffix = FString::Printf(TEXT(" (%s, %s)"), *Variant.Name, ModeName(Mode));

			It(*(TEXT("a held stick on a linear pawn: press, steady and release corrections") + Suffix), [this, &Variant, Mode]()
			{
				FCadenceTestPawnParams Params;
				Params.Model = ECadenceTestPawnModel::Linear;
				if (!SetUpScenario(TEXT("HeldLinear"), Variant, Mode, Params))
				{
					return;
				}
				Run(30);

				/** 30 frames cover the round trip, so the press's correction lands in its own phase. */
				BeginPhase(TEXT("press"));
				Stick = FVector2D(1.0, 0.0);
				Run(30);
				const double PressHead = Report(30);

				BeginPhase(TEXT("steady"));
				Run(60);
				const double SteadyHead = Report(60);
				TestTrue(TEXT("The server corrected the client at least once while it moved"), Probe.Resims.Num() > 0);

				BeginPhase(TEXT("release"));
				Stick = FVector2D::ZeroVector;
				Run(30);
				const double ReleaseHead = Report(30);

				BeginPhase(TEXT("tail"));
				Run(30);
				const double TailHead = Report(30);

				const FHeadCeilings Ceilings = CeilingsFor(TEXT("HeldLinear"), Mode);
				Judge(TEXT("Steady motion"), SteadyHead, Ceilings.Steady);
				Judge(TEXT("The press"), PressHead, Ceilings.Press);
				Judge(TEXT("The release"), ReleaseHead, Ceilings.Release);
				Judge(TEXT("The tail"), TailHead, Ceilings.Tail);
			});

			It(*(TEXT("a held stick on a vehicle pawn: acceleration, drag and steering under the frame cuts") + Suffix), [this, &Variant, Mode]()
			{
				FCadenceTestPawnParams Params;
				Params.Model = ECadenceTestPawnModel::Vehicle;
				if (!SetUpScenario(TEXT("HeldVehicle"), Variant, Mode, Params))
				{
					return;
				}
				Run(30);

				BeginPhase(TEXT("press"));
				Stick = FVector2D(1.0, 0.5);
				Run(30);
				const double PressHead = Report(30);

				BeginPhase(TEXT("steady"));
				Run(90);
				const double SteadyHead = Report(90);
				TestTrue(TEXT("The server corrected the client at least once while it drove"), Probe.Resims.Num() > 0);

				BeginPhase(TEXT("release"));
				Stick = FVector2D::ZeroVector;
				Run(30);
				const double ReleaseHead = Report(30);

				BeginPhase(TEXT("tail"));
				Run(45);
				const double TailHead = Report(45);

				const FHeadCeilings Ceilings = CeilingsFor(TEXT("HeldVehicle"), Mode);
				Judge(TEXT("Driving"), SteadyHead, Ceilings.Steady);
				Judge(TEXT("The press"), PressHead, Ceilings.Press);
				Judge(TEXT("The release"), ReleaseHead, Ceilings.Release);
				Judge(TEXT("The tail"), TailHead, Ceilings.Tail);
			});

			It(*(TEXT("stick pulses on a linear pawn: every press and release edge") + Suffix), [this, &Variant, Mode]()
			{
				FCadenceTestPawnParams Params;
				Params.Model = ECadenceTestPawnModel::Linear;
				if (!SetUpScenario(TEXT("Pulses"), Variant, Mode, Params))
				{
					return;
				}
				Run(30);
				BeginPhase(TEXT("pulses"));
				for (int32 Pulse = 0; Pulse < 6; ++Pulse)
				{
					Stick = FVector2D(1.0, 0.0);
					Run(8);
					Stick = FVector2D::ZeroVector;
					Run(8);
				}
				Run(24);
				const double PulseHead = Report(120);
				Judge(TEXT("Pulses"), PulseHead, CeilingsFor(TEXT("Pulses"), Mode).Press);
			});
		}
	}

	/** Source 5: network time dilation moves the client's physics clock, not the dt its predicted ticks integrate. */
	TArray<const FCVarSet*> DilationVariants;
	if (IsMatrixRun())
	{
		for (const TCHAR* Name : { TEXT("Stock"), TEXT("OnlyClock"), TEXT("All"), TEXT("Skip"), TEXT("Weighted"), TEXT("WeightedSkip") })
		{
			DilationVariants.Add(&FindVariant(Name));
		}
	}
	else
	{
		for (const FCVarSet& Variant : GetVariants())
		{
			DilationVariants.Add(&Variant);
		}
	}
	for (const FCVarSet* VariantPtr : DilationVariants)
	{
		for (const FFrameTimes::EMode Mode : GetModes())
		{
			const FCVarSet& Variant = *VariantPtr;
			const FString Suffix = FString::Printf(TEXT(" (%s, %s)"), *Variant.Name, ModeName(Mode));
			It(*(TEXT("a held stick on a linear pawn while the client's physics clock runs 5 percent fast") + Suffix), [this, &Variant, Mode]()
			{
				FCadenceTestPawnParams Params;
				Params.Model = ECadenceTestPawnModel::Linear;
				const TPair<const TCHAR*, const TCHAR*> Dilation[] = { { TEXT("np2.TimeDilationMin"), TEXT("1.05") }, { TEXT("np2.TimeDilationMax"), TEXT("1.05") } };
				if (!SetUpScenario(TEXT("Dilation"), Variant, Mode, Params, Dilation))
				{
					return;
				}
				Run(60);

				BeginPhase(TEXT("press"));
				Stick = FVector2D(1.0, 0.0);
				Run(30);
				const double PressHead = Report(30);

				BeginPhase(TEXT("steady"));
				Run(90);
				const double SteadyHead = Report(90);
				TestTrue(TEXT("The server corrected the client at least once while it moved"), Probe.Resims.Num() > 0);
				const FHeadCeilings Ceilings = CeilingsFor(TEXT("Dilation"), Mode);
				Judge(TEXT("Steady motion under dilation"), SteadyHead, Ceilings.Steady);
				Judge(TEXT("The press under dilation"), PressHead, Ceilings.Press);
			});
		}
	}

	/** The replay alone: a server state equal to the client's prediction may move the head only by the stamp's rounding. */
	TArray<const FCVarSet*> ReplayVariants;
	if (IsMatrixRun())
	{
		for (const TCHAR* Name : { TEXT("Stock"), TEXT("OnlyStamp"), TEXT("All") })
		{
			ReplayVariants.Add(&FindVariant(Name));
		}
	}
	else
	{
		for (const FCVarSet& Variant : GetVariants())
		{
			ReplayVariants.Add(&Variant);
		}
	}
	for (const ECadenceTestPawnModel Model : { ECadenceTestPawnModel::Linear, ECadenceTestPawnModel::Vehicle })
	{
		for (const FCVarSet* VariantPtr : ReplayVariants)
		{
			for (const FFrameTimes::EMode Mode : GetModes())
			{
				/** Frames shorter than the capture spacing share a slot, so a slot's stamp does not name its frame there. */
				if (Mode == FFrameTimes::EMode::VariableFast)
				{
					continue;
				}
				const FCVarSet& Variant = *VariantPtr;
				const TCHAR* ModelName = (Model == ECadenceTestPawnModel::Vehicle) ? TEXT("vehicle") : TEXT("linear");
				const FString Suffix = FString::Printf(TEXT(" on a %s pawn (%s, %s)"), ModelName, *Variant.Name, ModeName(Mode));
				It(*(TEXT("replaying the client's own prediction from a stamped slot moves it by no more than the stamp's rounding") + Suffix), [this, &Variant, Mode, Model]()
				{
					FCadenceTestPawnParams Params;
					Params.Model = Model;
					/** No server state reaches the client, so the one consumed below is the only correction. */
					Params.bPushToOwner = false;
					if (!SetUpScenario(TEXT("ReplayIdempotence"), Variant, Mode, Params))
					{
						return;
					}
					UWorld* ClientWorld = Fixture.ClientContext.World;
					UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(ClientWorld);
					if (StateCache == nullptr)
					{
						AddError(TEXT("No client state cache"));
						return;
					}
					Run(20);
					Stick = (Model == ECadenceTestPawnModel::Vehicle) ? FVector2D(1.0, 0.5) : FVector2D(1.0, 0.0);

					/** Slot N + 1 holds the state frame N ended with. */
					TMap<uint64, TPair<FVector, FQuat>> Slots;
					for (int32 Index = 0; Index < 40; ++Index)
					{
						Run(1);
						Slots.Add(UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) + 1, { ClientPawn->GetActorLocation(), ClientPawn->GetActorQuat() });
					}
					BeginPhase(TEXT("replay"));
					TestEqual(TEXT("No server state reached the client while the pawn pushed nothing"), Probe.Corrections.Num(), 0);

					const double StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(ClientWorld);
					const uint64 Slot = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld) - 5;
					const FCadenceFrameMeta* Meta = StateCache->FindFrameMeta(Slot);
					const TPair<FVector, FQuat>* Stored = Slots.Find(Slot);
					if (Meta == nullptr || Meta->ServerStamp == INDEX_NONE || Stored == nullptr || StepSeconds <= 0.0)
					{
						AddError(FString::Printf(TEXT("Slot %llu has no stamp or no recorded pose"), static_cast<unsigned long long>(Slot)));
						return;
					}
					const int64 ServerFrame = UCadenceSubsystem::EncodeStamp(Meta->ServerStamp, Meta->CarrySeconds / StepSeconds);
					uint64 Mapped = 0;
					if (!StateCache->MapServerFrameToLocal(ServerFrame, Mapped) || Mapped != Slot)
					{
						AddError(FString::Printf(TEXT("Server frame %lld maps to slot %llu, not %llu"), static_cast<long long>(ServerFrame), static_cast<unsigned long long>(Mapped), static_cast<unsigned long long>(Slot)));
						return;
					}

					/** The stamp floors the instant to 1/2^bits of a step, so the alignment advances the restored state by up to that. */
					const double SpeedCmPerSecond = (Model == ECadenceTestPawnModel::Vehicle) ? FMath::Abs(ClientPawn->Velocity) : Params.MaxSpeed;
					const double RoundingCm = SpeedCmPerSecond * StepSeconds / static_cast<double>(int64(1) << UCadenceSubsystem::GetStampFractionBits());
					const FVector Before = ClientPawn->GetActorLocation();
					StateCache->TryConsumeAuthoritativeState(ClientPawn.Get(), static_cast<int32>(ServerFrame), Stored->Key, Stored->Value, nullptr, nullptr, nullptr, nullptr);
					Run(1);
					const double Head = Report(1);
					TestEqual(TEXT("One resim ran"), Probe.Resims.Num(), 1);
					TestTrue(FString::Printf(TEXT("The replay moved the head by %.4f cm, within the stamp's rounding of %.4f cm"), Head, RoundingCm), Head <= RoundingCm + 0.01);
					if (Model == ECadenceTestPawnModel::Linear)
					{
						/** The frame's recorded delta: the physics clock's advance under StepWithPhysicsClock, else the world delta. */
						const FCadenceFrameMeta* LastMeta = StateCache->FindFrameMeta(UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld));
						const double FrameDt = (LastMeta != nullptr && LastMeta->FrameDt > 0.0) ? LastMeta->FrameDt : ClientWorld->GetDeltaSeconds();
						const double Expected = Before.X + Params.MaxSpeed * FrameDt;
						TestEqual(TEXT("The pawn is where the forward pass would have put it, within the stamp's rounding (cm)"), ClientPawn->GetActorLocation().X, Expected, RoundingCm + 0.01);
					}
				});
			}
		}
	}
}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
