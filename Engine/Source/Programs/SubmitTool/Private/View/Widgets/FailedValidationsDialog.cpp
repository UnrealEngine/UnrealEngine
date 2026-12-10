// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "View/Widgets/FailedValidationsDialog.h"

#include "Framework/Application/SlateApplication.h"
#include "Logic/Validators/ValidatorBase.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "FailedValidationsDialog"

namespace FailedValidationsDialogStyle
{
	const FMargin OuterPadding(20.0f, 16.0f);
	const float TabListWidth = 260.0f;

	FSlateColor StatusColor(bool bInResolved)
	{
		// A muted red: FStyleColors::Error reads as an alarm for what is only an open decision.
		static const FSlateColor NeedsDecision(FLinearColor::FromSRGBColor(FColor(0xD8, 0x5A, 0x52)));
		return bInResolved ? FStyleColors::AccentGreen : NeedsDecision;
	}

	FText StatusText(bool bInResolved)
	{
		return bInResolved ? LOCTEXT("Resolved", "RESOLVED") : LOCTEXT("NeedsDecision", "NEEDS DECISION");
	}
}

int32 FFailedValidationsNavigation::FindNextUnresolved(const TArray<bool>& InResolved, int32 InFocused)
{
	const int32 Count = InResolved.Num();
	const int32 Start = InResolved.IsValidIndex(InFocused) ? InFocused : Count - 1;
	for (int32 Step = 1; Step <= Count; ++Step)
	{
		const int32 Index = (Start + Step) % Count;
		if (Index != InFocused && !InResolved[Index])
		{
			return Index;
		}
	}

	return INDEX_NONE;
}

void SFailedValidationsDialog::Construct(const FArguments& InArgs)
{
	Validators = InArgs._Validators;
	OnSubmit = InArgs._OnSubmit;
	OnCancel = InArgs._OnCancel;

	TSharedRef<SVerticalBox> TabList = SNew(SVerticalBox);
	Body = SNew(SWidgetSwitcher);

	for (int32 Index = 0; Index < Validators.Num(); ++Index)
	{
		TSharedRef<FFailureResolutionState> State = MakeShared<FFailureResolutionState>();
		State->OnCancelRequested = FSimpleDelegate::CreateLambda([this]() { OnCancel.ExecuteIfBound(); });
		States.Add(State);

		TabList->AddSlot()
		.AutoHeight()
		.Padding(0.0f, 0.0f, 0.0f, 4.0f)
		[
			MakeTab(Index)
		];

		const TSharedPtr<const FValidatorBase>& Validator = Validators[Index];
		Body->AddSlot()
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			.Padding(FMargin(20.0f, 16.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
						.Text(FText::FromString(Validator->GetValidatorName()))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Font(FAppStyle::GetFontStyle("SmallFontBold"))
						.ColorAndOpacity_Lambda([State]() { return FailedValidationsDialogStyle::StatusColor(State->IsResolved()); })
						.Text_Lambda([State]() { return FailedValidationsDialogStyle::StatusText(State->IsResolved()); })
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 2.0f, 0.0f, 12.0f)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(FText::Format(LOCTEXT("ValidatorStatus", "Validator status: {0}"), FText::FromString(Validator->GetStatusText())))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 0.0f, 0.0f, 12.0f)
				[
					SNew(SSeparator)
					.Thickness(1.0f)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					Validator->MakeFailureView(State)
				]
			]
		];
	}

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
		.Padding(0.0f)
		[
			SNew(SVerticalBox)

			// Header
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Header"))
				.Padding(FailedValidationsDialogStyle::OuterPadding)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 13))
						.Text(LOCTEXT("HeaderTitle", "Some validations need a decision"))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 6.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.AutoWrapText(true)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(FText::Format(LOCTEXT("HeaderSubtitle", "{0} {0}|plural(one=validation needs,other=validations need) your decision before this change can be submitted. Pick an option on every tab, then submit. Cancel aborts the submission."), Validators.Num()))
					]
				]
			]

			// Tabs and the focused tab's view
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			.Padding(FMargin(FailedValidationsDialogStyle::OuterPadding.Left, 16.0f, FailedValidationsDialogStyle::OuterPadding.Right, 0.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 16.0f, 0.0f)
				[
					SNew(SBox)
					.WidthOverride(FailedValidationsDialogStyle::TabListWidth)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						[
							TabList
						]
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
					.Padding(0.0f)
					[
						Body.ToSharedRef()
					]
				]
			]

			// Footer
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 16.0f, 0.0f, 0.0f)
			[
				SNew(SSeparator)
				.Thickness(1.0f)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FailedValidationsDialogStyle::OuterPadding)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text_Lambda([this]()
					{
						int32 ResolvedCount = 0;
						for (const TSharedRef<FFailureResolutionState>& State : States)
						{
							ResolvedCount += State->IsResolved() ? 1 : 0;
						}
						return FText::Format(LOCTEXT("Progress", "{0} of {1} resolved"), ResolvedCount, States.Num());
					})
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(8.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SBox)
					.MinDesiredWidth(110.0f)
					[
						SNew(SButton)
						.ButtonStyle(FAppStyle::Get(), "PrimaryButton")
						.HAlign(HAlign_Center)
						.Text(this, &SFailedValidationsDialog::GetPrimaryLabel)
						.IsEnabled(this, &SFailedValidationsDialog::IsPrimaryEnabled)
						.OnClicked(this, &SFailedValidationsDialog::OnPrimaryClicked)
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(8.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SBox)
					.MinDesiredWidth(110.0f)
					[
						SNew(SButton)
						.HAlign(HAlign_Center)
						.Text(LOCTEXT("Cancel", "Cancel"))
						.OnClicked_Lambda([this]()
						{
							OnCancel.ExecuteIfBound();
							return FReply::Handled();
						})
					]
				]
			]
		]
	];

	FocusTab(0);
}

