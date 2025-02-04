// Copyright Epic Games, Inc. All Rights Reserved.

#include "Capabilities/IngestCapability.h"

namespace UE::CaptureManager
{

FIngestCapabilityError::FIngestCapabilityError(ECode InCode, FString InMessage)
	: Code(InCode)
	, Message(MoveTemp(InMessage))
{
}

FIngestCapabilityError::ECode FIngestCapabilityError::GetCode() const
{
	return Code;
}

const FString& FIngestCapabilityError::GetMessage() const
{
	return Message;
}

const FString FIngestCapabilityBase::Name = TEXT("Ingest");
const FString FIngestCapabilityBase::CancelCmd = TEXT("Cancel");

const FString FIngestCapabilityBase::Id = TEXT("Id");

FIngestCapabilityBase::FIngestCapabilityBase()
	: FCaptureSourceCapability(Name)
{
	AddCommand(FCommandDesc(FImportTakeCmd::Name,
							{
								FPropertyDesc(Id, FPropertyDesc::EType::Number),
							}));
	AddCommand(FCommandDesc(FUpdateTakeListCmd::Name, {}));

	AddCommand(FCommandDesc(CancelCmd,
							{
								FPropertyDesc(Id, FPropertyDesc::EType::Number)
							}));

	AddEvent(FEventDesc(FTakeAddedEvent::Name,
						{
							FPropertyDesc(Id, FPropertyDesc::EType::Number)
						}));
	AddEvent(FEventDesc(FTakeRemovedEvent::Name,
						{
							FPropertyDesc(Id, FPropertyDesc::EType::Number)
						}));
	AddEvent(FEventDesc(FTakeUpdatedEvent::Name,
			 {
				 FPropertyDesc(Id, FPropertyDesc::EType::Number)
			 }));
}

FIngestCapabilityBase::FTakeProcessHandle::FTakeProcessHandle(FIngestCapabilityBase* InOwner, FTakeId InId)
	: Owner(InOwner)
	, Id(InId)
{
}

FTakeId FIngestCapabilityBase::AddTakeMetadata(FTakeMetadata InTakeInfo)
{
	FScopeLock Lock(&Mutex);

	FTakeId TakeId = CurrentTakeId++;
	Takes.Emplace(TakeId, MoveTemp(InTakeInfo));

	return TakeId;
}

void FIngestCapabilityBase::RemoveTakeMetadata(FTakeId InTakeId)
{
	FScopeLock Lock(&Mutex);
	Takes.Remove(InTakeId);
}

void FIngestCapabilityBase::UpdateTakeMetadata(FTakeId InTakeId, FTakeMetadata InTakeInfo)
{
	FScopeLock Lock(&Mutex);
	if (FTakeMetadata* TakeMetadata = Takes.Find(InTakeId))
	{
		*TakeMetadata = MoveTemp(InTakeInfo);
	}
}

TOptional<FTakeMetadata> FIngestCapabilityBase::GetTakeMetadata(FTakeId InTakeId) const
{
	FScopeLock Lock(&Mutex);
	if (const FTakeMetadata* TakeMetadata = Takes.Find(InTakeId))
	{
		return *TakeMetadata;
	}

	return {};
}

TArray<FTakeId> FIngestCapabilityBase::GetTakeIds() const
{
	FScopeLock Lock(&Mutex);

	TArray<FTakeId> TakeIds;
	Takes.GetKeys(TakeIds);

	return TakeIds;
}

void FIngestCapabilityBase::PublishTakeAddedEvent(FTakeId InTakeId)
{
	PublishEvent<FTakeAddedEvent>(InTakeId);
}

void FIngestCapabilityBase::PublishTakeUpdatedEvent(FTakeId InTakeId)
{
	PublishEvent<FTakeUpdatedEvent>(InTakeId);
}

void FIngestCapabilityBase::PublishTakeRemovedEvent(FTakeId InTakeId)
{
	PublishEvent<FTakeRemovedEvent>(InTakeId);
}

void FIngestCapabilityBase::FTakeProcessHandle::Cancel()
{
	Owner->Cancel(Id);
}

const FString FTakeAddedEvent::Name = TEXT("TakeAdded");
const FString FTakeUpdatedEvent::Name = TEXT("TakeUpdated");
const FString FTakeRemovedEvent::Name = TEXT("TakeRemoved");

const FString FImportTakeCmd::Name = TEXT("ImportTake");
FImportTakeCmd::FImportTakeCmd(FIngestOptions InIngestOptions,
							   FProcessProgressReporter InProgressReporter,
							   FProcessFinished InProcessFinished)
	: FCommandBase(Name)
	, IngestOptions(MoveTemp(InIngestOptions))
	, ProgressReporter(MoveTemp(InProgressReporter))
	, ProcessFinished(MoveTemp(InProcessFinished))
{
}

const FString FUpdateTakeListCmd::Name = TEXT("UpdateTakeList");
FUpdateTakeListCmd::FUpdateTakeListCmd(FCallback InCallback)
	: FCommandBase(Name)
	, Callback(MoveTemp(InCallback))
{
}

FIngestCapability::FIngestCapability()
{
}

FIngestCapability::FTakeProcessHandle FIngestCapability::ImportTakeAsync(FTakeId InTakeId,
																		 FIngestOptions InIngestOptions,
																		 FImportTakeCmd::FProcessFinished InProcessFinished,
																		 FImportTakeCmd::FProcessProgressReporter InProcessProgressReported)
{
	TSharedPtr<FImportTakeCmd> InCommand = MakeShared<FImportTakeCmd>(MoveTemp(InIngestOptions),
																	  MoveTemp(InProcessProgressReported),
																	  MoveTemp(InProcessFinished));

	InCommand->AddParamValue(Id, MakePropertyValue<int64>(InTakeId));

	AsyncTask(ENamedThreads::AnyThread, [this, Command = MoveTemp(InCommand)]() mutable
	{
		ExecuteCommand(MoveTemp(Command));
	});

	return FTakeProcessHandle(this, InTakeId);
}

void FIngestCapability::UpdateTakeListAsync(FUpdateTakeListCmd::FCallback InUpdateTakeListCallback)
{
	{
		FScopeLock Lock(&Mutex);
		Takes.Empty();
	}

	AsyncTask(ENamedThreads::AnyThread, [this, Callback = MoveTemp(InUpdateTakeListCallback)]() mutable
	{
		ExecuteCommand(MakeShared<FUpdateTakeListCmd>(MoveTemp(Callback)));
	});
}

void FIngestCapability::Cancel(FTakeId InTakeId)
{
	TSharedPtr<FCommandBase> InCommand = MakeShared<FCommandBase>(CancelCmd);

	InCommand->AddParamValue(Id, MakePropertyValue<int64>(InTakeId));

	ExecuteCommand(MoveTemp(InCommand));
}

void FIngestCapability::SetImportTakeHandler(FCommandHandler InCommandHandler)
{
	SetCommandHandler(FImportTakeCmd::Name, MoveTemp(InCommandHandler));
}

void FIngestCapability::SetUpdateTakeListHandler(FCommandHandler InCommandHandler)
{
	SetCommandHandler(FUpdateTakeListCmd::Name, MoveTemp(InCommandHandler));
}

void FIngestCapability::SetCancelHandler(FCommandHandler InCommandHandler)
{
	SetCommandHandler(CancelCmd, MoveTemp(InCommandHandler));
}

}