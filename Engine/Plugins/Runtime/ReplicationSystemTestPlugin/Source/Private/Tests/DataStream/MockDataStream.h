// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Iris/DataStream/DataStream.h"
#include "Net/Core/Misc/ResizableCircularQueue.h"
#include "MockDataStream.generated.h"

UCLASS()
class UMockDataStream : public UDataStream 
{
	GENERATED_BODY()

public:
	struct FFunctionCallStatus
	{
		uint32 WriteDataCallCount;
		uint32 ReadDataCallCount;
		uint32 ProcessPacketDeliveryStatusCallCount;
		uint32 ProcessPacketDeliveryStatusMagicValue;
		uint32 UpdateCallCount;
		// The bits the last WriteData call could write, and wrote.
		uint32 WriteDataBitsAvailable;
		uint32 WriteDataBitsWritten;
		// The value the last ReadData call read, with bWriteDataWritesMagicValue.
		uint32 ReadDataMagicValue;
		// BeginWrite calls that returned data, and EndWrite calls.
		uint32 BeginWriteWithDataCallCount;
		uint32 EndWriteCallCount;
	};

	struct FFunctionCallSetup
	{
		// BeginWrite
		EWriteResult BeginWriteReturnValue = EWriteResult::HasMoreData;

		// WriteData
		EWriteResult WriteDataReturnValue;
		uint32 WriteDataBitCount;
		uint32 WriteDataRecordMagicValue;
		// Write every bit the stream is given, instead of WriteDataBitCount.
		bool bWriteDataFillsAvailableBits = false;
		// Write WriteDataRecordMagicValue, which ReadData reads back, instead of WriteDataBitCount.
		bool bWriteDataWritesMagicValue = false;
		// Like a chunked stream: with fewer bits than this available, write nothing and report more data.
		uint32 WriteDataMinBitsAvailable = 0U;

		// ReadData
		uint32 ReadDataBitCount;
	};

	inline void SetFunctionCallSetup(const FFunctionCallSetup& Setup) { CallSetup = Setup; }
	inline const FFunctionCallStatus& GetFunctionCallStatus() const { return CallStatus; }
	inline void ResetFunctionCallStatus() { CallStatus = FFunctionCallStatus({}); }

protected:
	virtual EWriteResult BeginWrite(const FBeginWriteParameters& Params) override;
	virtual void EndWrite() override;
	virtual EWriteResult WriteData(UE::Net::FNetSerializationContext& context, FDataStreamRecord const*& OutRecord) override;
	virtual void ReadData(UE::Net::FNetSerializationContext& context) override;
	virtual void ProcessPacketDeliveryStatus(UE::Net::EPacketDeliveryStatus Status, FDataStreamRecord const* Record) override;
	virtual bool HasAcknowledgedAllReliableData() const override;
	virtual void Update(const FUpdateParameters& Params) override;

private:
	struct FRecord : public FDataStreamRecord
	{
		uint32 MagicValue;
	};

	UMockDataStream();

	FFunctionCallStatus CallStatus;
	FFunctionCallSetup CallSetup;
	TResizableCircularQueue<FRecord, TFixedAllocator<256>> Records;
};
