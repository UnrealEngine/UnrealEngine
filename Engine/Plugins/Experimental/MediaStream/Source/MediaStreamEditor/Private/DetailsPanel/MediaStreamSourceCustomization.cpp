// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamSourceCustomization.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IMediaStreamSchemeHandler.h"
#include "MediaStream.h"
#include "MediaStreamSchemeHandlerManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MediaStreamSourceCustomization"

FMediaStreamSourceCustomization::FMediaStreamSourceCustomization()
{
}

void FMediaStreamSourceCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& InHeaderRow,
	IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
}

void FMediaStreamSourceCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& InChildBuilder,
	IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	PropertyHandle = InPropertyHandle;

	if (!FMediaStreamSchemeHandlerLibrary::GetStreamSourcePtr(InPropertyHandle))
	{
		return;
	}

	IDetailGroup& SourceGroup = InChildBuilder.AddGroup(TEXT("Source"), LOCTEXT("Source", "Source"));

	AddSourceSchemeSelector(SourceGroup, InCustomizationUtils);
	AddSchemeCustomizations(InPropertyHandle, SourceGroup, InCustomizationUtils);
}

void FMediaStreamSourceCustomization::AddSourceSchemeSelector(IDetailGroup& InSourceGroup, IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	FDetailWidgetRow& SourceSchemeRow = InSourceGroup.AddWidgetRow();

	SourceSchemeRow.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Text(LOCTEXT("SourceSchemeName", "Source Scheme"))
	];

	TSharedRef<SGridPanel> SchemeSelector = MakeShared<SGridPanel>();

	AddSourceSchemeSelectRow(SchemeSelector, 0, TEXT("None"));
	AddSourceSchemeSelectRow(SchemeSelector, 1, TEXT("File"));
	AddSourceSchemeSelectRow(SchemeSelector, 2, TEXT("Asset"));

	/**
	 * Later implementation
	 *
	const TArray<FName> Schemes = FMediaStreamSchemeHandlerManager::Get().GetSchemeHandlerNames();
	int32 Row = 1;

	for (const FName& Scheme : Schemes)
	{
		AddSourceSchemeSelectRow(SchemeSelector, Row, Scheme);
		++Row;
	}
	 */

	SourceSchemeRow.ValueContent()
	[
		SchemeSelector
	];
}

void FMediaStreamSourceCustomization::AddSourceSchemeSelectRow(TSharedRef<SGridPanel> InContainer, int32 InRow, const FName& InName)
{
	InContainer->AddSlot(0, InRow)
		.HAlign(EHorizontalAlignment::HAlign_Left)
		.VAlign(EVerticalAlignment::VAlign_Center)
		.Padding(5.f, 2.f)
		[
			SNew(SCheckBox)
			.Style(FAppStyle::Get(), "Menu.RadioButton")
			.IsChecked(this, &FMediaStreamSourceCustomization::GetSourceCheckBoxState, InName)
			.OnCheckStateChanged(this, &FMediaStreamSourceCustomization::OnSourceCheckBoxStateChanged, InName)
		];

	InContainer->AddSlot(1, InRow)
		.HAlign(EHorizontalAlignment::HAlign_Left)
		.VAlign(EVerticalAlignment::VAlign_Center)
		.Padding(0.f, 2.f, 5.f, 2.f)
		[
			SNew(SButton)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ContentPadding(FMargin(5.f, 1.f))
			.ButtonStyle(FAppStyle::Get(), TEXT("NoBorder"))
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(FText::FromName(InName))
			]
		];
}

ECheckBoxState FMediaStreamSourceCustomization::GetSourceCheckBoxState(FName InSourceScheme) const
{
	return FMediaStreamSchemeHandlerLibrary::GetScheme(PropertyHandle) == InSourceScheme
		? ECheckBoxState::Checked
		: ECheckBoxState::Unchecked;
}

void FMediaStreamSourceCustomization::OnSourceCheckBoxStateChanged(ECheckBoxState InState, FName InSourceScheme)
{
	if (PropertyHandle.IsValid())
	{
		FMediaStreamSchemeHandlerLibrary::SetSource(PropertyHandle.ToSharedRef(), InSourceScheme, "");
	}
}

FReply FMediaStreamSourceCustomization::OnSourceSchemeButtonClicked(const FName& InSourceScheme)
{
	if (PropertyHandle.IsValid())
	{
		FMediaStreamSchemeHandlerLibrary::SetSource(PropertyHandle.ToSharedRef(), InSourceScheme, "");
	}

	return FReply::Handled();
}

void FMediaStreamSourceCustomization::AddSchemeCustomizations(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailGroup& InSourceGroup,
	IPropertyTypeCustomizationUtils& InCustomizationUtils)
{
	const FMediaStreamSchemeHandlerManager& Manager = FMediaStreamSchemeHandlerManager::Get();
	const TArray<FName> Schemes = Manager.GetSchemeHandlerNames();

	for (const FName& Scheme : Schemes)
	{
		Manager.GetHandlerTypeForScheme(Scheme)->CreatePropertyCustomization(InPropertyHandle, InSourceGroup, InCustomizationUtils);
	}
}

#undef LOCTEXT_NAMESPACE
