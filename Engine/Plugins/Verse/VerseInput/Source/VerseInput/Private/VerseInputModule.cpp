// Copyright Epic Games, Inc. All Rights Reserved.

#include "InputAction.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "VerseInputEventsBase.h"
#include "VerseInputLogging.h"
#include "VersePlayerInput.h"
#include "IVersePredictsModule.h"
#include "VersePredictsTypes.h"

namespace VerseInputModuleCVars
{
	static TAutoConsoleVariable<bool> CVar_InputEventsOwnerRelevancy(TEXT("VerseInput.InputEventsOwnerRelevancy"), false,
		TEXT("If true, a player_input's input_events are relevant to Predicts only where that player_input replicates, so another client never waits to resolve them. Set by the plugin that replicates input by frame."));
}

namespace VerseInputModule_Internal
{
	static UObjectReplicationBridge* FindReplicationBridge(UWorld* World)
	{
		if (!World) return nullptr;
		if (auto* RepSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(World))
		{
			return RepSystem->GetReplicationBridgeAs<UObjectReplicationBridge>();
		}
		return nullptr;
	}

	static UE::Net::FNetRefHandle FindNetRefHandle(UObject* Obj, UWorld* World)
	{
		if (!Obj || !World) return UE::Net::FNetRefHandle{};
		if (UObjectReplicationBridge* Bridge = FindReplicationBridge(World))
		{
			return Bridge->GetReplicatedRefHandle(Obj);
		}
		return UE::Net::FNetRefHandle{};
	}

	// Walks the Outer chain: UVerseInputEventsBase -> player_input. Returns nullptr if Events
	// isn't outered to a player_input.
	static verse::player_input* ResolveOwningPlayerInput(const UVerseInputEventsBase* Events)
	{
		if (!Events)
		{
			return nullptr;
		}
		return Cast<verse::player_input>(Events->GetOuter());
	}

	// Registers a single managed-object handler with the predicts runtime that claims any
	// UVerseInputEventsBase outered to a verse::player_input. The container itself (not its
	// individual events) is the unit of replication identity: the runtime auto-instantiates
	// the container's <predicts> event fields once we resolve the container on the client, so
	// per-event identity is implicit and we only need to round-trip the container key.
	//
	// Identity = (player_input.NetRefHandle, InputAction asset path). The InputAction is
	// recorded on the events container itself via SetAssociatedInputAction at allocation time,
	// so the server can serialize it without a reverse map lookup.
	static void RegisterPredictsTypes()
	{
		VersePredicts().WithManagedObjectHandler(TEXT("VerseInput:input_events"),
			[](FVersePredictsManagedObjectHandler& Handler)
		{
			Handler.ServerClaimObject = [](UObject* Obj) -> bool
			{
				auto* Events = Cast<UVerseInputEventsBase>(Obj);
				return Events && ResolveOwningPlayerInput(Events) != nullptr;
			};

			Handler.ServerGetObjectID = [](UObject* Obj, FVersePredictsManagedObjectServer& Info)
			{
				auto* Events = Cast<UVerseInputEventsBase>(Obj);
				check(Events);

				verse::player_input* PlayerInput = ResolveOwningPlayerInput(Events);
				check(PlayerInput);

				UWorld* World = PlayerInput->GetWorld();
				UE::Net::FNetRefHandle PlayerInputHandle = FindNetRefHandle(PlayerInput, World);
				Info.ManagedID << PlayerInputHandle;

				const UInputAction* InputAction = Events->GetAssociatedInputAction();
				FString InputActionPath = InputAction ? InputAction->GetPathName() : FString();
				Info.ManagedID << InputActionPath;
			};

			/** Relevant only where the owning player_input replicates, i.e. its own client: any other client cannot resolve it, and a null ClientFindObjectWithID stalls that client's whole payload queue. */
			Handler.ServerGetIrisRelevancyInfo = [](UObject* Obj) -> FIrisRelevancyInfo
			{
				/** With the CVar off, relevant to every client. That is only safe because player_input lives on the PlayerState, which is always relevant: every client eventually has every player's player_input, so ClientFindObjectWithID below resolves. Until it arrives, <predicts> replication to that client waits. */
				if (!VerseInputModuleCVars::CVar_InputEventsOwnerRelevancy.GetValueOnGameThread())
				{
					return { FIrisRelevancyInfo::EStatus::AlwaysRelevant };
				}

				UVerseInputEventsBase* Events = Cast<UVerseInputEventsBase>(Obj);
				verse::player_input* PlayerInput = Events ? ResolveOwningPlayerInput(Events) : nullptr;
				UWorld* World = PlayerInput ? PlayerInput->GetWorld() : nullptr;

				/** Without Iris there is no handle to follow, so the stock rule stands instead of starving every client. */
				if (World != nullptr && FindReplicationBridge(World) == nullptr)
				{
					return { FIrisRelevancyInfo::EStatus::AlwaysRelevant };
				}
				if (PlayerInput == nullptr || !FindNetRefHandle(PlayerInput, World).IsValid())
				{
					return { FIrisRelevancyInfo::EStatus::Pending };
				}

				return { FIrisRelevancyInfo::EStatus::Tracked, PlayerInput };
			};

			Handler.ClientFindObjectWithID = [](FVersePredictsManagedObjectClient& Info) -> UObject*
			{
				UE::Net::FNetRefHandle PlayerInputHandle;
				Info.ManagedID << PlayerInputHandle;

				FString InputActionPath;
				Info.ManagedID << InputActionPath;

				UWorld* World = Info.WorldContext ? Info.WorldContext->GetWorld() : nullptr;
				if (!World || !PlayerInputHandle.IsValid() || InputActionPath.IsEmpty())
				{
					return nullptr;
				}

				UObjectReplicationBridge* Bridge = FindReplicationBridge(World);
				if (!Bridge)
				{
					return nullptr;
				}

				auto* PlayerInput = Cast<verse::player_input>(Bridge->GetReplicatedObject(PlayerInputHandle));
				if (!IsValid(PlayerInput))
				{
					return nullptr;
				}

				const UInputAction* InputAction = FindObject<UInputAction>(nullptr, *InputActionPath);
				if (!IsValid(InputAction))
				{
					return nullptr;
				}

				return PlayerInput->GetOrCreateInputEventsForClient(InputAction);
			};

			Handler.ClientIsObjectValid = [](const UObject* Obj, FVersePredictsManagedObjectClient&) -> bool
			{
				if (!IsValid(Obj))
				{
					return false;
				}
				const auto* Events = Cast<UVerseInputEventsBase>(Obj);
				if (!Events)
				{
					return false;
				}
				const auto* PlayerInput = Cast<verse::player_input>(Events->GetOuter());
				return IsValid(PlayerInput);
			};
		});
	}
}

/**
 * This is the C++ module for the "VerseInput" module.
 * This module contains the native C++ implementation of input in Verse
 * and the generated Verse Types from the *.native.verse files for the
 * "Verse.org/Input" module.
 */
class FVerseInputModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		VerseInputModule_Internal::RegisterPredictsTypes();
	}
};

IMPLEMENT_MODULE(FVerseInputModule, VerseInput)
