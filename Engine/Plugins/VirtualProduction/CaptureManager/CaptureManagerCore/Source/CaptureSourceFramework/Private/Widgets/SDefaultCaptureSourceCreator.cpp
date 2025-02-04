// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SDefaultCaptureSourceCreator.h"

#include "WidgetUtils.h"

#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"

namespace UE::CaptureManager
{

void SDefaultCaptureSourceCreator::Construct(const FArguments& InArgs)
{
	FactoryId = InArgs._FactoryId;
	CreationParams = InArgs._CreationParams;
	OnCaptureSourceConfigured = InArgs._OnCaptureSourceConfigured;

	TSharedPtr<SVerticalBox> VerticalBox = SNew(SVerticalBox);

	Name.Set<FString>(TEXT("Unnamed"));

	TSharedRef<SWidget> NameWidget =
		UE::CaptureManager::Private::CreateParamWidget(FPropertyDesc(TEXT("Name"), FPropertyDesc::EType::String), Name).ToSharedRef();

	VerticalBox->AddSlot()
		.AutoHeight()
		.VAlign(EVerticalAlignment::VAlign_Center)
		.HAlign(EHorizontalAlignment::HAlign_Fill)
		.AttachWidget(MoveTemp(NameWidget));

	// Other creation params
	for (const FPropertyDesc& Property : CreationParams)
	{
		CreationParamValues.Emplace(Property.Name, UE::CaptureManager::Private::GetDefaultValueForProperty(Property));

		TSharedRef<SWidget> Widget =
			UE::CaptureManager::Private::CreateParamWidget(Property, CreationParamValues[Property.Name]).ToSharedRef();

		VerticalBox->AddSlot()
			.AutoHeight()
			.VAlign(EVerticalAlignment::VAlign_Center)
			.HAlign(EHorizontalAlignment::HAlign_Fill)
			.AttachWidget(MoveTemp(Widget));
	}

	VerticalBox->AddSlot()
		.AutoHeight()
		.VAlign(EVerticalAlignment::VAlign_Bottom)
		.HAlign(EHorizontalAlignment::HAlign_Right)
		[
			SNew(SButton)
				.Text(FText::FromString(TEXT("Create")))
				.OnClicked_Lambda([this]() mutable
			{
				OnCaptureSourceConfigured.ExecuteIfBound(FactoryId, Name.Get<FString>(), CreationParamValues);
				return FReply::Handled();
			})
		];

	ChildSlot
		[
			VerticalBox.ToSharedRef()
		];
}

}