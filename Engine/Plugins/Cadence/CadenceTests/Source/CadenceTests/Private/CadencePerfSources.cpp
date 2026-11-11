// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadencePerfSources.h"

#include "Cadence/CadenceInputSubsystem.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "UObject/Package.h"

namespace UE::Cadence::Tests::Private
{
	/** The pose in the summary, nothing opaque; every object is rewound, so a replay re-derives them all. */
	class FPerfStateSource : public ICadenceStateSource
	{
	public:
		explicit FPerfStateSource(UCadencePerfTrackedObject* InObject)
			: Object(InObject)
		{
		}

		virtual bool ReadState_GameThread(FCadenceBodyState& OutState) const override
		{
			const UCadencePerfTrackedObject* Tracked = Object.Get();
			if (Tracked == nullptr)
			{
				return false;
			}
			OutState.X = Tracked->Location;
			OutState.R = Tracked->Rotation;
			OutState.V = Tracked->Velocity;
			OutState.W = FVector::ZeroVector;
			OutState.bSleeping = false;
			return true;
		}

		virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override
		{
			UCadencePerfTrackedObject* Tracked = Object.Get();
			if (Tracked == nullptr)
			{
				return false;
			}
			Tracked->Location = State.X;
			Tracked->Rotation = State.R;
			Tracked->Velocity = State.V;
			return true;
		}

		virtual bool IsValid_GameThread() const override
		{
			return Object.IsValid();
		}

		virtual FString GetDebugName() const override
		{
			return GetNameSafe(Object.Get());
		}

	private:
		TWeakObjectPtr<UCadencePerfTrackedObject> Object;
	};

	/** Synthetic player ids sit far above the ids AGameSession assigns, so they never meet a real player's ring. */
	constexpr int32 FirstSyntheticPlayerId = 100000;
}

namespace UE::Cadence::Tests
{
	void FPerfSourceSet::FStepTick::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
	{
		if (Owner != nullptr)
		{
			Owner->Step(DeltaTime);
		}
	}

	FString FPerfSourceSet::FStepTick::DiagnosticMessage()
	{
		return TEXT("FPerfSourceSet::Step");
	}

	FPerfSourceSet::~FPerfSourceSet()
	{
		Destroy();
	}

	bool FPerfSourceSet::Create(UWorld* InWorld, int32 Num, double SpeedCmPerSecond)
	{
		Destroy();
		UCadenceSubsystem* CadenceSubsystem = UCadenceSubsystem::GetActiveFor(InWorld);
		UCadenceStateCacheSubsystem* Cache = UCadenceStateCacheSubsystem::GetActiveFor(InWorld);
		if (InWorld == nullptr || CadenceSubsystem == nullptr || Cache == nullptr || InWorld->PersistentLevel == nullptr)
		{
			return false;
		}
		World = InWorld;
		Cadence = CadenceSubsystem;
		StateCache = Cache;
		Speed = SpeedCmPerSecond;

		Objects.Reserve(Num);
		SourceIds.Reserve(Num);
		for (int32 Index = 0; Index < Num; ++Index)
		{
			UCadencePerfTrackedObject* Object = NewObject<UCadencePerfTrackedObject>(GetTransientPackage(), NAME_None, RF_Transient);
			Object->Location = FVector(0.0, 100.0 * Index, 0.0);
			Object->Velocity = FVector(Speed, 0.0, 0.0);
			Objects.Emplace(Object);
			SourceIds.Add(Cache->RegisterSource(MakeShared<Private::FPerfStateSource>(Object), Object));
		}

		StepTick.Owner = this;
		StepTick.bCanEverTick = true;
		StepTick.bStartWithTickEnabled = true;
		StepTick.TickGroup = TG_PrePhysics;
		StepTick.RegisterTickFunction(InWorld->PersistentLevel);
		CadenceSubsystem->OrderAfterLocalInput(StepTick);
		PredictedStepHandle = CadenceSubsystem->OnPredictedStep().AddRaw(this, &FPerfSourceSet::Step);
		return true;
	}

