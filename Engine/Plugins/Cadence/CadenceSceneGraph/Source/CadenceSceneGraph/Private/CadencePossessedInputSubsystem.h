// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EnhancedInputComponent.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtr.h"

#include "CadencePossessedInputSubsystem.generated.h"

class APlayerController;
class APlayerState;
class UInputAction;
class UVerseInputEventsBase;

namespace verse
{
	class player;
}

/** Receives the possessing player's input for one possessed_input_component: owned by that player's APlayerState, where Cadence fires a remote player's input into it, and pushed on the input stack where the player is local. */
UCLASS(Transient)
class UCadencePossessedInputReceiver : public UEnhancedInputComponent
{
	GENERATED_BODY()

public:
	/** Bind every trigger event of Action, once; the host's events decide which of them Verse listens to. */
	void BindHostAction(const UInputAction* Action);

	/** The possessed_input_component this receives for. */
	TWeakObjectPtr<UObject> Host;

private:
	void HandleInput(const FInputActionInstance& Instance);

	UPROPERTY(Transient)
	TSet<TObjectPtr<const UInputAction>> BoundActions;
};

USTRUCT()
struct FCadencePossessedInputHost
{
	GENERATED_BODY()

	/** The possessed_input_component; weak because its entity owns its lifetime. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UObject> Host;

	UPROPERTY(Transient)
	TMap<TObjectPtr<const UInputAction>, TObjectPtr<UVerseInputEventsBase>> Events;

	UPROPERTY(Transient)
	TObjectPtr<UCadencePossessedInputReceiver> Receiver;

	/** The local controller whose input stack holds Receiver, if the possessing player is local. */
	TWeakObjectPtr<APlayerController> PushedController;
};

/** Per-world state of every possessed_input_component, which a Verse native class cannot hold GC-safe: its events, and a receiver kept on the current possessor's APlayerState. */
UCLASS()
class UCadencePossessedInputSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin UWorldSubsystem / FTickableGameObject interface
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;
	virtual bool IsTickable() const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	//~ End interface

	UVerseInputEventsBase* FindEvents(const UObject* Host, const UInputAction* Action) const;

	/** A client's cached copy is an input target only while Predicts has a usable binding for it. */
	const UVerseInputEventsBase* FindEventsToSignal(const UObject* Host, const UInputAction* Action) const;

	void AddEvents(UObject* Host, const UInputAction* Action, UVerseInputEventsBase* Events);

	/** Client counterpart of the server's Verse-constructed events: Predicts fills in the event fields once the managed-object handler returns it. */
	UVerseInputEventsBase* GetOrCreateClientEvents(UObject* Host, const UInputAction* Action);

	/** Signal Host's events for the fired action with the input of Host's possessing player. */
	void SignalInput(const UObject* Host, const FInputActionInstance& Instance) const;

	/** The player possessing Host's entity (the Agent of its possessable_component), and that player's APlayerState on this machine. */
	static APlayerState* ResolvePossessingPlayer(const UObject* Host, verse::player*& OutPlayer);

private:
	FCadencePossessedInputHost* FindHost(const UObject* Host);
	const FCadencePossessedInputHost* FindHost(const UObject* Host) const;
	FCadencePossessedInputHost& FindOrAddHost(UObject* Host);

	/** Keep Entry's receiver on the current possessor's APlayerState, bound to every action it has events for, and on the input stack if that player is local. */
	void SyncReceiver(FCadencePossessedInputHost& Entry);

	static void ReleaseReceiver(FCadencePossessedInputHost& Entry);

	UPROPERTY(Transient)
	TArray<FCadencePossessedInputHost> Hosts;
};
