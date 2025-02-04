// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceCapability.h"

#include "Widgets/SCompoundWidget.h"

namespace UE::CaptureManager
{

class CAPTURESOURCEFRAMEWORK_API SDefaultCaptureSourceCapabilityCreator : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SDefaultCaptureSourceCapabilityCreator)
		{
		}
		SLATE_ARGUMENT(FString, FactoryId)
		SLATE_ARGUMENT(FCaptureSourceCapability*, Capability)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	void HandlePropertyChangedEvent(TSharedPtr<const FCaptureEvent> InEvent);

	FString FactoryId;

	FCaptureSourceCapability* Capability;
	TMap<FString, FPropertyValue> PropertyValues;
};

}