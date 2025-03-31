// Copyright Epic Games, Inc. All Rights Reserved.

#include "Ingest/LiveLinkDeviceCapability_Ingest.h"

#include "LiveLinkDevice.h"
#include "Widgets/Text/STextBlock.h"

SHeaderRow::FColumn::FArguments& ULiveLinkDeviceCapability_Ingest::GenerateHeaderForColumn(const FName InColumnId, SHeaderRow::FColumn::FArguments& InArgs)
{
	if (InColumnId == Column_IngestSupport)
	{
		return InArgs.DefaultLabel(FText::FromString("Ingest"))
			.DefaultTooltip(FText::FromString("Device supports ingest"))
			.FillSized(30.0f);
	}

	return Super::GenerateHeaderForColumn(InColumnId, InArgs);
}

TSharedPtr<SWidget> ULiveLinkDeviceCapability_Ingest::GenerateWidgetForColumn(const FName InColumnId, const FLiveLinkDeviceWidgetArguments& InArgs, ULiveLinkDevice* InDevice)
{
	return SNew(STextBlock)
		.Text_Lambda(
			[WeakDevice = TWeakObjectPtr<ULiveLinkDevice>(InDevice)]
			()
			{
				if (ULiveLinkDevice* Device = WeakDevice.Get())
				{
					const bool bDeviceSupportsIngest = Device->Implements<ULiveLinkDeviceCapability_Ingest>();
					if (bDeviceSupportsIngest)
					{
						return FText::FromString(TEXT("Y"));
					}
				}

				return FText::FromString(TEXT("N"));
			}
		);
}

ILiveLinkDeviceCapability_Ingest::ILiveLinkDeviceCapability_Ingest()
{
	RegisterEvent(FString(FIngestCapability_TakeAddedEvent::Name));
	RegisterEvent(FString(FIngestCapability_TakeUpdatedEvent::Name));
	RegisterEvent(FString(FIngestCapability_TakeRemovedEvent::Name));
}

UIngestCapability_ProcessHandle* ILiveLinkDeviceCapability_Ingest::PrepareIngestProcess_Implementation(int32 InTakeId)
{
	TStrongObjectPtr<UIngestCapability_ProcessHandle> IngestProcess = CreateIngestProcessHandle(InTakeId, this);

	UIngestCapability_ProcessHandle* ReturnValue = IngestProcess.Get();

	FScopeLock Lock(&IngestProcessMutex);
	IngestProcessHandles.Add(InTakeId, MoveTemp(IngestProcess));

	return ReturnValue;
}

UIngestCapability_TakeInformation* ILiveLinkDeviceCapability_Ingest::GetTakeInformation_Implementation(int32 InTakeId) const
{
	TOptional<FTakeMetadata> TakeMetadataOpt = GetTakeMetadata(InTakeId);

	if (!TakeMetadataOpt.IsSet())
	{
		return nullptr;
	}

	FTakeMetadata TakeMetadata = TakeMetadataOpt.GetValue();

	UIngestCapability_TakeInformation* TakeInformation = 
		NewObject<UIngestCapability_TakeInformation>();

	TakeInformation->SlateName = TakeMetadata.Slate;
	TakeInformation->TakeNumber = TakeMetadata.TakeNumber;

	if (TakeMetadata.DateTime.IsSet())
	{
		TakeInformation->DateTime = TakeMetadata.DateTime.GetValue();
	}

	return TakeInformation;
}

TArray<int32> ILiveLinkDeviceCapability_Ingest::GetTakeIdentifiers_Implementation() const
{
	TArray<int32> TakeIdentifiers;

	FScopeLock Lock(&TakeMetadataMutex);
	TakeMetadataMap.GetKeys(TakeIdentifiers);

	return TakeIdentifiers;
}

UIngestCapability_UpdateTakeListCallback* ILiveLinkDeviceCapability_Ingest::CreateUpdateTakeListCallback_Implementation()
{
	UpdateTakeListCallback = TStrongObjectPtr(NewObject<UIngestCapability_UpdateTakeListCallback>());

	return UpdateTakeListCallback.Get();
}

