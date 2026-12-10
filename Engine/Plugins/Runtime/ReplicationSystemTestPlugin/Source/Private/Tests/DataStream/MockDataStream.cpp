// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MockDataStream.h"
#include "Iris/Serialization/NetBitStreamReader.h"
#include "Iris/Serialization/NetBitStreamWriter.h"
#include "Iris/Serialization/NetSerializationContext.h"

UMockDataStream::UMockDataStream()
: UDataStream()
, CallStatus({})
, CallSetup({})
{
}

UDataStream::EWriteResult UMockDataStream::BeginWrite(const FBeginWriteParameters& Params)
{
	if (CallSetup.BeginWriteReturnValue != EWriteResult::NoData)
	{
		++CallStatus.BeginWriteWithDataCallCount;
	}
	return CallSetup.BeginWriteReturnValue;
}

void UMockDataStream::EndWrite()
{
	++CallStatus.EndWriteCallCount;
}

UDataStream::EWriteResult UMockDataStream::WriteData(UE::Net::FNetSerializationContext& Context, FDataStreamRecord const*& OutRecord)
{
	++CallStatus.WriteDataCallCount;

	UE::Net::FNetBitStreamWriter* Writer = Context.GetBitStreamWriter();
	CallStatus.WriteDataBitsAvailable = Writer->GetBitsLeft();
	CallStatus.WriteDataBitsWritten = 0U;
	if (Writer->GetBitsLeft() < CallSetup.WriteDataMinBitsAvailable)
	{
		return EWriteResult::HasMoreData;
	}
	if (CallSetup.bWriteDataWritesMagicValue)
	{
		Writer->WriteBits(CallSetup.WriteDataRecordMagicValue, 32U);
		CallStatus.WriteDataBitsWritten = 32U;
	}
	const uint32 BitCount = CallSetup.bWriteDataWritesMagicValue ? 0U : (CallSetup.bWriteDataFillsAvailableBits ? Writer->GetBitsLeft() : CallSetup.WriteDataBitCount);
	CallStatus.WriteDataBitsWritten += BitCount;
	if (BitCount > 0)
	{
		Writer->Seek(Writer->GetPosBits() + BitCount);
	}
	else if (CallSetup.bWriteDataFillsAvailableBits)
	{
		return EWriteResult::NoData;
	}

	if (CallSetup.WriteDataReturnValue != EWriteResult::NoData)
	{
		FRecord& Record = Records.Enqueue();
		Record.MagicValue = CallSetup.WriteDataRecordMagicValue;
		OutRecord = &Record;
	}

	return CallSetup.WriteDataReturnValue;
}

void UMockDataStream::ReadData(UE::Net::FNetSerializationContext& Context)
{
	++CallStatus.ReadDataCallCount;

	UE::Net::FNetBitStreamReader* Reader = Context.GetBitStreamReader();
	if (CallSetup.bWriteDataWritesMagicValue)
	{
		CallStatus.ReadDataMagicValue = Reader->ReadBits(32U);
	}
	else if (CallSetup.ReadDataBitCount > 0)
	{
		Reader->Seek(Reader->GetPosBits() + CallSetup.ReadDataBitCount);
	}
}

void UMockDataStream::ProcessPacketDeliveryStatus(UE::Net::EPacketDeliveryStatus Status, FDataStreamRecord const* InRecord)
{
	++CallStatus.ProcessPacketDeliveryStatusCallCount;

	check(InRecord != nullptr);
	const FRecord* Record = static_cast<const FRecord*>(InRecord);
	check(&Records.Peek() == Record);
	Records.Pop();
	CallStatus.ProcessPacketDeliveryStatusMagicValue = Record->MagicValue;
}

bool UMockDataStream::HasAcknowledgedAllReliableData() const
{
	return true;
}

void UMockDataStream::Update(const FUpdateParameters& Params)
{
	++CallStatus.UpdateCallCount;
}
