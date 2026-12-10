// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Iris/DataStream/DataStream.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "DataStreamDefinitions.generated.h"

USTRUCT()
struct FDataStreamDefinition
{
	GENERATED_BODY()

	// Data stream identifier
	UPROPERTY()
	FName DataStreamName;

	// UClass name used to create the UDataStream
	UPROPERTY()
	FName ClassName;		

	// UClass used to create the UDataStream
	UPROPERTY()
	TObjectPtr<UClass> Class = nullptr;

	// Default send status when created.
	UPROPERTY()
	EDataStreamSendStatus DefaultSendStatus = EDataStreamSendStatus::Send;

	// Whether the DataStream should be auto created for each connection. If not then CreateStream need be called manually.
	UPROPERTY()
	bool bAutoCreate = false;

	// If bDynamicCreate is set to true we will reserve a slot for the stream allowing it to be openened and closed on demand
	UPROPERTY()
	bool bDynamicCreate = false;

	// Send on top of the connection's bandwidth limit, whatever the other streams send: the stream writes after every other stream into
	// what's left of each packet, then into packets of its own while it still has data, at a rate its rate group lowers on packet loss.
	// TEMP: independent bandwidth is an experiment for Verse <predicts> (SOL-10438), not the intended design for data stream rate control. Rate groups are
	// expected to get settings of their own and to work with the connection's congestion control; don't build on this one.
	UPROPERTY()
	bool bIndependentBandwidth = false;

	// Independent streams naming the same rate group share one send rate. None gives the stream a rate of its own.
	UPROPERTY()
	FName IndependentRateGroup;

	// Get the assigned stream index
	int32 GetStreamIndex() const;

private:
	friend class UDataStreamDefinitions;
	int32 StreamIndex = -1;
};

UCLASS(transient, config=Engine)
class UDataStreamDefinitions : public UObject
{
	GENERATED_BODY()

protected:
	UDataStreamDefinitions();

protected:
	friend class UDataStreamManager;

	void FixupDefinitions();
	const FDataStreamDefinition* FindDefinition(const FName Name) const;
	const FDataStreamDefinition* FindDefinition(int32 StreamIndex) const;
	static int32 GetStreamIndex(const FDataStreamDefinition& Definition);
	void GetStreamNamesToAutoCreateOrRegister(TArray<FName>& OutStreamNames) const;

private:
	UPROPERTY(Config)
	TArray<FDataStreamDefinition> DataStreamDefinitions;

	bool bFixupComplete;

// For testing purposes only
#if WITH_AUTOMATION_WORKER
public:
	inline TArray<FDataStreamDefinition>& ReadWriteDataStreamDefinitions() { return DataStreamDefinitions; }
	inline bool& ReadWriteFixupComplete() { return bFixupComplete; }
#endif
};
