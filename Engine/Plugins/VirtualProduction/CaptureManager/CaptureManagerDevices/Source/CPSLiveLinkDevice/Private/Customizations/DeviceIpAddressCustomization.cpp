// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/DeviceIpAddressCustomization.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Editor.h"

#include "Network/NetworkMisc.h"

#define LOCTEXT_NAMESPACE "DeviceIpAddressCustomization"

FDeviceIpAddressCustomization::FDeviceIpAddressCustomization()
{
}

void FDeviceIpAddressCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
}

void FDeviceIpAddressCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	DeviceIpAddressProperty = PropertyHandle;

	ChildBuilder.AddProperty(PropertyHandle)
		.CustomWidget()
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(SEditableTextBox)
			.Text(this, &FDeviceIpAddressCustomization::OnGetDeviceIpAddress)
			.OnVerifyTextChanged(this, &FDeviceIpAddressCustomization::OnDeviceIpAddressVerify)
			.OnTextCommitted(this, &FDeviceIpAddressCustomization::OnDeviceIpAddressCommited)
			.SelectAllTextWhenFocused(true)
			.RevertTextOnEscape(true)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.IsReadOnly(this, &FDeviceIpAddressCustomization::IsReadOnly)
		];
}

FText FDeviceIpAddressCustomization::OnGetDeviceIpAddress() const
{
	TArray<void*> RawValue;
	DeviceIpAddressProperty->AccessRawData(RawValue);

	if (RawValue.Num())
	{
		const FDeviceIpAddress* DeviceAddress = static_cast<const FDeviceIpAddress*>(RawValue[0]);
		return FText::FromString(DeviceAddress->IpAddressString);
	}

	return FText::GetEmpty();
}

bool FDeviceIpAddressCustomization::OnDeviceIpAddressVerify(const FText& InText, FText& OutErrorText)
{
	const FString Value = InText.ToString();

	if (Value.IsEmpty())
	{
		// Allow empty string
		return true;
	}

	if (UE::CaptureManager::LooksLikeIPv4(Value))
	{	
		TOptional<FText> MaybeError = UE::CaptureManager::ValidateIPv4Address(Value);
		if (MaybeError.IsSet())
		{
			OutErrorText = MaybeError.GetValue();
			return false;
		}
		return true;
	}

	TOptional<FText> HostNameErrorOpt = UE::CaptureManager::ValidateHostname(Value);
	if (HostNameErrorOpt.IsSet())
	{
		OutErrorText = MoveTemp(HostNameErrorOpt.GetValue());
		return false;
	}

	return true;
}

void FDeviceIpAddressCustomization::OnDeviceIpAddressCommited(const FText& InText, ETextCommit::Type CommitInfo)
{
	TArray<void*> RawValue;
	DeviceIpAddressProperty->AccessRawData(RawValue);

	FString Value = InText.ToString();

	if (RawValue.Num())
	{
		GEditor->BeginTransaction(FText::Format(LOCTEXT("DeviceIpAddress_SetProperty", "Edit {0}"), DeviceIpAddressProperty->GetPropertyDisplayName()));

		DeviceIpAddressProperty->NotifyPreChange();

		FDeviceIpAddress* DeviceIpAddress = static_cast<FDeviceIpAddress*>(RawValue[0]);
		DeviceIpAddress->IpAddressString = MoveTemp(Value);

		DeviceIpAddressProperty->NotifyPostChange(EPropertyChangeType::ValueSet);
		DeviceIpAddressProperty->NotifyFinishedChangingProperties();

		GEditor->EndTransaction();
	}
}

bool FDeviceIpAddressCustomization::IsReadOnly() const
{
	return !DeviceIpAddressProperty->IsEditable();
}

#undef LOCTEXT_NAMESPACE