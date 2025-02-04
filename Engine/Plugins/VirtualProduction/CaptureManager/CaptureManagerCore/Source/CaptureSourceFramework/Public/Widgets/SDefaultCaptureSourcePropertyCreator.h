// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceCapability.h"

#include "Widgets/SCompoundWidget.h"

namespace UE::CaptureManager
{

class CAPTURESOURCEFRAMEWORK_API SDefaultCaptureSourcePropertyCreator : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SDefaultCaptureSourcePropertyCreator)
		{
		}
		SLATE_ARGUMENT(FCaptureSourceCapability*, Capability)
		SLATE_ARGUMENT(FString, Name)
		SLATE_ARGUMENT(FPropertyValue*, ValuePtr)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	FPropertyDesc FindPropertyDesc();

	FCaptureSourceCapability* Capability;

	FString Name;
	FPropertyValue* ValuePtr = nullptr;
	FPropertyValue Value;
};

}