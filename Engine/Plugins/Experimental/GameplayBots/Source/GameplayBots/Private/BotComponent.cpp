// Copyright Epic Games, Inc. All Rights Reserved.

#include "BotComponent.h"
#include "AIController.h"
#include "BotBehavior.h"
#include "BotConfiguration.h"
#include "BotDecisionPolicy.h"
#include "BotFeature.h"
#include "BotGameAdapter.h"
#include "BotsSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "GameplayBotsLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BotComponent)

namespace GameplayBots
{
	static constexpr int32 MaxRecentResults = 20;
	static constexpr float DefaultContextRefreshInterval = 1.f;
	static constexpr int32 MaxFirstPawnRetries = 3;
	static constexpr double FirstPawnRetrySeconds = 2.0;

	static float ContextRefreshIntervalOverride = -1.f;
	static FAutoConsoleVariableRef CVarContextRefreshInterval(
		TEXT("GameplayBots.ContextRefreshInterval"),
		ContextRefreshIntervalOverride,
		TEXT("Seconds between a bot's context checks, overriding the game adapter's ContextRefreshIntervalSeconds (0 = triggers only, -1 = adapter's value)"));

	static FString StatusToString(EBotBehaviorStatus Status)
	{
		return StaticEnum<EBotBehaviorStatus>()->GetNameStringByValue(static_cast<int64>(Status));
	}
}

UBotComponent::UBotComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

void UBotComponent::InitializeBot(int32 InBotIndex, bool bInAdopted)
{
	BotIndex = InBotIndex;
	bAdopted = bInAdopted;
	ResetSchedule();
	ResetFirstPawnRetry();
	RefreshContext();
}

void UBotComponent::PrepareForTravel()
{
	EndCurrentBehavior(EBotBehaviorStatus::Interrupted, TEXT("seamless travel"));
	ReleaseFeatures();
	ShutdownFeatures();
	GameAdapter = nullptr;
	ActiveConfiguration = nullptr;
	Context = nullptr;
	Behaviors.Reset();
	DecisionPolicy = nullptr;
	ResetSchedule();
	bAwaitingWorld = true;
}

void UBotComponent::RejoinWorld()
{
	bAwaitingWorld = false;
	ResetSchedule();
	ResetFirstPawnRetry();
	RefreshContext();
}

void UBotComponent::ResetSchedule()
{
	NextContextRefreshTime = 0.0;
	NextReplanTime = 0.0;
}

void UBotComponent::ResetFirstPawnRetry()
{
	bHadFirstPawn = false;
	FirstPawnRetries = 0;
	NextFirstPawnRetryTime = GetNow() + GameplayBots::FirstPawnRetrySeconds;
}

void UBotComponent::RetryFirstPawn(double Now)
{
	const bool bWaitingForFirstPawn = !bAdopted && !bHadFirstPawn && !GetPawn() && GameAdapter && GameAdapter->bBotsNeedPawn;
	if (!bWaitingForFirstPawn || Now < NextFirstPawnRetryTime)
	{
		return;
	}
	if (FirstPawnRetries >= GameplayBots::MaxFirstPawnRetries)
	{
		UE_LOGF(LogGameplayBots, Error, "Bot %d: the game gave no pawn after %d more requests; it stays idle until the game gives it one",
			BotIndex, GameplayBots::MaxFirstPawnRetries);
		NextFirstPawnRetryTime = TNumericLimits<double>::Max();
		return;
	}
	++FirstPawnRetries;
	NextFirstPawnRetryTime = Now + GameplayBots::FirstPawnRetrySeconds;
	UE_LOGF(LogGameplayBots, Log, "Bot %d: no pawn yet, asking the game again (%d of %d)", BotIndex, FirstPawnRetries, GameplayBots::MaxFirstPawnRetries);
	GameAdapter->SpawnPawnForBot(GetController(), BotIndex);
}

void UBotComponent::BeginPlay()
{
	Super::BeginPlay();
	UE_CLOGF(!GetController(), LogGameplayBots, Error, "%ls is on %ls, which is not a controller: it does nothing",
		*GetName(), *GetNameSafe(GetOwner()));
}

AController* UBotComponent::GetController() const
{
	return Cast<AController>(GetOwner());
}

AAIController* UBotComponent::GetAIController() const
{
	return Cast<AAIController>(GetOwner());
}

APawn* UBotComponent::GetPawn() const
{
	const AController* Controller = GetController();
	return Controller ? Controller->GetPawn() : nullptr;
}

double UBotComponent::GetNow() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetTimeSeconds() : 0.0;
}

UBotFeature* UBotComponent::GetFeature(TSubclassOf<UBotFeature> FeatureClass) const
{
	for (UBotFeature* Feature : Features)
	{
		if (Feature && FeatureClass && Feature->IsA(FeatureClass))
		{
			return Feature;
		}
	}
	return nullptr;
}

