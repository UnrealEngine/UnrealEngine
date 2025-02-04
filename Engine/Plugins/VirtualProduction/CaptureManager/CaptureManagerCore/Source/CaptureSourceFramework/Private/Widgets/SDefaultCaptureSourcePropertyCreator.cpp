// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SDefaultCaptureSourcePropertyCreator.h"

#include "WidgetUtils.h"

#include "Widgets/SBoxPanel.h"

namespace UE::CaptureManager
{

void SDefaultCaptureSourcePropertyCreator::Construct(const FArguments& InArgs)
{
	Capability = InArgs._Capability;
	Name = InArgs._Name;
	ValuePtr = InArgs._ValuePtr;

	TSharedPtr<SHorizontalBox> HorizontalBox = SNew(SHorizontalBox);

	FPropertyDesc PropertyDesc = FindPropertyDesc();

	FPropertyValue& ValueRef = ValuePtr != nullptr ? *ValuePtr : Value;

	ValueRef = Capability->GetPropertyValue(Name);

	if (ValueRef.IsType<FEmptyVariantState>())
	{
		ValueRef = UE::CaptureManager::Private::GetDefaultValueForProperty(PropertyDesc);
	}

	HorizontalBox->AddSlot()
		.AttachWidget(UE::CaptureManager::Private::MakeKeyWidget(PropertyDesc).ToSharedRef());

	HorizontalBox->AddSlot()
		.AttachWidget(UE::CaptureManager::Private::MakeValueWidget(Capability, PropertyDesc, ValueRef).ToSharedRef());

	ChildSlot
		[
			HorizontalBox.ToSharedRef()
		];
}

FPropertyDesc SDefaultCaptureSourcePropertyCreator::FindPropertyDesc()
{
	TArray<FPropertyDesc> Properties = Capability->GetProperties();

	FPropertyDesc* Found = Properties.FindByPredicate([this](const FPropertyDesc& InProperty)
	{
		return Name == InProperty.Name;
	});

	check(Found);

	return *Found;
}

}