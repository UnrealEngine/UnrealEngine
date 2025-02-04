// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceFactory.h"

class FGenericArchiveCaptureSourceFactory final : public FCaptureSourceFactory
{
public:

	static const FString Id;
	static const FText Name;

	static const FString StoragePath;

	FGenericArchiveCaptureSourceFactory();

	virtual FText GetCaptureSourceFactoryName() const override;
	virtual FString GetCaptureSourceFactoryId() const override;

	virtual bool IsDiscoverable() const;

private:
	virtual void DiscoverImpl(FDiscoverCallback InCallback, FCaptureVoidResult& OutResult) override;

	virtual FCaptureSourceResult CreateCaptureSourceImpl(const FString& InName, const TMap<FString, FPropertyValue>& InCreationParamsValue) override;
	virtual void CreateCaptureSourceDescriptorImpl(FCaptureSourceDescriptor& OutDescriptor) const override;

};