void UBotComponent::RefreshContext()
{
	UBotsSubsystem* Subsystem = UBotsSubsystem::Get(this);
	if (!Subsystem)
	{
		return;
	}

	UObject* NewContext = nullptr;
	UBotGameAdapter* NewAdapter = nullptr;
	UBotConfiguration* NewConfiguration = Subsystem->ResolveConfiguration(this, NewContext, NewAdapter);
	if (NewAdapter != GameAdapter)
	{
		ApplyGameAdapter(NewAdapter);
	}

	if (NewConfiguration != ActiveConfiguration)
	{
		ApplyConfiguration(NewConfiguration, NewContext);
	}
	else if (NewContext != Context)
	{
		// Same behaviors, another instance of their context: the running behavior goes on and re-validates its target itself
		Context = NewContext;
		UE_LOGF(LogGameplayBots, Log, "Bot %d: context %ls", BotIndex, *GetNameSafe(NewContext));
		OnContextChanged.Broadcast(this, NewContext);
	}
}

float UBotComponent::GetContextRefreshInterval() const
{
	if (GameplayBots::ContextRefreshIntervalOverride >= 0.f)
	{
		return GameplayBots::ContextRefreshIntervalOverride;
	}
	return GameAdapter ? GameAdapter->ContextRefreshIntervalSeconds : GameplayBots::DefaultContextRefreshInterval;
}

void UBotComponent::ApplyGameAdapter(UBotGameAdapter* NewAdapter)
{
	EndCurrentBehavior(EBotBehaviorStatus::Interrupted, TEXT("game adapter changed"));
	ReleaseFeatures();
	ShutdownFeatures();
	GameAdapter = NewAdapter;

	if (NewAdapter)
	{
		for (const UBotFeature* Template : NewAdapter->Features)
		{
			if (Template)
			{
				Features.Add(DuplicateObject<UBotFeature>(Template, this));
			}
		}
	}
	for (UBotFeature* Feature : Features)
	{
		Feature->InitializeFeature(this);
	}
}

void UBotComponent::ShutdownFeatures()
{
	for (UBotFeature* Feature : Features)
	{
		Feature->ShutdownFeature(this);
	}
	Features.Reset();
}

void UBotComponent::ApplyConfiguration(UBotConfiguration* NewConfiguration, UObject* NewContext)
{
	EndCurrentBehavior(EBotBehaviorStatus::Interrupted, TEXT("context changed"));

	ActiveConfiguration = NewConfiguration;
	Context = NewContext;
	Behaviors.Reset();
	DecisionPolicy = nullptr;
	LastStartTimes.Reset();
	ReadyTimes.Reset();
	BehaviorsWarnedMissingFeatures.Reset();
	ConsecutiveFailures.Reset();

	if (NewConfiguration)
	{
		for (const UBotBehavior* Template : NewConfiguration->Behaviors)
		{
			if (Template)
			{
				Behaviors.Add(DuplicateObject<UBotBehavior>(Template, this));
			}
		}
		if (NewConfiguration->DecisionPolicy)
		{
			DecisionPolicy = DuplicateObject<UBotDecisionPolicy>(NewConfiguration->DecisionPolicy, this);
		}
	}

	UE_LOGF(LogGameplayBots, Display, "Bot %d: configuration %ls, context %ls, %d behaviors%ls",
		BotIndex, *GetNameSafe(NewConfiguration), *GetNameSafe(NewContext), Behaviors.Num(), IsManualDrive() ? TEXT(", manual drive") : TEXT(""));
	OnContextChanged.Broadcast(this, NewContext);
}

void UBotComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (bAwaitingWorld)
	{
		return;
	}

	const double Now = GetNow();
	const float ContextRefreshInterval = GetContextRefreshInterval();
	if (ContextRefreshInterval > 0.f && Now >= NextContextRefreshTime)
	{
		NextContextRefreshTime = Now + ContextRefreshInterval;
		RefreshContext();
	}

	if (!CanAct())
	{
		EndCurrentBehavior(EBotBehaviorStatus::Interrupted, TEXT("no living pawn"));
		if (bCouldAct)
		{
			// Manual commands too: a respawned bot doesn't walk off to where its last life was sent
			ReleaseFeatures();
			UE_LOGF(LogGameplayBots, Log, "Bot %d: no living pawn", BotIndex);
		}
		bCouldAct = false;
		RetryFirstPawn(Now);
		return;
	}
	bCouldAct = true;
	bHadFirstPawn = bHadFirstPawn || GetPawn() != nullptr;

	if (IsManualDrive())
	{
		EndCurrentBehavior(EBotBehaviorStatus::Interrupted, TEXT("manual drive"));
	}
	else if (Now >= NextReplanTime)
	{
		NextReplanTime = Now + ReplanInterval;
		InterruptForHigherPriority(Now);
		if (!CurrentBehavior)
		{
			if (UBotBehavior* Next = PickBehavior(Now, TNumericLimits<float>::Lowest()))
			{
				StartBehavior(Next, Now);
			}
		}
	}

	for (UBotFeature* Feature : Features)
	{
		Feature->TickBeforeBehavior(DeltaTime);
	}
	TickCurrentBehavior(DeltaTime, Now);
	for (UBotFeature* Feature : Features)
	{
		Feature->TickFeature(this, DeltaTime);
	}
}

