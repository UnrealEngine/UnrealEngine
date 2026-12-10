// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "SVVDialog.h"

#include "Types/SlateEnums.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Input/SButton.h"
#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "SVVDialog"

void SVVDialog::Construct(const FArguments& InArgs)
{
	this->Message = InArgs._Message;
	this->ParentWindow = InArgs._ParentWindow;
	TSharedPtr<SHorizontalBox> HorizontalBoxButtons = nullptr;
	this->ChildSlot
	[
		SNew(SBorder)
		[
			SNew(SVerticalBox)
			+SVerticalBox::Slot()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(this->Message)
			]
			+SVerticalBox::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SAssignNew(HorizontalBoxButtons, SHorizontalBox)
			]
		]
	];
	if (EnumHasAnyFlags(InArgs._ButtonsToShow, EButtons::Yes))
	{
		HorizontalBoxButtons->AddSlot()
		.AutoWidth()
		[
			SNew(SButton).Text(LOCTEXT("ButtonLabelYes", "Yes"))
			.OnClicked(this, &SVVDialog::OnClickedCallback, EButtons::Yes)
		];
	}
	if (EnumHasAnyFlags(InArgs._ButtonsToShow, EButtons::No))
	{
		HorizontalBoxButtons->AddSlot()
		.AutoWidth()
		[
			SNew(SButton).Text(LOCTEXT("ButtonLabelNo", "No"))
			.OnClicked(this, &SVVDialog::OnClickedCallback, EButtons::No)
		];
	}
	if (EnumHasAnyFlags(InArgs._ButtonsToShow, EButtons::YesAll))
	{
		HorizontalBoxButtons->AddSlot()
		.AutoWidth()
		[
			SNew(SButton).Text(LOCTEXT("ButtonLabelYesAll", "Yes to all"))
			.OnClicked(this, &SVVDialog::OnClickedCallback, EButtons::YesAll)
		];
	}
	if (EnumHasAnyFlags(InArgs._ButtonsToShow, EButtons::NoAll))
	{
		HorizontalBoxButtons->AddSlot()
		.AutoWidth()
		[
			SNew(SButton).Text(LOCTEXT("ButtonLabelNoAll", "No to all"))
			.OnClicked(this, &SVVDialog::OnClickedCallback, EButtons::NoAll)
		];
	}
	if (EnumHasAnyFlags(InArgs._ButtonsToShow, EButtons::Ok))
	{
		HorizontalBoxButtons->AddSlot()
		.AutoWidth()
		[
			SNew(SButton).Text(LOCTEXT("ButtonLabelOk", "Ok"))
			.OnClicked(this, &SVVDialog::OnClickedCallback, EButtons::Ok)
		];
	}
	if (EnumHasAnyFlags(InArgs._ButtonsToShow, EButtons::Cancel))
	{
		HorizontalBoxButtons->AddSlot()
		.AutoWidth()
		[
			SNew(SButton).Text(LOCTEXT("ButtonLabelCancel", "Cancel"))
			.OnClicked(this, &SVVDialog::OnClickedCallback, EButtons::Cancel)
		];
	}
	if (EnumHasAnyFlags(InArgs._ButtonsToShow, EButtons::Retry))
	{
		HorizontalBoxButtons->AddSlot()
		.AutoWidth()
		[
			SNew(SButton).Text(LOCTEXT("ButtonLabelRetry", "Retry"))
			.OnClicked(this, &SVVDialog::OnClickedCallback, EButtons::Retry)
		];
	}	
}

EButtons SVVDialog::GetChoice()
{
	return this->Choice;
}

EButtons SVVDialog::ShowModal(const FText& Message, const EButtons ButtonsToShow, const FText& WindowTitle, TSharedPtr<SWidget> ParentWidget)
{
	const TSharedRef<SWindow> ModalWindow = SNew(SWindow)
		.Title(WindowTitle)
		.SizingRule(ESizingRule::Autosized)
		.AutoCenter(EAutoCenter::PreferredWorkArea)
		.HasCloseButton(true)
		.SupportsMinimize(false)
		.SupportsMaximize(false);
	const TSharedRef<SVVDialog> MsgDialog = SNew(SVVDialog)
		.ParentWindow(ModalWindow)
		.Message(Message)
		.ButtonsToShow(ButtonsToShow);
	ModalWindow->SetContent(MsgDialog);
	if (FSlateApplication::Get().CanAddModalWindow())
	{
		FSlateApplication::Get().AddModalWindow(ModalWindow, ParentWidget);
	}
	else
	{
		FSlateApplication::Get().AddWindowAsNativeChild(ModalWindow, FSlateApplication::Get().GetActiveTopLevelWindow().ToSharedRef());
	}
	ModalWindow->BringToFront();
	return MsgDialog->GetChoice();
}

FReply SVVDialog::OnClickedCallback(const EButtons InChoice)
{
	this->Choice = InChoice;
	if (this->ParentWindow.IsValid())
	{
		this->ParentWindow->RequestDestroyWindow();
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
