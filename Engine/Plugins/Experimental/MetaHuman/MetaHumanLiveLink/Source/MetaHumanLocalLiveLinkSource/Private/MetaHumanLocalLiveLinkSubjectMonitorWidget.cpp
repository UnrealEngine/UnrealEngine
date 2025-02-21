// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLocalLiveLinkSubjectMonitorWidget.h"
#include "MetaHumanLocalLiveLinkSubjectSettings.h"
#include "MetaHumanLocalLiveLinkSubject.h"

#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "MetaHumanLocalLiveLinkSubjectMonitorWidget"



void SMetaHumanLocalLiveLinkSubjectMonitorWidget::Construct(const FArguments& InArgs, UMetaHumanLocalLiveLinkSubjectSettings* InSettings)
{
	Info = SNew(STextBlock);

	StateLED = SNew(STextBlock)
		.Font(FAppStyle::Get().GetFontStyle("FontAwesome.8"))
		.Text(FText::FromString(FString(TEXT("\xf111")))); // = FEditorFontGlyphs::Circle but that is an editor module and we need runtime

	StateLED->SetColorAndOpacity(StateColour);

	ChildSlot
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			Info.ToSharedRef()
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0, 0, 5, 0)
		[
			StateLED.ToSharedRef()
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
			Info->SetText(FText::FromString(FString::Printf(TEXT("State = Error (%s)"), *InPipelineData->GetErrorNodeMessage())));
			StateLED->SetColorAndOpacity(FColor::Red);
		}
	}
	else
	{
		FString InfoString;
		InfoString += FString::Printf(TEXT("State = %s"), *StateString);

		InfoString += ExtraInfo;

		InfoString += FString::Printf(TEXT("\nFrame = %05d"), InPipelineData->GetFrameNumber());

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

void SMetaHumanLocalLiveLinkSubjectMonitorWidget::SetState(const FString& InStateString, const FColor& InStateColour, const FString& InExtraInfo)
{
	StateString = InStateString;
	StateColour = InStateColour;
	ExtraInfo = InExtraInfo;

	StateLED->SetColorAndOpacity(StateColour);
}

#undef LOCTEXT_NAMESPACE
