// Copyright Epic Games, Inc. All Rights Reserved.

#include "Live/GenericCPSCaptureSourceFactory.h"

#include "Live/GenericCPSCaptureSource.h"

const FString FGenericCPSCaptureSourceFactory::Id = TEXT("GenericCPSCaptureSource");
const FText FGenericCPSCaptureSourceFactory::Name = NSLOCTEXT("GenericCPSCaptureSourceFactory", "FactoryName", "Generic CPS");

const FString FGenericCPSCaptureSourceFactory::IpAddress = TEXT("IpAddress");
const FString FGenericCPSCaptureSourceFactory::Port = TEXT("Port");

FGenericCPSCaptureSourceFactory::FGenericCPSCaptureSourceFactory() = default;

FText FGenericCPSCaptureSourceFactory::GetCaptureSourceFactoryName() const
{
	return Name;
}

FString FGenericCPSCaptureSourceFactory::GetCaptureSourceFactoryId() const
{
	return Id;
}

bool FGenericCPSCaptureSourceFactory::IsDiscoverable() const
{
	return true;
}

void FGenericCPSCaptureSourceFactory::DiscoverImpl(FDiscoverCallback InCallback, FCaptureVoidResult& OutResult)
{
}

FGenericCPSCaptureSourceFactory::FCaptureSourceResult
FGenericCPSCaptureSourceFactory::CreateCaptureSourceImpl(const FString& InName, const TMap<FString, FPropertyValue>& InCreationParamsValue)
{
	if (InCreationParamsValue.Num() != 2)
	{
		return MakeError(FCaptureSourceError(ECaptureSourceError::MissingArgument));
	}

	if (!InCreationParamsValue.Contains(IpAddress) || !InCreationParamsValue.Contains(Port))
	{
		return MakeError(FCaptureSourceError(ECaptureSourceError::MissingArgument));
	}

	FString IpAddressValue = InCreationParamsValue[IpAddress].Get<FString>();
	uint16 PortValue = static_cast<uint16>(InCreationParamsValue[Port].Get<int64>());

	TUniquePtr<FGenericCPSCaptureSource> Source = MakeUnique<FGenericCPSCaptureSource>(InName, IpAddressValue, PortValue);

	Source->SetCreationParams(InCreationParamsValue);

	return MakeValue(MoveTemp(Source));
}

void FGenericCPSCaptureSourceFactory::CreateCaptureSourceDescriptorImpl(FCaptureSourceDescriptor& OutDescriptor) const
{
	OutDescriptor.SetDiscoverable(true);

	OutDescriptor.AddCreationParam(FPropertyDesc(IpAddress, FPropertyDesc::EType::String));
	OutDescriptor.AddCreationParam(FPropertyDesc(Port, FPropertyDesc::EType::Number));
}