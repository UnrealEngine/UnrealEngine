// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharacterClientConfigComponent.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "MassCharacterCVarRegistry.h"
#include "MassCharacterSubsystem.h"
#include "MassCharacterTypes.h"
#include "TimerManager.h"

namespace UE::MassCharacters::Private
{
	int32 GMaxClientConfigUpdatesPerPrefixPerWindow = 5;
	FAutoConsoleVariableRef CVarMaxClientConfigUpdatesPerPrefixPerWindow(
		TEXT("mass.characters.ClientConfig.MaxUpdatesPerPrefixPerWindow"),
		GMaxClientConfigUpdatesPerPrefixPerWindow,
		TEXT("Server-side. Accepted client config updates per connection per cvar prefix within one rate-limit window. 0 disables this limit."),
		ECVF_Default);

	int32 GClientConfigUnresolvedWarnThreshold = 20;
	FAutoConsoleVariableRef CVarClientConfigUnresolvedWarnThreshold(
		TEXT("mass.characters.ClientConfig.UnresolvedWarnThresholdPerWindow"),
		GClientConfigUnresolvedWarnThreshold,
		TEXT("Server-side. Unresolvable prefix ids from one connection in a window before it is reported as abuse. 0 reports any."),
		ECVF_Default);

	float GClientConfigRateLimitWindowSeconds = 10.f;
	FAutoConsoleVariableRef CVarClientConfigRateLimitWindowSeconds(
		TEXT("mass.characters.ClientConfig.RateLimitWindowSeconds"),
		GClientConfigRateLimitWindowSeconds,
		TEXT("Server-side. Length of the client config rate-limit window in seconds. Clamped to a minimum; set the MaxUpdates cvars to 0 to disable rate limiting."),
		ECVF_Default);

	// A window at or below zero would advance on every call, resetting the counters before they are
	// tested and disabling both budgets. Disabling is what the MaxUpdates cvars are for, so floor it.
	constexpr double MinClientConfigRateLimitWindowSeconds = 0.1;
}

UMassCharacterClientConfigComponent::UMassCharacterClientConfigComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(true);
}

void UMassCharacterClientConfigComponent::BeginPlay()
{
	Super::BeginPlay();

	// A PlayerController and its components survive seamless travel, but the old world's timers do
	// not, so a flush scheduled just before the transition never runs. Clear the scheduling state
	// here or the stale flag suppresses every push for the rest of the session.
	bPushFlushScheduled = false;
	PendingPushPrefixes.Reset();

	// Server side is a passive RPC target; nothing to bind.
	const APlayerController* OwnerPC = Cast<APlayerController>(GetOwner());
	if (OwnerPC == nullptr || !OwnerPC->IsLocalController())
	{
		return;
	}

	for (FName Prefix : FMassCharacterCVarRegistry::GetRegisteredPrefixes())
	{
		BindCVarsForPrefix(Prefix);
		MarkPrefixDirty(Prefix);
	}

	PrefixRegisteredHandle = FMassCharacterCVarRegistry::OnPrefixRegistered().AddUObject(
		this, &UMassCharacterClientConfigComponent::OnPrefixRegistered);
}

void UMassCharacterClientConfigComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (PrefixRegisteredHandle.IsValid())
	{
		FMassCharacterCVarRegistry::OnPrefixRegistered().Remove(PrefixRegisteredHandle);
		PrefixRegisteredHandle.Reset();
	}

	UnbindAllCVars();

	bPushFlushScheduled = false;
	PendingPushPrefixes.Reset();

	// The window only advances when another RPC arrives, so a flood that stops (or a connection that
	// drops after one) would otherwise take its drop count to the grave.
	{
		using namespace UE::MassCharacters::Private;
		ReportDroppedUpdates(FMath::Max(MinClientConfigRateLimitWindowSeconds,
			static_cast<double>(GClientConfigRateLimitWindowSeconds)));
	}

	Super::EndPlay(EndPlayReason);
}

