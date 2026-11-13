// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Modules/ModuleManager.h"
#include "VersePredictsDataStreams.h"
#include "VersePredictsTransport.h"

DEFINE_LOG_CATEGORY_STATIC(LogVersePredictsIris, Log, All);

namespace UE::VersePredicts::Private
{
	static UReplicationSystem* GetConnectionReplicationSystem(UNetConnection& Connection, uint32& OutConnectionId)
	{
		UNetDriver* Driver = Connection.GetDriver();
		UReplicationSystem* ReplicationSystem = Driver ? Driver->GetReplicationSystem() : nullptr;
		OutConnectionId = Connection.GetConnectionHandle().GetParentConnectionId();
		return ReplicationSystem;
	}

	class FIrisStreamTransport final : public IVersePredictsStreamTransport
	{
	public:
		virtual bool ServerOpenStreams(UNetConnection& Connection) override
		{
			uint32 ConnectionId = 0;
			UReplicationSystem* ReplicationSystem = GetConnectionReplicationSystem(Connection, ConnectionId);
			if (!ReplicationSystem
				|| !ReplicationSystem->IsKnownDataStreamDefinition(DefinitionsDataStreamName)
				|| !ReplicationSystem->IsKnownDataStreamDefinition(FieldsDataStreamName))
			{
				return false;
			}

			UDataStream* Definitions = ReplicationSystem->GetDataStream(ConnectionId, DefinitionsDataStreamName);
			if (!Definitions)
			{
				Definitions = ReplicationSystem->OpenDataStream(ConnectionId, DefinitionsDataStreamName);
			}
			UDataStream* Fields = ReplicationSystem->GetDataStream(ConnectionId, FieldsDataStreamName);
			if (!Fields)
			{
				Fields = ReplicationSystem->OpenDataStream(ConnectionId, FieldsDataStreamName);
			}
			if (Definitions && Fields)
			{
				return true;
			}
			if (Definitions)
			{
				ReplicationSystem->CloseDataStream(ConnectionId, DefinitionsDataStreamName);
			}
			if (Fields)
			{
				ReplicationSystem->CloseDataStream(ConnectionId, FieldsDataStreamName);
			}
			return false;
		}

		virtual bool ServerEnqueueDefinitions(UNetConnection& Connection, TArray64<uint8>&& Payload) override
		{
			uint32 ConnectionId = 0;
			UReplicationSystem* ReplicationSystem = GetConnectionReplicationSystem(Connection, ConnectionId);
			UVersePredictsDefinitionsDataStream* Definitions = ReplicationSystem
				? Cast<UVersePredictsDefinitionsDataStream>(ReplicationSystem->GetDataStream(ConnectionId, DefinitionsDataStreamName))
				: nullptr;
			return Definitions && Definitions->EnqueuePayload(MakeShared<TArray64<uint8>>(MoveTemp(Payload)));
		}

		virtual void ServerCloseStreams(UNetConnection& Connection) override
		{
			uint32 ConnectionId = 0;
			if (UReplicationSystem* ReplicationSystem = GetConnectionReplicationSystem(Connection, ConnectionId))
			{
				ReplicationSystem->CloseDataStream(ConnectionId, DefinitionsDataStreamName);
				ReplicationSystem->CloseDataStream(ConnectionId, FieldsDataStreamName);
			}
		}
	};
}

class FVersePredictsIrisModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		IModularFeatures::Get().RegisterModularFeature(IVersePredictsStreamTransport::GetModularFeatureName(), &Transport);
	}

	virtual void ShutdownModule() override
	{
		IModularFeatures::Get().UnregisterModularFeature(IVersePredictsStreamTransport::GetModularFeatureName(), &Transport);
	}

private:
	UE::VersePredicts::Private::FIrisStreamTransport Transport;
};

IMPLEMENT_MODULE(FVersePredictsIrisModule, VersePredictsIris)