bool UBotComponent::CanAct() const
{
	APawn* Pawn = GetPawn();
	if (!Pawn)
	{
		return GameAdapter && !GameAdapter->bBotsNeedPawn;
	}
	return !GameAdapter || GameAdapter->IsAlive(Pawn);
}

void UBotComponent::TickCurrentBehavior(float DeltaTime, double Now)
{
	if (!CurrentBehavior)
	{
		return;
	}

	const bool bTimedOut = CurrentBehavior->TimeoutSeconds > 0.f && Now - CurrentStartTime >= CurrentBehavior->TimeoutSeconds;
	if (bTimedOut)
	{
		EndCurrentBehavior(EBotBehaviorStatus::Failed, TEXT("timeout"));
		return;
	}
	if (!CurrentBehavior->AreConditionsMet(this))
	{
		EndCurrentBehavior(EBotBehaviorStatus::Interrupted, TEXT("condition no longer met"));
		return;
	}

	const EBotBehaviorStatus Status = CurrentBehavior->TickBehavior(this, DeltaTime);
	if (Status != EBotBehaviorStatus::Running)
	{
		EndCurrentBehavior(Status, FString());
		return;
	}
	// A feature can end the behavior from inside its tick (a move that gave up)
	if (CurrentBehavior)
	{
		CurrentBehavior->TickServices(this, DeltaTime);
	}
}

void UBotComponent::InterruptForHigherPriority(double Now)
{
	if (!CurrentBehavior)
	{
		return;
	}
	if (UBotBehavior* Higher = PickBehavior(Now, CurrentBehavior->Priority))
	{
		EndCurrentBehavior(EBotBehaviorStatus::Interrupted, FString::Printf(TEXT("preempted by %s"), *Higher->GetDisplayName()));
		StartBehavior(Higher, Now);
	}
}

bool UBotComponent::IsReady(const UBotBehavior* Behavior, double Now) const
{
	const double* ReadyTime = ReadyTimes.Find(Behavior);
	return !ReadyTime || Now >= *ReadyTime;
}

double UBotComponent::GetLastStartTime(const UBotBehavior* Behavior) const
{
	const double* LastStart = LastStartTimes.Find(Behavior);
	return LastStart ? *LastStart : -1.0;
}

UBotBehavior* UBotComponent::PickBehavior(double Now, float MinimumPriorityExclusive)
{
	TArray<UBotBehavior*> Candidates;
	for (UBotBehavior* Behavior : Behaviors)
	{
		const bool bEligible = Behavior != CurrentBehavior && Behavior->Priority > MinimumPriorityExclusive && IsReady(Behavior, Now);
		if (!bEligible)
		{
			continue;
		}
		if (!Behavior->HasRequiredFeatures(this))
		{
			bool bAlreadyWarned = false;
			BehaviorsWarnedMissingFeatures.Add(Behavior, &bAlreadyWarned);
			UE_CLOGF(!bAlreadyWarned, LogGameplayBots, Warning, "Bot %d: %ls never starts: the game adapter lacks a feature it needs",
				BotIndex, *Behavior->GetDisplayName());
			continue;
		}
		if (Behavior->AreConditionsMet(this))
		{
			Candidates.Add(Behavior);
		}
	}

	const TArray<UBotBehavior*> Ordered = DecisionPolicy ? DecisionPolicy->OrderBehaviors(this, Candidates) : Candidates;
	for (UBotBehavior* Candidate : Ordered)
	{
		if (Candidate && Candidates.Contains(Candidate) && Candidate->CanStart(this))
		{
			return Candidate;
		}
	}
	return nullptr;
}

void UBotComponent::StartBehavior(UBotBehavior* Behavior, double Now)
{
	CurrentBehavior = Behavior;
	CurrentStartTime = Now;
	LastStartTimes.Add(Behavior, Now);
	UE_LOGF(LogGameplayBots, Verbose, "Bot %d: start %ls", BotIndex, *Behavior->GetDisplayName());
	bCurrentServicesStarted = false;
	Behavior->StartBehavior(this);
	if (CurrentBehavior == Behavior)
	{
		Behavior->StartServices(this);
		bCurrentServicesStarted = true;
	}
}