void ILiveLinkDeviceCapability_Ingest::ExecuteProcessFinishedReporter(int32 InTakeIdentifier,
																	  TValueOrError<void, FIngestCapability_Error> InMaybeError)
{
	using namespace UE::CaptureManager;

	FScopeLock Lock(&IngestProcessMutex);
	TStrongObjectPtr<UIngestCapability_ProcessHandle>* IngestProcessHandlePtr = IngestProcessHandles.Find(InTakeIdentifier);
	if (!IngestProcessHandlePtr)
	{
		return;
	}

	TStrongObjectPtr<UIngestCapability_ProcessHandle> IngestProcessHandle = *IngestProcessHandlePtr;
	IngestProcessHandles.Remove(InTakeIdentifier);
	Lock.Unlock();

	UIngestCapability_ProcessResult* Result =
		UIngestCapability_ProcessResult::Success();

	if (InMaybeError.HasError())
	{
		FIngestCapability_Error Error = InMaybeError.GetError();
		Result->Code = static_cast<int32>(Error.GetCode());
		Result->Message = FText::FromString(Error.GetMessage());
	}

	IngestProcessHandle->ProcessFinishedReporterDynamic.ExecuteIfBound(InTakeIdentifier, Result);
	IngestProcessHandle->ProcessFinishedReporter(InTakeIdentifier, MoveTemp(InMaybeError));	
}

void ILiveLinkDeviceCapability_Ingest::ExecuteProcessProgressReporter(int32 InTakeIdentifier, double InProgress)
{
	FScopeLock Lock(&IngestProcessMutex);
	TStrongObjectPtr<UIngestCapability_ProcessHandle>* IngestProcessHandlePtr = IngestProcessHandles.Find(InTakeIdentifier);
	if (!IngestProcessHandlePtr)
	{
		return;
	}

	TStrongObjectPtr<UIngestCapability_ProcessHandle> IngestProcessHandle = *IngestProcessHandlePtr;
	Lock.Unlock();

	IngestProcessHandle->ProcessProgressReporterDynamic.ExecuteIfBound(InTakeIdentifier, InProgress);
	IngestProcessHandle->ProcessProgressReporter(InTakeIdentifier, InProgress);
}

void ILiveLinkDeviceCapability_Ingest::ExecuteUpdateTakeListCallback(const TArray<int32>& InTakeIdentifiers)
{
	if (ensure(UpdateTakeListCallback))
	{
		UpdateTakeListCallback->DynamicCallback.ExecuteIfBound(InTakeIdentifiers);
		UpdateTakeListCallback->Callback(InTakeIdentifiers);
	}

	UpdateTakeListCallback = nullptr;
}

int32 ILiveLinkDeviceCapability_Ingest::AddTake(FTakeMetadata InTakeMetadata)
{
	int32 NewTakeId = CurrentTakeId.fetch_add(1);

	FScopeLock Lock(&TakeMetadataMutex);
	TakeMetadataMap.Add(NewTakeId, MoveTemp(InTakeMetadata));

	return NewTakeId;
}

void ILiveLinkDeviceCapability_Ingest::RemoveTake(int32 InTakeId)
{
	FScopeLock Lock(&TakeMetadataMutex);
	TakeMetadataMap.Remove(InTakeId);
}

void ILiveLinkDeviceCapability_Ingest::RemoveAllTakes()
{
	FScopeLock Lock(&TakeMetadataMutex);
	TakeMetadataMap.Empty();
}

bool ILiveLinkDeviceCapability_Ingest::UpdateTake(int32 InTakeId, FTakeMetadata InTakeMetadata)
{
	FScopeLock Lock(&TakeMetadataMutex);
	if (FTakeMetadata* TakeMetadata = TakeMetadataMap.Find(InTakeId))
	{
		*TakeMetadata = MoveTemp(InTakeMetadata);
		return true;
	}

	return false;
}

TOptional<FTakeMetadata> ILiveLinkDeviceCapability_Ingest::GetTakeMetadata(int32 InTakeId) const
{
	FScopeLock Lock(&TakeMetadataMutex);
	if (const FTakeMetadata* TakeMetadata = TakeMetadataMap.Find(InTakeId))
	{
		return *TakeMetadata;
	}

	return {};
}

TStrongObjectPtr<UIngestCapability_ProcessHandle> 
ILiveLinkDeviceCapability_Ingest::CreateIngestProcessHandle(int32 InTakeId, ILiveLinkDeviceCapability_Ingest* InOwner)
{
	TStrongObjectPtr<UIngestCapability_ProcessHandle> IngestProcessHandle(NewObject<UIngestCapability_ProcessHandle>());
	IngestProcessHandle->Initialize(InTakeId, InOwner);

	return IngestProcessHandle;
}