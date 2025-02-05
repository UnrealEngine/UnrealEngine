// Copyright Epic Games, Inc. All Rights Reserved.

#include "Ingest/IngestCapability_ProcessHandle.h"

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"

FIngestCapability_Error::FIngestCapability_Error(ECode InCode, FString InMessage)
	: Code(InCode)
	, Message(MoveTemp(InMessage))
{
}

FIngestCapability_Error::ECode FIngestCapability_Error::GetCode() const
{
	return Code;
}

const FString& FIngestCapability_Error::GetMessage() const
{
	return Message;
}

UIngestCapability_ProcessHandle::UIngestCapability_ProcessHandle()
	: TakeId(INDEX_NONE)
	, Owner(nullptr)
{
}

void UIngestCapability_ProcessHandle::Initialize(int32 InTakeId, ILiveLinkDeviceCapability_Ingest* InOwner)
{
	TakeId = InTakeId;
	Owner = InOwner;
}

void UIngestCapability_ProcessHandle::Run(const UIngestCapability_Options* InIngestOptions)
{
	if (ensure(InIngestOptions))
	{
		Owner->RunIngestTakeAsync(TakeId, InIngestOptions);
	}
}

void UIngestCapability_ProcessHandle::Cancel()
{
	Owner->CancelIngest(TakeId);
}

bool UIngestCapability_ProcessResult::IsValid() const
{
	return Code == 0;
}

bool UIngestCapability_ProcessResult::IsError() const
{
	return !IsValid();
}

UIngestCapability_ProcessResult* UIngestCapability_ProcessResult::Success()
{
	return NewObject<UIngestCapability_ProcessResult>();
}

UIngestCapability_ProcessResult* UIngestCapability_ProcessResult::Error(FText InMessage, int32 InCode)
{
	UIngestCapability_ProcessResult* Result = NewObject<UIngestCapability_ProcessResult>();

	Result->Message = InMessage;
	Result->Code = InCode;
	
	return Result;
}
