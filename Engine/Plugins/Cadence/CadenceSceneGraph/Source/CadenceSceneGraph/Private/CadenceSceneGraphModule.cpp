// Copyright Epic Games, Inc. All Rights Reserved.

#include "CadencePossessedInputComponent.h"
#include "CadencePossessedInputSubsystem.h"
#include "Engine/World.h"
#include "InputAction.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "IVersePredictsModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "VerseInputEventsBase.h"
#include "VersePredictsTypes.h"

#include "CadenceSceneGraph.gen.ipp"

namespace UE::CadenceSceneGraph::Private
{
	static UObjectReplicationBridge* FindReplicationBridge(UWorld* World)
	{
		UReplicationSystem* RepSystem = World ? UE::Net::FReplicationSystemUtil::GetReplicationSystem(World) : nullptr;
		return RepSystem ? RepSystem->GetReplicationBridgeAs<UObjectReplicationBridge>() : nullptr;
	}

	static UE::Net::FNetRefHandle FindNetRefHandle(UObject* Obj, UWorld* World)
	{
		UObjectReplicationBridge* Bridge = Obj ? FindReplicationBridge(World) : nullptr;
		return Bridge ? Bridge->GetReplicatedRefHandle(Obj) : UE::Net::FNetRefHandle{};
	}

	/** The possessed_input_component Events is outered to (its content scope at construction), or nullptr. */
	static verse::possessed_input_component* ResolveOwningPossessedInput(const UVerseInputEventsBase* Events)
	{
		return Events ? Cast<verse::possessed_input_component>(Events->GetOuter()) : nullptr;
	}

	/** Entity-scoped events: identity = (host possessed_input_component net handle, InputAction path), relevant wherever the host replicates, so observers of another player's entity get its handlers too. */
	static void RegisterPossessedInputPredictsHandler()
	{
		VersePredicts().WithManagedObjectHandler(TEXT("Cadence:possessed_input_events"),
			[](FVersePredictsManagedObjectHandler& Handler)
		{
			Handler.ServerClaimObject = [](UObject* Obj) -> bool
			{
				UVerseInputEventsBase* Events = Cast<UVerseInputEventsBase>(Obj);
				return Events && ResolveOwningPossessedInput(Events) != nullptr;
			};

			Handler.ServerGetObjectID = [](UObject* Obj, FVersePredictsManagedObjectServer& Info)
			{
				UVerseInputEventsBase* Events = CastChecked<UVerseInputEventsBase>(Obj);
				verse::possessed_input_component* Host = ResolveOwningPossessedInput(Events);
				check(Host);

				UE::Net::FNetRefHandle HostHandle = FindNetRefHandle(Host, Host->GetWorld());
				Info.ManagedID << HostHandle;

				const UInputAction* InputAction = Events->GetAssociatedInputAction();
				FString InputActionPath = InputAction ? InputAction->GetPathName() : FString();
				Info.ManagedID << InputActionPath;
			};

			/** Pending until the host has a net handle, so no client is sent the events before it can resolve their host. */
			Handler.ServerGetIrisRelevancyInfo = [](UObject* Obj) -> FIrisRelevancyInfo
			{
				UVerseInputEventsBase* Events = Cast<UVerseInputEventsBase>(Obj);
				verse::possessed_input_component* Host = Events ? ResolveOwningPossessedInput(Events) : nullptr;
				if (Host == nullptr || !FindNetRefHandle(Host, Host->GetWorld()).IsValid())
				{
					return { FIrisRelevancyInfo::EStatus::Pending };
				}

				return { FIrisRelevancyInfo::EStatus::Tracked, Host };
			};

			Handler.ClientFindObjectWithID = [](FVersePredictsManagedObjectClient& Info) -> UObject*
			{
				UE::Net::FNetRefHandle HostHandle;
				Info.ManagedID << HostHandle;

				FString InputActionPath;
				Info.ManagedID << InputActionPath;

				UWorld* World = Info.WorldContext ? Info.WorldContext->GetWorld() : nullptr;
				UObjectReplicationBridge* Bridge = FindReplicationBridge(World);
				UCadencePossessedInputSubsystem* Subsystem = World ? World->GetSubsystem<UCadencePossessedInputSubsystem>() : nullptr;
				if (!Bridge || !Subsystem || !HostHandle.IsValid() || InputActionPath.IsEmpty())
				{
					return nullptr;
				}

				verse::possessed_input_component* Host = Cast<verse::possessed_input_component>(Bridge->GetReplicatedObject(HostHandle));
				const UInputAction* InputAction = FindObject<UInputAction>(nullptr, *InputActionPath);
				if (!IsValid(Host) || !IsValid(InputAction))
				{
					return nullptr;
				}

				return Subsystem->GetOrCreateClientEvents(Host, InputAction);
			};

			Handler.ClientIsObjectValid = [](const UObject* Obj, FVersePredictsManagedObjectClient&) -> bool
			{
				const UVerseInputEventsBase* Events = Cast<UVerseInputEventsBase>(Obj);
				return IsValid(Obj) && Events && IsValid(ResolveOwningPossessedInput(Events));
			};
		});
	}
}

class FCadenceSceneGraphModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::CadenceSceneGraph::Private::RegisterPossessedInputPredictsHandler();
	}
};

IMPLEMENT_MODULE(FCadenceSceneGraphModule, CadenceSceneGraph)