void UMassCharacterClientConfigComponent::OnPrefixRegistered()
{
	// New prefix may have appeared (Game Feature activation). Bind any prefixes we don't already track.
	for (FName Prefix : FMassCharacterCVarRegistry::GetRegisteredPrefixes())
	{
		if (BoundCVarsByPrefix.Contains(Prefix))
		{
			continue;
		}
		BindCVarsForPrefix(Prefix);
		MarkPrefixDirty(Prefix);
	}
}

void UMassCharacterClientConfigComponent::BindCVarsForPrefix(FName Prefix)
{
	if (BoundCVarsByPrefix.Contains(Prefix))
	{
		return;
	}

	const TArray<FMassCharacterCVarRegistry::FFieldDescriptor>& Fields = FMassCharacterCVarRegistry::GetFields();
	TArray<FBoundCVar>& Bound = BoundCVarsByPrefix.Add(Prefix);
	Bound.SetNum(Fields.Num());

	IConsoleManager& ConsoleManager = IConsoleManager::Get();
	for (int32 FieldIndex = 0; FieldIndex < Fields.Num(); ++FieldIndex)
	{
		const FString FullName = FMassCharacterCVarRegistry::BuildCVarName(Prefix, Fields[FieldIndex].FieldName);
		IConsoleVariable* CVar = ConsoleManager.FindConsoleVariable(*FullName);
		if (CVar == nullptr)
		{
			continue;
		}
		Bound[FieldIndex].CVar = CVar;
		Bound[FieldIndex].Handle = CVar->OnChangedDelegate().AddLambda(
			[WeakThis = TWeakObjectPtr<UMassCharacterClientConfigComponent>(this), Prefix](IConsoleVariable* CVarInner)
			{
				if (UMassCharacterClientConfigComponent* Self = WeakThis.Get())
				{
					Self->OnCvarChanged(CVarInner, Prefix);
				}
			});
	}
}

void UMassCharacterClientConfigComponent::UnbindAllCVars()
{
	for (TPair<FName, TArray<FBoundCVar>>& Pair : BoundCVarsByPrefix)
	{
		for (FBoundCVar& Entry : Pair.Value)
		{
			if (Entry.CVar != nullptr && Entry.Handle.IsValid())
			{
				Entry.CVar->OnChangedDelegate().Remove(Entry.Handle);
			}
		}
	}
	BoundCVarsByPrefix.Reset();
}

void UMassCharacterClientConfigComponent::OnCvarChanged(IConsoleVariable* /*unused*/, FName Prefix)
{
	MarkPrefixDirty(Prefix);
}

void UMassCharacterClientConfigComponent::MarkPrefixDirty(FName Prefix)
{
	PendingPushPrefixes.Add(Prefix);

	if (bPushFlushScheduled)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		// Nothing to schedule on, so push now rather than lose the value.
		FlushPendingPushes();
		return;
	}

	bPushFlushScheduled = true;
	World->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		bPushFlushScheduled = false;
		FlushPendingPushes();
	}));
}

void UMassCharacterClientConfigComponent::FlushPendingPushes()
{
	for (FName Prefix : PendingPushPrefixes)
	{
		PushPrefixConfigToServer(Prefix);
	}
	PendingPushPrefixes.Reset();
}

void UMassCharacterClientConfigComponent::PushPrefixConfigToServer(FName Prefix)
{
	const TArray<FBoundCVar>* Bound = BoundCVarsByPrefix.Find(Prefix);
	if (Bound == nullptr)
	{
		return;
	}

	const TArray<FMassCharacterCVarRegistry::FFieldDescriptor>& Fields = FMassCharacterCVarRegistry::GetFields();
	FMassCharacterClientConfig Config;
	for (int32 FieldIndex = 0; FieldIndex < Fields.Num(); ++FieldIndex)
	{
		IConsoleVariable* CVar = (*Bound)[FieldIndex].CVar;
		if (CVar == nullptr)
		{
			continue;
		}

		FMassCharacterCVarRegistry::ReadCVarIntoConfig(Fields[FieldIndex], CVar, Config);

		if (!Fields[FieldIndex].bMaskGated)
		{
			continue;
		}

		// Only mark the field as an override when the cvar has been explicitly Set above the
		// constructor-default priority. Trait-seeded defaults (RegisterPrefix's Set at
		// SetByConstructor) leave the priority at Constructor, so they aren't reported as overrides.
		const uint32 SetBy = CVar->GetFlags() & ECVF_SetByMask;
		if (SetBy != ECVF_SetByConstructor)
		{
			Config.SetFieldsMask |= FMassCharacterCVarRegistry::FieldBit(FieldIndex);
		}
	}

	Server_SetConfig(FMassCharacterCVarRegistry::GetPrefixHash(Prefix), Config);
}