void UBotComponent::EndCurrentBehavior(EBotBehaviorStatus Status, const FString& Reason)
{
	if (!CurrentBehavior)
	{
		return;
	}

	UBotBehavior* Ending = CurrentBehavior;
	CurrentBehavior = nullptr;
	if (bCurrentServicesStarted)
	{
		Ending->StopServices(this);
		bCurrentServicesStarted = false;
	}
	Ending->EndBehavior(this, Status);
	ReleaseFeatures();

	const double Now = GetNow();
	// Doubling keeps a bot from retrying an unreachable goal every second; success starts over
	int32& Failures = ConsecutiveFailures.FindOrAdd(Ending);
	Failures = Status == EBotBehaviorStatus::Failed ? Failures + 1 : Status == EBotBehaviorStatus::Succeeded ? 0 : Failures;
	const float FailureBackoff = FMath::Min(FailureBackoffSeconds * FMath::Pow(2.f, static_cast<float>(FMath::Min(Failures, 16) - 1)), MaxFailureBackoffSeconds);
	const float Backoff = Status == EBotBehaviorStatus::Failed ? FMath::Max(FailureBackoff, Ending->CooldownSeconds) : Ending->CooldownSeconds;
	ReadyTimes.Add(Ending, Now + Backoff);

	FBotBehaviorResult Result;
	Result.BehaviorName = Ending->GetDisplayName();
	Result.Status = Status;
	Result.DurationSeconds = static_cast<float>(Now - CurrentStartTime);
	Result.Reason = Reason;
	if (RecentResults.Num() >= GameplayBots::MaxRecentResults)
	{
		RecentResults.RemoveAt(0);
	}
	RecentResults.Add(Result);

	UE_LOGF(LogGameplayBots, Log, "Bot %d: %ls %ls after %.1fs%ls%ls", BotIndex, *Result.BehaviorName, *GameplayBots::StatusToString(Status),
		Result.DurationSeconds, Reason.IsEmpty() ? TEXT("") : TEXT(", "), *Reason);
	OnBehaviorEnded.Broadcast(this, Result);
}

void UBotComponent::SetManualDrive(bool bManual)
{
	ManualDriveOverride = bManual;
	if (bManual)
	{
		// Now rather than next tick: ending the behavior releases the features, which would cancel commands sent right after
		EndCurrentBehavior(EBotBehaviorStatus::Interrupted, TEXT("manual drive"));
	}
	else
	{
		ReleaseFeatures();
	}
	UE_LOGF(LogGameplayBots, Display, "Bot %d: manual drive %ls", BotIndex, bManual ? TEXT("on") : TEXT("off"));
}

bool UBotComponent::IsManualDrive() const
{
	return ManualDriveOverride.Get(ActiveConfiguration && ActiveConfiguration->bManualDrive);
}

void UBotComponent::ReleaseFeatures()
{
	for (UBotFeature* Feature : Features)
	{
		Feature->ReleaseFeature(this);
	}
}

FString UBotComponent::DescribeState() const
{
	const FBotBehaviorResult* Last = RecentResults.Num() > 0 ? &RecentResults.Last() : nullptr;
	const FString LastText = Last ? FString::Printf(TEXT("%s %s"), *Last->BehaviorName, *GameplayBots::StatusToString(Last->Status)) : TEXT("none");
	FString FeatureText;
	for (const UBotFeature* Feature : Features)
	{
		const FString FeatureState = Feature->DescribeState();
		if (!FeatureState.IsEmpty())
		{
			FeatureText += TEXT(" ") + FeatureState;
		}
	}
	const APawn* Pawn = GetPawn();
	const FString DriveText = IsManualDrive()
		? FString(TEXT("drive=manual"))
		: FString::Printf(TEXT("current=%s"), CurrentBehavior ? *CurrentBehavior->GetDisplayName() : TEXT("none"));
	return FString::Printf(TEXT("Bot %d [%s] pawn=%s at=%s config=%s context=%s %s last=%s%s"),
		BotIndex, *GetNameSafe(GetOwner()), *GetNameSafe(Pawn), Pawn ? *Pawn->GetActorLocation().ToCompactString() : TEXT("-"),
		*GetNameSafe(ActiveConfiguration), *GetNameSafe(Context), *DriveText, *LastText, *FeatureText);
}

void UBotComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	EndCurrentBehavior(EBotBehaviorStatus::Interrupted, TEXT("bot removed"));
	// A manually driven bot has no behavior whose end would stop its moves and fire
	ReleaseFeatures();
	ShutdownFeatures();
	Super::EndPlay(EndPlayReason);
}