TSharedRef<SWidget> SFailedValidationsDialog::MakeTab(int32 InIndex)
{
	// A card: status strip on the left, name and status badge; the focused card uses the highlight background.
	return SNew(SButton)
		.ButtonStyle(FAppStyle::Get(), "SimpleButton")
		.ContentPadding(0.0f)
		.OnClicked_Lambda([this, InIndex]()
		{
			FocusTab(InIndex);
			return FReply::Handled();
		})
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([this, InIndex]()
			{
				return InIndex == FocusedIndex ? FStyleColors::Hover : FStyleColors::Header;
			})
			.Padding(0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("WhiteBrush"))
					.BorderBackgroundColor_Lambda([this, InIndex]() { return FailedValidationsDialogStyle::StatusColor(States[InIndex]->IsResolved()); })
					.Padding(0.0f)
					[
						SNew(SBox)
						.WidthOverride(4.0f)
					]
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.Padding(FMargin(10.0f, 8.0f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(STextBlock)
						.Font(FAppStyle::GetFontStyle("NormalFontBold"))
						.Text(FText::FromString(Validators[InIndex]->GetValidatorName()))
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(0.0f, 2.0f, 0.0f, 0.0f)
					[
						SNew(STextBlock)
						.Font(FAppStyle::GetFontStyle("SmallFontBold"))
						.ColorAndOpacity_Lambda([this, InIndex]() { return FailedValidationsDialogStyle::StatusColor(States[InIndex]->IsResolved()); })
						.Text_Lambda([this, InIndex]() { return FailedValidationsDialogStyle::StatusText(States[InIndex]->IsResolved()); })
					]
				]
			]
		];
}

void SFailedValidationsDialog::FocusTab(int32 InIndex)
{
	if (States.IsValidIndex(InIndex))
	{
		FocusedIndex = InIndex;
		Body->SetActiveWidgetIndex(InIndex);
	}
}

TArray<bool> SFailedValidationsDialog::GetResolvedStates() const
{
	TArray<bool> Resolved;
	for (const TSharedRef<FFailureResolutionState>& State : States)
	{
		Resolved.Add(State->IsResolved());
	}
	return Resolved;
}

FText SFailedValidationsDialog::GetPrimaryLabel() const
{
	return FFailedValidationsNavigation::IsSubmitStep(GetResolvedStates(), FocusedIndex) ? LOCTEXT("Submit", "Submit") : LOCTEXT("Next", "Next");
}

bool SFailedValidationsDialog::IsPrimaryEnabled() const
{
	const TArray<bool> Resolved = GetResolvedStates();
	return !FFailedValidationsNavigation::IsSubmitStep(Resolved, FocusedIndex) || FFailedValidationsNavigation::CanSubmit(Resolved, FocusedIndex);
}

FReply SFailedValidationsDialog::OnPrimaryClicked()
{
	const TArray<bool> Resolved = GetResolvedStates();
	if (FFailedValidationsNavigation::IsSubmitStep(Resolved, FocusedIndex))
	{
		if (FFailedValidationsNavigation::CanSubmit(Resolved, FocusedIndex))
		{
			OnSubmit.ExecuteIfBound();
		}
	}
	else
	{
		FocusTab(FFailedValidationsNavigation::FindNextUnresolved(Resolved, FocusedIndex));
	}

	return FReply::Handled();
}

TMap<FName, FName> SFailedValidationsDialog::GetChosenOptions() const
{
	TMap<FName, FName> Chosen;
	for (int32 Index = 0; Index < Validators.Num(); ++Index)
	{
		Chosen.Add(Validators[Index]->GetValidatorNameId(), States[Index]->SelectedOption);
	}
	return Chosen;
}

TFunction<void()> SFailedValidationsDialog::TakeActionAfterCancel()
{
	for (const TSharedRef<FFailureResolutionState>& State : States)
	{
		if (State->ActionAfterCancel)
		{
			return MoveTemp(State->ActionAfterCancel);
		}
	}
	return nullptr;
}

FFailedValidationsDialogResult SFailedValidationsDialog::ShowModal(const TArray<TSharedPtr<const FValidatorBase>>& InValidators)
{
	FFailedValidationsDialogResult Result;

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("Title", "Submit with failed validations"))
		.ClientSize(FVector2f(900.0f, 580.0f))
		.MinWidth(760.0f)
		.MinHeight(480.0f)
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	TSharedRef<SFailedValidationsDialog> Dialog = SNew(SFailedValidationsDialog)
		.Validators(InValidators)
		.OnSubmit_Lambda([&Result, &Window]()
		{
			Result.bConfirmed = true;
			Window->RequestDestroyWindow();
		})
		.OnCancel_Lambda([&Window]()
		{
			Window->RequestDestroyWindow();
		});

	Window->SetContent(Dialog);
	FSlateApplication::Get().AddModalWindow(Window, nullptr);

	if (Result.bConfirmed)
	{
		Result.ChosenOptions = Dialog->GetChosenOptions();
	}
	else
	{
		Result.ActionAfterCancel = Dialog->TakeActionAfterCancel();
	}

	return Result;
}

#undef LOCTEXT_NAMESPACE