void UMassCharacterClientConfigComponent::AdvanceRateLimitWindowIfElapsed()
{
	using namespace UE::MassCharacters::Private;

	const double Now = FPlatformTime::Seconds();
	const double WindowSeconds = FMath::Max(MinClientConfigRateLimitWindowSeconds,
		static_cast<double>(GClientConfigRateLimitWindowSeconds));
	if (Now - RateLimitWindowStartSeconds < WindowSeconds)
	{
		return;
	}

	ReportDroppedUpdates(WindowSeconds);

	RateLimitWindowStartSeconds = Now;
	UpdatesThisWindowByPrefix.Reset();
}

void UMassCharacterClientConfigComponent::ReportDroppedUpdates(double WindowSeconds)
{
	using namespace UE::MassCharacters::Private;

	// One line per window rather than per rejected call, so the reject path cannot be used to flood
	// the log in place of the channel.
	if (DroppedThisWindow > 0)
	{
		UE_LOGF(LogMassCharacters, Warning,
			"Server_SetConfig: dropped %d client config update(s) from %ls in the last %.1fs (rate limit).",
			DroppedThisWindow, *GetNameSafe(GetOwner()), WindowSeconds);
	}

	// Unresolvable ids are always rejected, so this is a signal rather than a budget: a well-behaved
	// client only ever sends ids it derived from a registered prefix.
	if (UnresolvedThisWindow > 0 && UnresolvedThisWindow > FMath::Max(0, GClientConfigUnresolvedWarnThreshold))
	{
		UE_LOGF(LogMassCharacters, Warning,
			"Server_SetConfig: %ls sent %d unresolvable prefix id(s) in the last %.1fs.",
			*GetNameSafe(GetOwner()), UnresolvedThisWindow, WindowSeconds);
	}

	DroppedThisWindow = 0;
	UnresolvedThisWindow = 0;
}

bool UMassCharacterClientConfigComponent::TryConsumePrefixBudget(uint64 PrefixHash)
{
	using namespace UE::MassCharacters::Private;

	int32& PrefixCount = UpdatesThisWindowByPrefix.FindOrAdd(PrefixHash);
	if (GMaxClientConfigUpdatesPerPrefixPerWindow > 0
		&& PrefixCount >= GMaxClientConfigUpdatesPerPrefixPerWindow)
	{
		++DroppedThisWindow;
		return false;
	}

	++PrefixCount;
	return true;
}

void UMassCharacterClientConfigComponent::Server_SetConfig_Implementation(uint64 PrefixHash, FMassCharacterClientConfig Config)
{
	APlayerController* OwnerPC = Cast<APlayerController>(GetOwner());
	if (OwnerPC == nullptr)
	{
		return;
	}

	// Unconditional, so the per-prefix counters still roll for a connection that only ever sends
	// resolvable ids.
	AdvanceRateLimitWindowIfElapsed();

	FName Prefix;
	if (!FMassCharacterCVarRegistry::TryResolvePrefixHash(PrefixHash, Prefix))
	{
		// Unregistered id. Counted for the window's abuse report, but not logged per call, so this
		// path costs the sender more than it costs us.
		++UnresolvedThisWindow;
		return;
	}

	if (!TryConsumePrefixBudget(PrefixHash))
	{
		return;
	}

	UWorld* World = OwnerPC->GetWorld();
	UMassCharacterSubsystem* Subsystem = World ? World->GetSubsystem<UMassCharacterSubsystem>() : nullptr;
	if (Subsystem == nullptr)
	{
		UE_LOGF(LogMassCharacters, Warning, "Server_SetConfig: no UMassCharacterSubsystem available; dropping payload from %ls.", *GetNameSafe(OwnerPC));
		return;
	}

	Subsystem->SetClientConfig(OwnerPC, Prefix, Config);
}
