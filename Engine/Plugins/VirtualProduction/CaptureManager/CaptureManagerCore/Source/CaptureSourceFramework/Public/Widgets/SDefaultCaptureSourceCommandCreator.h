// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceCapability.h"

#include "Widgets/SCompoundWidget.h"

namespace UE::CaptureManager
{

class CAPTURESOURCEFRAMEWORK_API SDefaultCaptureSourceCommandCreator : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SDefaultCaptureSourceCommandCreator)
		{
		}
		SLATE_ARGUMENT(FCaptureSourceCapability*, Capability)
		SLATE_ARGUMENT(FString, Name)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	FCommandDesc FindCommandDesc();

	FCaptureSourceCapability* Capability;

	FString Name;
	FCommandBase::FValues Params;
};

}