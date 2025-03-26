// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanLocalLiveLinkSubjectSettings.h"

#include "Pipeline/PipelineData.h"

#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"



class METAHUMANLOCALLIVELINKSOURCE_API SMetaHumanLocalLiveLinkSubjectMonitorWidget : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SMetaHumanLocalLiveLinkSubjectMonitorWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMetaHumanLocalLiveLinkSubjectSettings* InSettings);

	void SetState(const FString& InStateString, const FColor& InStateColour, const FString& InExtraInfo);

private:

	void OnUpdate(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData);

	TSharedPtr<STextBlock> Info;
	TSharedPtr<STextBlock> StateLED;

	FString StateString = "OK";
	FColor StateColour = FColor::Green;
	FString ExtraInfo;

	float FPS = -1;
	int32 FPSCount = 0;
	double FPSStart = 0;
};
