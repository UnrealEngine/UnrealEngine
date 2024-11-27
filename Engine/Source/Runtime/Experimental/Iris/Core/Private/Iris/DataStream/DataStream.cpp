// Copyright Epic Games, Inc. All Rights Reserved.

#include "Iris/DataStream/DataStream.h"

UDataStream::~UDataStream()
{
}

UDataStream::EWriteResult UDataStream::BeginWrite(const FBeginWriteParameters& Params)
{
	return EWriteResult::HasMoreData;
}

void UDataStream::EndWrite()
{
}

void UDataStream::Init(const FInitParameters& Params)
{
}

void UDataStream::Deinit()
{
}

const TCHAR* LexToString(const UDataStream::EDataStreamState State)
{
	static const TCHAR* Names[] = {
		TEXT("Invalid"),
		TEXT("PendingCreate"),
		TEXT("WaitOnCreateConfirmation"),
		TEXT("Open"),
		TEXT("PendingClose"),
		TEXT("WaitOnCloseConfirmation"),
	};
	static_assert(UE_ARRAY_COUNT(Names) == uint32(UDataStream::EDataStreamState::Count), "Missing names for one or more values of EDataStreamState.");

	return State < UDataStream::EDataStreamState::Count ? Names[(uint32)State] : TEXT("");
}
