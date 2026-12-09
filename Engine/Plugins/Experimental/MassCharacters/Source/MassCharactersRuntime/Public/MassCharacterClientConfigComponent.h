// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "MassCharacterClientConfig.h"
#include "UObject/NameTypes.h"

#include "MassCharacterClientConfigComponent.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

class APlayerController;
class IConsoleVariable;

/**
 * Component injected onto every APlayerController via UGameFrameworkComponentManager.
 *
 * Owning client side: subscribes to per-cvar OnChangedDelegate for every registered prefix and
 * pushes the resulting FMassCharacterClientConfig to the server via Server_SetConfig whenever
 * any cvar in that prefix's set changes. Also fires once per known prefix on BeginPlay to seed
 * the server with the initial values.
 *
 * Server side: passive RPC target. The implementation forwards to UMassCharacterSubsystem.
 *
 * Other instances (remote clients): no-op. The component is replicated to its owner only.
 */
UCLASS(MinimalAPI, ClassGroup = MassCharacters, meta = (BlueprintSpawnableComponent))
class UMassCharacterClientConfigComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UMassCharacterClientConfigComponent();

	// UActorComponent
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	// ~UActorComponent

private:
	/** Owning-client-only. */
	void PushPrefixConfigToServer(FName Prefix);

	/** Per-cvar OnChangedDelegate trampoline; the binding lambda supplies the owning prefix. */
	void OnCvarChanged(IConsoleVariable* /*unused*/, FName Prefix);

	/** Binds the new prefix's cvars and pushes its initial values to the server. */
	void OnPrefixRegistered();

	void BindCVarsForPrefix(FName Prefix);

	void UnbindAllCVars();

	/** Queues Prefix for a push next tick, collapsing several cvar changes in the same frame into one
	 *  RPC. Pushes immediately when there is no world to schedule on. */
	void MarkPrefixDirty(FName Prefix);

	void FlushPendingPushes();

	/** Server-side. The only budget that gates an update. Charged after resolution, so the counter map
	 *  only ever holds registered prefixes and a per-prefix seed push can never be starved by traffic
	 *  on other prefixes. False means the update was dropped. */
	bool TryConsumePrefixBudget(uint64 PrefixHash);

	void AdvanceRateLimitWindowIfElapsed();

	/** Emits the accumulated drop count for the window being closed and clears it. Also called from
	 *  EndPlay, since a flood that simply stops never triggers another window advance. */
	void ReportDroppedUpdates(double WindowSeconds);

	/** PrefixHash is FMassCharacterCVarRegistry::GetPrefixHash, not an FName, so a misbehaving client
	 *  cannot make the server intern arbitrary strings into the global name table. */
	UFUNCTION(Server, Reliable)
	UE_API void Server_SetConfig(uint64 PrefixHash, FMassCharacterClientConfig Config);

	struct FBoundCVar
	{
		// Stable for process lifetime: FMassCharacterCVarRegistry never unregisters cvars. If that
		// ever changes, this pointer must be re-resolved on unregister.
		IConsoleVariable* CVar = nullptr;
		FDelegateHandle Handle;
	};

	/** Per-prefix cvar pointers + delegate handles, indexed parallel to FMassCharacterCVarRegistry::GetFields(). */
	TMap<FName, TArray<FBoundCVar>> BoundCVarsByPrefix;

	FDelegateHandle PrefixRegisteredHandle;

	/** Owning-client-only: prefixes awaiting the next-tick coalesced push. */
	TSet<FName> PendingPushPrefixes;
	bool bPushFlushScheduled = false;

	// Server-side rate limit state. The component is per PlayerController, so this is per connection.
	double RateLimitWindowStartSeconds = 0.0;
	int32 DroppedThisWindow = 0;
	int32 UnresolvedThisWindow = 0;
	TMap<uint64, int32> UpdatesThisWindowByPrefix;
};

#undef UE_API
