// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLocalLiveLinkSubjectMonitorWidget.h"
#include "MetaHumanLocalLiveLinkSubjectSettings.h"
#include "MetaHumanLocalLiveLinkSubject.h"

#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "MetaHumanLocalLiveLinkSubjectMonitorWidget"



void SMetaHumanLocalLiveLinkSubjectMonitorWidget::Construct(const FArguments& InArgs, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	Info = SNew(STextBlock);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, 0, 0, 10)
		[
			Info.ToSharedRef()
		]
	];

	InSettings->UpdateDelegate.AddSP(this, &SMetaHumanLocalLiveLinkSubjectMonitorWidget::OnUpdate);
	InSettings->Subject->SendLatestUpdate();
}

void SMetaHumanLocalLiveLinkSubjectMonitorWidget::OnUpdate(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	// No need to ensure the update happens on EditorTick like in MHA since the problem that works around only 
	// effects in UEFN, and this code will never run in UEFN.

	check(IsInGameThread());

	const UE::MetaHuman::Pipeline::EPipelineExitStatus ExitStatus = InPipelineData->GetExitStatus();
	if (ExitStatus != UE::MetaHuman::Pipeline::EPipelineExitStatus::Unknown)
	{
		if (ExitStatus == UE::MetaHuman::Pipeline::EPipelineExitStatus::Ok || ExitStatus == UE::MetaHuman::Pipeline::EPipelineExitStatus::Aborted)
		{
			Info->SetText(FText());
		}
		else
		{
			Info->SetText(FText::FromString(InPipelineData->GetErrorNodeMessage()));
		}
	}
	else
	{
		FString InfoString;
		InfoString += FString::Printf(TEXT("Frame = %05d"), InPipelineData->GetFrameNumber());

		double Now = FPlatformTime::Seconds();

		if (FPSCount == 0)
		{
			FPSStart = Now;
		}

		FPSCount++;

		if (Now - FPSStart > 2)
		{
			FPS = (FPSCount - 1) / (Now - FPSStart);
			FPSCount = 0;
		}

		InfoString += TEXT("\nFPS = ");
		if (FPS > 0)
		{
			InfoString += FString::Printf(TEXT("%0.2f"), FPS);
		}
		else
		{
			InfoString += TEXT("Calculating...");
		}

		Info->SetText(FText::FromString(InfoString));
	}
}

#undef LOCTEXT_NAMESPACE
