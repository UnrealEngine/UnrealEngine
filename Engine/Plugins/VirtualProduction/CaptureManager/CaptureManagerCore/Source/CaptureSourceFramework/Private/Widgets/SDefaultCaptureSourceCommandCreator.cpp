// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SDefaultCaptureSourceCommandCreator.h"

#include "WidgetUtils.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"

namespace UE::CaptureManager
{

void SDefaultCaptureSourceCommandCreator::Construct(const FArguments& InArgs)
{
	Capability = InArgs._Capability;
	Name = InArgs._Name;

	TSharedPtr<SHorizontalBox> HorizontalBox = SNew(SHorizontalBox);

	FCommandDesc CommandDesc = FindCommandDesc();

	TSharedPtr<SVerticalBox> VerticalBox = SNew(SVerticalBox);

	for (const FPropertyDesc& Property : CommandDesc.Params)
	{
		Params.Emplace(Property.Name, UE::CaptureManager::Private::GetDefaultValueForProperty(Property));

		TSharedRef<SWidget> Widget = UE::CaptureManager::Private::CreateParamWidget(Property, Params[Property.Name]).ToSharedRef();

		VerticalBox->AddSlot()
			.AutoHeight()
			.VAlign(EVerticalAlignment::VAlign_Center)
			.AttachWidget(MoveTemp(Widget));
	}

	VerticalBox->AddSlot()
		.AutoHeight()
		.VAlign(EVerticalAlignment::VAlign_Bottom)
		.HAlign(EHorizontalAlignment::HAlign_Right)
		[
			SNew(SButton)
				.Text(FText::FromString(TEXT("Execute")))
				.OnClicked_Lambda([this]() mutable
			{
				TSharedPtr<FCommandBase> CommandPtr = MakeShared<FCommandBase>(Name);
				CommandPtr->SetParamValues(Params);

				Capability->ExecuteCommand(MoveTemp(CommandPtr));

				return FReply::Handled();
			})
		];

	ChildSlot
		[
			VerticalBox.ToSharedRef()
		];
}

FCommandDesc SDefaultCaptureSourceCommandCreator::FindCommandDesc()
{
	TArray<FCommandDesc> Commands = Capability->GetCommands();

	FCommandDesc* Found = Commands.FindByPredicate([this](const FCommandDesc& InCommand)
	{
		return Name == InCommand.Name;
	});

	check(Found);

	return *Found;
}

}