// Copyright Epic Games, Inc. All Rights Reserved.

#include "SAnimGenEditorTraining.h"
#include "AnimGenEditorTraining.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "AnimGenEditorTraining"

namespace UE::AnimGen::Editor
{
	void STraining::Construct(const FArguments& InArgs, const TWeakPtr<ITrainingModel> InTrainingModel)
	{
		TrainingModel = InTrainingModel;

		ChildSlot
		[
			SNew(SVerticalBox)
				+SVerticalBox::Slot()
				.Padding(10.0f, 10.0f)
				.MaxHeight(30.0f)
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Center)
						.Padding(10.0f, 0.0f)
						.AutoWidth()
						[
							SNew(SButton)
								.Text(LOCTEXT("Retrain", "Retrain"))
								.IsEnabled_Lambda([this]() { return TrainingModel.IsValid() ? !TrainingModel.Pin()->IsTraining() : false;  })
								.OnClicked_Lambda([this]() { if (TrainingModel.IsValid()) { TrainingModel.Pin()->Retrain(); return FReply::Handled(); } return FReply::Unhandled(); })
						]
						+ SHorizontalBox::Slot()
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Center)
						.Padding(10.0f, 0.0f)
						.AutoWidth()
						[
							SNew(SButton)
								.Text(LOCTEXT("FineTune", "Fine Tune"))
								.Visibility_Lambda([this]() { return TrainingModel.Pin()->SupportsFinetune() ? EVisibility::Visible : EVisibility::Collapsed; })
								.IsEnabled_Lambda([this]() { return TrainingModel.IsValid() ? !TrainingModel.Pin()->IsTraining() && !TrainingModel.Pin()->IsEmpty() : false;  })
								.OnClicked_Lambda([this]() { if (TrainingModel.IsValid()) { TrainingModel.Pin()->FineTune(); return FReply::Handled(); } return FReply::Unhandled(); })
						]
						+ SHorizontalBox::Slot()
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Center)
						.Padding(10.0f, 0.0f)
						.AutoWidth()
						[
							SNew(SButton)
								.Text(LOCTEXT("Distill", "Distill"))
								.Visibility_Lambda([this]() { return TrainingModel.Pin()->SupportsDistill() ? EVisibility::Visible : EVisibility::Collapsed; })
								.IsEnabled_Lambda([this]() { return TrainingModel.IsValid() ? !TrainingModel.Pin()->IsTraining() && TrainingModel.Pin()->SupportsDistill() : false;  })
								.OnClicked_Lambda([this]() { if (TrainingModel.IsValid()) { TrainingModel.Pin()->Distill(); return FReply::Handled(); } return FReply::Unhandled(); })
						]
						+ SHorizontalBox::Slot()
						.HAlign(HAlign_Left)
						.VAlign(VAlign_Center)
						.Padding(10.0f, 0.0f)
						.AutoWidth()
						[
							SNew(SButton)
								.Text(LOCTEXT("Stop", "Stop"))
								.IsEnabled_Lambda([this]() { return TrainingModel.IsValid() ? TrainingModel.Pin()->IsTraining() : false;  })
								.OnClicked_Lambda([this]() { if (TrainingModel.IsValid()) { TrainingModel.Pin()->Stop(); return FReply::Handled(); } return FReply::Unhandled(); })
						]

				]
				+SVerticalBox::Slot()
				.Padding(10.0f, 10.0f)
				.MaxHeight(20.0f)
				[
					SNew(SProgressBar)
						.Percent_Lambda([this]()
							{ 
								if (TrainingModel.IsValid())
								{
									const int32 Iteration = TrainingModel.Pin()->GetIterationNum();
									const int32 MaxIteration = TrainingModel.Pin()->GetMaxIterationNum();
									return MaxIteration > 1 ? TOptional<float>((float)Iteration / (MaxIteration - 1)) : TOptional<float>(0.0f);
								}

								return TOptional<float>(0.0f);
							})
				]
				+SVerticalBox::Slot()
				.Padding(10.0f, 10.0f)
				.MaxHeight(30.0f)
				[
					SNew(STextBlock).Text_Lambda([this]()
						{
							if (TrainingModel.IsValid())
							{
								const TSharedPtr<ITrainingModel> Model = TrainingModel.Pin();

								FText ErrorMessage = Model->GetErrorMessage();

								if (!ErrorMessage.IsEmpty()) { return ErrorMessage; }

								switch (Model->GetTrainingStatus())
								{
								case ETrainingStatus::NotStarted: return LOCTEXT("NotStartedStatus", "Status: Training not started.");
								case ETrainingStatus::Preparing: return LOCTEXT("PreparingStatus", "Status: Preparing training...");
								case ETrainingStatus::Training:
								{
									TOptional<FTimespan> RemainingTime = Model->GetEstimateTimeRemaining();

									FText TimeRemainingText;
									if (RemainingTime.IsSet())
									{
										FNumberFormattingOptions DigitsFormatOptions;
										DigitsFormatOptions.SetMinimumIntegralDigits(2);
										DigitsFormatOptions.SetMaximumIntegralDigits(2);

										TimeRemainingText = FText::Format(
											LOCTEXT("RemainingTime", ", time remaining {0}:{1}:{2}"),
											FText::AsNumber(RemainingTime->GetDays() * 24 + RemainingTime->GetHours(), &DigitsFormatOptions),
											FText::AsNumber(RemainingTime->GetMinutes(), &DigitsFormatOptions),
											FText::AsNumber(RemainingTime->GetSeconds(), &DigitsFormatOptions));
									}

									FNumberFormattingOptions LossFormatOptions;
									LossFormatOptions.SetMinimumFractionalDigits(5);
									LossFormatOptions.SetMaximumFractionalDigits(5);

									FNumberFormattingOptions IterationFormatOptions;
									IterationFormatOptions.SetMinimumIntegralDigits(7);
									IterationFormatOptions.SetUseGrouping(false);

									return FText::Format(LOCTEXT("TrainingStatus", "Status: Training iteration {0} of {1}, loss {2}{3}"),
										FText::AsNumber(Model->GetIterationNum(), &IterationFormatOptions),
										FText::AsNumber(Model->GetMaxIterationNum(), &IterationFormatOptions),
										FText::AsNumber(Model->GetTrainingLoss(), &LossFormatOptions),
										TimeRemainingText);
								}
								case ETrainingStatus::Done: return LOCTEXT("DoneStatus", "Status: Training complete.");
								default: return LOCTEXT("ErrorStatus", "Error");
								}
							}
							else
							{
								return FText();
							}
						})
				]
		];

	}
}

#undef LOCTEXT_NAMESPACE