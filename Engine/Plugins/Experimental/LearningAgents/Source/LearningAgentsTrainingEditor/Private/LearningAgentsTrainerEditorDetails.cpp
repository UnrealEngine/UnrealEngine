// Copyright Epic Games, Inc. All Rights Reserved.

#include "LearningAgentsTrainerEditorDetails.h"
#include "LearningAgentsTrainerEditorBase.h"
#include "LearningLog.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "DetailLayoutBuilder.h"
#include "Misc/Attribute.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "LearningAgentsTrainerEditorDetails"

TSharedRef<IDetailCustomization> FLearningAgentsTrainerEditorDetails::MakeInstance()
{
	return MakeShareable(new FLearningAgentsTrainerEditorDetails);
}

void FLearningAgentsTrainerEditorDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	DetailBuilder.GetObjectsBeingCustomized(EditedObjects);
	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory("LearningAgents");

	Category.AddCustomRow(LOCTEXT("RunTrainingCategory", "Run Training"))
		.NameContent()
		[
			SNew(STextBlock)
				.Text(LOCTEXT("RunTrainingLabel", "Run Training"))
				.Font(DetailBuilder.GetDetailFont())
		]
		.ValueContent()
		[
			SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f, 0.0f)
				[
					SNew(SButton)
						.Text(LOCTEXT("RunTrainingButton", "Run"))
						.OnClicked(FOnClicked::CreateSP(this, &FLearningAgentsTrainerEditorDetails::OnRunClicked))
						.IsEnabled_Lambda([this]()
						{
							if (EditedObjects.Num() > 0)
							{
								if (ALearningAgentsTrainerEditorBase* TrainerEditor = Cast<ALearningAgentsTrainerEditorBase>(EditedObjects[0].Get()))
								{
									return !TrainerEditor->IsTraining();
								}
							}
							return false;
						})
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(2.0f, 0.0f)
				[
					SNew(SButton)
						.Text(LOCTEXT("StopTrainingButton", "Stop"))
						.OnClicked(FOnClicked::CreateSP(this, &FLearningAgentsTrainerEditorDetails::OnStopClicked))
						.IsEnabled_Lambda([this]()
						{
							if (EditedObjects.Num() > 0)
							{
								if (ALearningAgentsTrainerEditorBase* TrainerEditor = Cast<ALearningAgentsTrainerEditorBase>(EditedObjects[0].Get()))
								{
									return TrainerEditor->IsTraining();
								}
							}
							return false;
						})
				]
		];
}

FReply FLearningAgentsTrainerEditorDetails::OnRunClicked()
{
	if (EditedObjects.Num() > 0)
	{
		if (ALearningAgentsTrainerEditorBase* TrainerEditor = Cast<ALearningAgentsTrainerEditorBase>(EditedObjects[0].Get()))
		{
			TrainerEditor->StartTraining();
		}
	}
	return FReply::Handled();
}

FReply FLearningAgentsTrainerEditorDetails::OnStopClicked()
{
	if (EditedObjects.Num() > 0)
	{
		if (ALearningAgentsTrainerEditorBase* TrainerEditor = Cast<ALearningAgentsTrainerEditorBase>(EditedObjects[0].Get()))
		{
			TrainerEditor->StopTraining();
		}
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
