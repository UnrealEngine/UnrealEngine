// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Iris/DataStream/DataStream.h"
#include "Iris/ReplicationSystem/ChunkedDataStream/ChunkedDataStream.h"
#include "UObject/NameTypes.h"
#include "VersePredictsTransport.h"

#include "VersePredictsDataStreams.generated.h"

class UNetConnection;

namespace UE::VersePredicts
{
	inline constexpr FLazyName DefinitionsDataStreamName("VersePredictsDefs");
	inline constexpr FLazyName FieldsDataStreamName("VersePredictsFields");

	/** The net connection a data stream runs on, or nullptr once it is gone. */
	UNetConnection* GetDataStreamNetConnection(const UDataStream::FInitParameters& Params);
}

/** Reliable, ordered <predicts> definitions (strings, classes, object headers, functions, dead cells, relevancy) for one connection. */
UCLASS()
class UVersePredictsDefinitionsDataStream final : public UChunkedDataStream
{
	GENERATED_BODY()

public:
	/** Server: sends nothing more, not even payloads already queued or in flight, so the stream can close at once. */
	void AbandonQueuedPayloads() { bAbandoned = true; }

protected:
	virtual void Init(const UDataStream::FInitParameters& Params) override;
	virtual void Update(const FUpdateParameters& Params) override;
	virtual EWriteResult BeginWrite(const FBeginWriteParameters& Params) override;
	virtual EWriteResult WriteData(UE::Net::FNetSerializationContext& Context, FDataStreamRecord const*& OutRecord) override;
	virtual void ReadData(UE::Net::FNetSerializationContext& Context) override;
	virtual bool HasAcknowledgedAllReliableData() const override;

private:
	void DispatchReceivedDefinitions();

	bool bIsServer = false;
	bool bAbandoned = false;
};

/** Latest-value <predicts> field state for one connection: a lost packet's fields are sent again with their current value, never queued behind newer ones. */
UCLASS()
class UVersePredictsFieldDataStream final : public UDataStream
{
	GENERATED_BODY()

protected:
	virtual void Init(const UDataStream::FInitParameters& Params) override;
	virtual EWriteResult BeginWrite(const FBeginWriteParameters& Params) override;
	virtual EWriteResult WriteData(UE::Net::FNetSerializationContext& Context, FDataStreamRecord const*& OutRecord) override;
	virtual void ReadData(UE::Net::FNetSerializationContext& Context) override;
	virtual void ProcessPacketDeliveryStatus(UE::Net::EPacketDeliveryStatus Status, FDataStreamRecord const* Record) override;
	virtual bool HasAcknowledgedAllReliableData() const override;

private:
	static constexpr uint32 PacketByteCountBits = 16U;

	TArray<uint8> PacketBytes;
	TArray<uint32> PacketWords;
	UE::VersePredicts::FClientFieldPacketBuffers ClientFieldBuffers;
	uint32 MaxPacketsThisBatch = 1U;
	uint32 PacketsWrittenThisBatch = 0U;
	/** Fields go in the other streams' packets (Full) and in the independent streams' own packets, not in PostTickDispatch or debug packets. */
	bool bWritesThisBatch = false;
	bool bIsServer = false;
};