	void FPerfSourceSet::Destroy()
	{
		if (UCadenceSubsystem* CadenceSubsystem = Cadence.Get())
		{
			CadenceSubsystem->RemoveInputOrdering(StepTick);
			CadenceSubsystem->OnPredictedStep().Remove(PredictedStepHandle);
		}
		PredictedStepHandle.Reset();
		if (StepTick.IsTickFunctionRegistered())
		{
			StepTick.UnRegisterTickFunction();
		}
		StepTick.Owner = nullptr;
		if (UCadenceStateCacheSubsystem* Cache = StateCache.Get())
		{
			for (const int32 SourceId : SourceIds)
			{
				if (SourceId != INDEX_NONE)
				{
					Cache->UnregisterSource(SourceId);
				}
			}
		}
		SourceIds.Reset();
		Objects.Reset();
		Cadence.Reset();
		StateCache.Reset();
		World.Reset();
	}

	void FPerfSourceSet::Step(float DeltaTime)
	{
		if (Speed == 0.0)
		{
			return;
		}
		const double Move = Speed * static_cast<double>(DeltaTime);
		for (const TStrongObjectPtr<UCadencePerfTrackedObject>& Object : Objects)
		{
			Object->Location.X += Move;
		}
	}

	int32 FPerfSourceSet::FeedServerState(int64 ServerStamp, double OffsetCm)
	{
		UCadenceStateCacheSubsystem* Cache = StateCache.Get();
		uint64 LocalFrame = 0;
		if (Cache == nullptr || ServerStamp <= 0 || !Cache->MapServerFrameToLocal(ServerStamp, LocalFrame))
		{
			return 0;
		}
		LocalFrame = Cache->SnapToCaptureFrame(LocalFrame);
		int32 NumConsumed = 0;
		FCadenceBodyState State;
		const FVector Offset(OffsetCm, 0.0, 0.0);
		for (const TStrongObjectPtr<UCadencePerfTrackedObject>& Object : Objects)
		{
			if (!Cache->ReadCachedState(Object.Get(), LocalFrame, State))
			{
				continue;
			}
			if (Cache->TryConsumeAuthoritativeState(Object.Get(), static_cast<int32>(ServerStamp), State.X + Offset, State.R, nullptr, nullptr, nullptr, nullptr))
			{
				++NumConsumed;
			}
		}
		return NumConsumed;
	}

	bool FPerfInputFeeder::Create(UWorld* ServerWorld, int32 InNumPlayers, int32 NumActions)
	{
		Destroy();
		if (ServerWorld == nullptr || ServerWorld->GetSubsystem<UCadenceInputSubsystem>() == nullptr)
		{
			return false;
		}
		World = ServerWorld;
		NumPlayers = InNumPlayers;
		for (int32 Index = 0; Index < NumActions; ++Index)
		{
			UInputAction* Action = NewObject<UInputAction>(GetTransientPackage(), *FString::Printf(TEXT("CadencePerfAction%d"), Index), RF_Transient);
			Action->ValueType = EInputActionValueType::Axis2D;
			Actions.Emplace(Action);
		}
		return true;
	}

	void FPerfInputFeeder::Destroy()
	{
		Actions.Reset();
		World.Reset();
		NumPlayers = 0;
		Counter = 0;
	}

	int32 FPerfInputFeeder::IngestFrame()
	{
		UWorld* ServerWorld = World.Get();
		UCadenceInputSubsystem* Input = ServerWorld ? ServerWorld->GetSubsystem<UCadenceInputSubsystem>() : nullptr;
		const UCadenceSubsystem* CadenceSubsystem = UCadenceSubsystem::GetActiveFor(ServerWorld);
		if (Input == nullptr || CadenceSubsystem == nullptr)
		{
			return 0;
		}
		const uint64 Frame = CadenceSubsystem->GetCadenceFrameNumber() + 1;
		const double Phase = static_cast<double>(Counter++) * 0.05;
		FCadenceInputEntry Entry;
		Entry.TriggerEventMask = ETriggerEvent::Triggered;
		Entry.Value = FInputActionValue(FVector2D(FMath::Sin(Phase), FMath::Cos(Phase)));
		Entry.ElapsedProcessedTime = static_cast<float>(Phase);
		Entry.ElapsedTriggeredTime = static_cast<float>(Phase);
		int32 NumIngested = 0;
		for (int32 Player = 0; Player < NumPlayers; ++Player)
		{
			for (const TStrongObjectPtr<UInputAction>& Action : Actions)
			{
				Input->IngestEntry(Private::FirstSyntheticPlayerId + Player, Frame, Action.Get(), Entry);
				++NumIngested;
			}
		}
		return NumIngested;
	}
}
