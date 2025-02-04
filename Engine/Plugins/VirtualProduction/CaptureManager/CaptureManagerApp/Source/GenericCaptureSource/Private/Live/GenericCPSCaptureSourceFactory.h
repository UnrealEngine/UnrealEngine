// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceFactory.h"

class FGenericCPSCaptureSourceFactory final : public FCaptureSourceFactory
{
public:

	static const FString Id;
	static const FText Name;

	static const FString IpAddress;
	static const FString Port;

	FGenericCPSCaptureSourceFactory();

	virtual FText GetCaptureSourceFactoryName() const override;
	virtual FString GetCaptureSourceFactoryId() const override;

	virtual bool IsDiscoverable() const override;

private:
	virtual void DiscoverImpl(FDiscoverCallback InCallback, FCaptureVoidResult& OutResult) override;

	virtual FCaptureSourceResult CreateCaptureSourceImpl(const FString& InName, const TMap<FString, FPropertyValue>& InCreationParamsValue) override;
	virtual void CreateCaptureSourceDescriptorImpl(FCaptureSourceDescriptor& OutDescriptor) const override;

};