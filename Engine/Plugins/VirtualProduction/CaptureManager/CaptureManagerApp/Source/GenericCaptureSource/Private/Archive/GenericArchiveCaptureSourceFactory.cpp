// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericArchiveCaptureSourceFactory.h"

#include "GenericArchiveCaptureSource.h"

const FString FGenericArchiveCaptureSourceFactory::Id = TEXT("GenericArchiveCaptureSource");
const FText FGenericArchiveCaptureSourceFactory::Name = NSLOCTEXT("GenericArchiveCaptureSourceFactory", "FactoryName", "Generic Archive");

const FString FGenericArchiveCaptureSourceFactory::StoragePath = TEXT("StoragePath");

FGenericArchiveCaptureSourceFactory::FGenericArchiveCaptureSourceFactory() = default;

FText FGenericArchiveCaptureSourceFactory::GetCaptureSourceFactoryName() const
{
	return Name;
}

FString FGenericArchiveCaptureSourceFactory::GetCaptureSourceFactoryId() const
{
	return Id;
}

bool FGenericArchiveCaptureSourceFactory::IsDiscoverable() const
{
	return false;
}

void FGenericArchiveCaptureSourceFactory::DiscoverImpl(FDiscoverCallback InCallback, FCaptureVoidResult& OutResult)
{
}

FGenericArchiveCaptureSourceFactory::FCaptureSourceResult
FGenericArchiveCaptureSourceFactory::CreateCaptureSourceImpl(const FString& InName, const TMap<FString, FPropertyValue>& InCreationParamsValue)
{
	if (InCreationParamsValue.Num() != 1)
	{
		return MakeError(FCaptureSourceError(ECaptureSourceError::MissingArgument));
	}

	if (!InCreationParamsValue.Contains(StoragePath))
	{
		return MakeError(FCaptureSourceError(ECaptureSourceError::MissingArgument));
	}

	FString StoragePathValue = InCreationParamsValue[StoragePath].Get<FString>();

	TUniquePtr<FGenericArchiveCaptureSource> Source = MakeUnique<FGenericArchiveCaptureSource>(InName, StoragePathValue);
	
	Source->SetCreationParams(InCreationParamsValue);

	return MakeValue(MoveTemp(Source));
}

void FGenericArchiveCaptureSourceFactory::CreateCaptureSourceDescriptorImpl(FCaptureSourceDescriptor& OutDescriptor) const
{
	OutDescriptor.SetDiscoverable(IsDiscoverable());

	OutDescriptor.AddCreationParam(FPropertyDesc(StoragePath, FPropertyDesc::EType::String));
}