// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceCapabilityProperty.h"

#include "Widgets/SCompoundWidget.h"

namespace UE::CaptureManager
{

using FOnCaptureSourceConfigured = TDelegate<void(FString, FString, TMap<FString, FPropertyValue>)>;

class CAPTURESOURCEFRAMEWORK_API SDefaultCaptureSourceCreator : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SDefaultCaptureSourceCreator)
		{
		}

		SLATE_ARGUMENT(FString, FactoryId)
		SLATE_ARGUMENT(TArray<FPropertyDesc>, CreationParams)
		SLATE_EVENT(FOnCaptureSourceConfigured, OnCaptureSourceConfigured)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	FString FactoryId;
	TArray<FPropertyDesc> CreationParams;
	FOnCaptureSourceConfigured OnCaptureSourceConfigured;

	FPropertyValue Name;
	TMap<FString, FPropertyValue> CreationParamValues;
};

}