// Copyright Epic Games, Inc. All Rights Reserved.

#include "WidgetUtils.h"

#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SNumericEntryBox.h"

namespace UE::CaptureManager::Private
{

TSharedPtr<SWidget> CreateParamWidget(const FPropertyDesc& InProperty, FPropertyValue& InPropertyValue)
{
	TSharedPtr<SHorizontalBox> HorizontalBox = SNew(SHorizontalBox);

	HorizontalBox->AddSlot()
		.AutoWidth()
		.Padding(5.0f)
		.AttachWidget(MakeKeyWidget(InProperty).ToSharedRef());

	HorizontalBox->AddSlot()
		.HAlign(EHorizontalAlignment::HAlign_Fill)
		.AttachWidget(MakeValueWidget(InProperty, InPropertyValue).ToSharedRef());

	return HorizontalBox;
}

TSharedPtr<SWidget> MakeKeyWidget(const FPropertyDesc& InProperty)
{
	TSharedPtr<STextBlock> TextBlock = SNew(STextBlock)
		.Text(FText::FromString(InProperty.Name))
		.TextStyle(FAppStyle::Get(), "NormalText");

	return TextBlock;
}

TSharedPtr<SWidget> MakeValueWidget(const FPropertyDesc& InProperty, FPropertyValue& InPropertyValue)
{
	TSharedPtr<SWidget> Widget;
	switch (InProperty.Type)
	{
		case FPropertyDesc::EType::Bool:
			Widget = SNew(SCheckBox)
				.OnCheckStateChanged_Lambda([&InPropertyValue](ECheckBoxState InCheckState)
			{
				InPropertyValue.Set<bool>(InCheckState == ECheckBoxState::Checked);
			})
				.IsChecked_Lambda([&InPropertyValue]()
			{
				return InPropertyValue.Get<bool>() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			});
			break;
		case FPropertyDesc::EType::Number:
			Widget = SNew(SNumericEntryBox<int64>)
				.AllowSpin(false)
				.OnValueCommitted_Lambda([&InPropertyValue](int64 InValue, ETextCommit::Type)
			{
				InPropertyValue.Set<int64>(InValue);
			})
				.Value_Lambda([&InPropertyValue]()
			{
				return InPropertyValue.Get<int64>();
			});
			break;
		case FPropertyDesc::EType::FloatingPoint:
			Widget = SNew(SNumericEntryBox<double>)
				.AllowSpin(false)
				.OnValueCommitted_Lambda([&InPropertyValue](double InValue, ETextCommit::Type)
			{
				InPropertyValue.Set<double>(InValue);
			})
				.Value_Lambda([&InPropertyValue]()
			{
				return InPropertyValue.Get<double>();
			});
			break;
		case FPropertyDesc::EType::String:
			Widget = SNew(SEditableTextBox)
				.OnTextCommitted_Lambda([&InPropertyValue](FText InValue, ETextCommit::Type)
			{
				InPropertyValue.Set<FString>(InValue.ToString());
			})
				.Text_Lambda([&InPropertyValue]()
			{
				return FText::FromString(InPropertyValue.Get<FString>());
			});
			break;
		case FPropertyDesc::EType::ArrayBool:
		case FPropertyDesc::EType::ArrayNumber:
		case FPropertyDesc::EType::ArrayString:
		case FPropertyDesc::EType::ArrayFloatingPoint:
		case FPropertyDesc::EType::Any:
		default:
			Widget = SNullWidget::NullWidget;
	}

	Widget->SetEnabled(InProperty.Access == FPropertyDesc::EAccess::ReadWrite);

	return Widget;
}

TSharedPtr<SWidget> MakeValueWidget(FCaptureSourceCapability* InCapability,
									const FPropertyDesc& InProperty,
									FPropertyValue& InPropertyValue)
{
	TSharedPtr<SWidget> Widget;

	switch (InProperty.Type)
	{
		case FPropertyDesc::EType::Bool:
			Widget = SNew(SCheckBox)
				.OnCheckStateChanged_Lambda([&InPropertyValue, InCapability, Name = InProperty.Name](ECheckBoxState InCheckState)
			{
				InPropertyValue.Set<bool>(InCheckState == ECheckBoxState::Checked);
				InCapability->SetPropertyValue(Name, InPropertyValue);

			})
				.IsChecked_Lambda([&InPropertyValue]()
			{
				return InPropertyValue.Get<bool>() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			});
			break;
		case FPropertyDesc::EType::Number:
			Widget = SNew(SNumericEntryBox<int64>)
				.OnValueCommitted_Lambda([&InPropertyValue, InCapability, Name = InProperty.Name](int64 InValue, ETextCommit::Type)
			{
				InPropertyValue.Set<int64>(InValue);
				InCapability->SetPropertyValue(Name, InPropertyValue);
			})
				.Value_Lambda([&InPropertyValue]()
			{
				return InPropertyValue.Get<int64>();
			});
			break;
		case FPropertyDesc::EType::FloatingPoint:
			Widget = SNew(SNumericEntryBox<double>)
				.OnValueCommitted_Lambda([&InPropertyValue, InCapability, Name = InProperty.Name](double InValue, ETextCommit::Type)
			{
				InPropertyValue.Set<double>(InValue);
				InCapability->SetPropertyValue(Name, InPropertyValue);
			})
				.Value_Lambda([&InPropertyValue]()
			{
				return InPropertyValue.Get<double>();
			});
			break;
		case FPropertyDesc::EType::String:
			Widget = SNew(SEditableTextBox)
				.OnTextCommitted_Lambda([&InPropertyValue, InCapability, Name = InProperty.Name](FText InValue, ETextCommit::Type)
			{
				InPropertyValue.Set<FString>(InValue.ToString());
				InCapability->SetPropertyValue(Name, InPropertyValue);
			})
				.Text_Lambda([&InPropertyValue]()
			{
				return FText::FromString(InPropertyValue.Get<FString>());
			});
			break;
		case FPropertyDesc::EType::ArrayBool:
		case FPropertyDesc::EType::ArrayNumber:
		case FPropertyDesc::EType::ArrayString:
		case FPropertyDesc::EType::ArrayFloatingPoint:
		case FPropertyDesc::EType::Any:
		default:
			Widget = SNullWidget::NullWidget;
	}

	Widget->SetEnabled(InProperty.Access == FPropertyDesc::EAccess::ReadWrite);

	return Widget;
}

FPropertyValue GetDefaultValueForProperty(const FPropertyDesc& InProperty)
{
	switch (InProperty.Type)
	{
		case FPropertyDesc::EType::Bool:
			return MakePropertyValue(false);
		case FPropertyDesc::EType::Number:
			return MakePropertyValue<int64>(0);
		case FPropertyDesc::EType::FloatingPoint:
			return MakePropertyValue<double>(0.0);
		case FPropertyDesc::EType::String:
			return MakePropertyValue<FString>(TEXT(""));
		case FPropertyDesc::EType::ArrayBool:
		case FPropertyDesc::EType::ArrayNumber:
		case FPropertyDesc::EType::ArrayString:
		case FPropertyDesc::EType::ArrayFloatingPoint:
		case FPropertyDesc::EType::Any:
		default:
			return MakePropertyValue(FEmptyVariantState());
	}
}

}
