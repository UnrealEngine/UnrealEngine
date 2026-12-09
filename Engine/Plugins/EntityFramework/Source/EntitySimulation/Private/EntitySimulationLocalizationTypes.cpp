// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySimulationLocalizationTypes.h"

#include "Agent/LocalizableMessageParameterAgent.h"
#include "Agent/VerseAgent.h"
#include "EntityWorldHelpers.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerState.h"
#include "IVerseModule.h"
#include "Localization/VerseLocalizationProcessor.h"
#include "UnrealEngine.h"
#include "Engine/NetDriver.h"
#include "Engine/PackageMapClient.h"
#include "GameFramework/Pawn.h"

namespace verse
{
	namespace EntitySimulationLocalizationTypes
	{
		verse::FLocalizationProcessor::FScopedRegistrations RegisteredLocalizationTypes;

		static const UWorld* ResolveWorldForLocalization(const UObject* WorldContext)
		{
			if (const verse::entity* Entity = Cast<verse::entity>(WorldContext))
			{
				if (const UWorld* World = UE::EntityWorldHelpers::GetWorldFromEntity(Entity))
				{
					return World;
				}
			}

			return GEngine ? GEngine->GetWorldFromContextObject(WorldContext, EGetWorldErrorMode::LogAndReturnNull) : nullptr;
		}
	
		void Agent_SetToReplicatedValue(FLocalizableMessageParameterAgent& Dst, const localizable_agent& Src, const UObject* WorldContext)
		{
			if (!Src.Value.Get().IsInitialized())
			{
				return;
			}

			if (const AController* Controller = Src.Value->GetController())
			{
				if (Controller->PlayerState != nullptr && Controller->PlayerState->GetUniqueId().IsValid())
				{
					Dst.Value = Controller->PlayerState->GetUniqueId();
				}
				if (APawn* Pawn = Controller->GetPawn(); IsValid(Pawn))
				{
					if (const UWorld* World = ResolveWorldForLocalization(WorldContext))
					{
						if (const UNetDriver* NetDriver = World->GetNetDriver())
						{
							const FNetworkGUID NetworkGUID = NetDriver->GetNetGuidCache()->GetOrAssignNetGUID(Pawn);
							Dst.PawnNetGuid = NetworkGUID.ObjectId;
						}
					}
				}
			}
			else
			{
				// If no controller is present, we can fall back by just representing it by it's unique net id. 
				Dst.Value = Src.Value->GetNetId();
			}
		}
		void Agent_SetToMessage(localizable_agent& Dst, const FLocalizableMessageParameterAgent& Src, const UObject* WorldContext)
		{
			if (const UWorld* World = ResolveWorldForLocalization(WorldContext))
			{
				agent* Agent = nullptr;

				if (Src.Value.IsValid())
				{
					Agent = agent::GetAgentForNetId(World, Src.Value);
				}
				else if (Src.PawnNetGuid > 0)
				{
					if (const UNetDriver* NetDriver = World->GetNetDriver())
					{
						FNetworkGUID NetworkGUID;
						static_assert(sizeof(NetworkGUID) == sizeof(Src.PawnNetGuid));
						NetworkGUID.ObjectId = Src.PawnNetGuid;
						const APawn* Pawn = Cast<APawn>(NetDriver->GetNetGuidCache()->GetObjectFromNetGUID(NetworkGUID, false));
						if (Pawn)
						{
							Agent = agent::GetAgentForController(World, Pawn->GetController());
						}
					}
				}

				if (!Agent)
				{
					// Dst must be initialized with some non null agent
					Agent = NewObject<agent>();
				}

				Dst.Value.Init(Agent, &Dst);
			}
		}

		void RegisterTypes()
		{
			IVerseModule& VerseModule = IVerseModule::Get();
			verse::FLocalizationProcessor& Processor = VerseModule.GetLocalizationProcessor();

			Processor.RegisterLocalizableType<localizable_agent, FLocalizableMessageParameterAgent>(&Agent_SetToReplicatedValue,&Agent_SetToMessage,RegisteredLocalizationTypes);
		}

		void UnregisterTypes()
		{
			IVerseModule& VerseModule = IVerseModule::Get();
			verse::FLocalizationProcessor& Processor = VerseModule.GetLocalizationProcessor();

			Processor.UnregisterLocalizableTypes(RegisteredLocalizationTypes);
		}
	}
}
