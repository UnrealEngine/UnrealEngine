// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanNetworkLiveLinkSourceAddressPanel.h"

#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SSpacer.h"

#define LOCTEXT_NAMESPACE "SMHNetworkManuallyCreateLLSPanel"

void SMetaHumanNetworkLiveLinkSourceAddressPanel::Construct(const FArguments& InArgs)
{
	FOnConnect OnConnect = InArgs._OnConnect;
	UMetaHumanNetworkLiveLinkSourceSettings* Settings = InArgs._Settings;
	
	constexpr float HorizontalPadding = 8.0f;
	constexpr float VerticalPadding = 4.0f;
	
	AddressTextBox = SNew(SEditableTextBox)
		.Text_Lambda([Settings]
		{
			return FText::FromString(Settings->GetHost());
		})
		.OnTextCommitted_Lambda([this, Settings](const FText& InAddress, ETextCommit::Type InCommitType)
		{
			Settings->SetHost(InAddress.ToString());
			Validate(*Settings);
		});
		
	PortEntryBox = SNew(SNumericEntryBox<uint16>)
		.Value_Lambda([Settings]
		{
			return Settings->GetPort();
		})
		.OnValueChanged_Lambda([Settings](const uint16 InPort)
		{
			Settings->SetPort(InPort);
		});
	
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, VerticalPadding, 0, 0)
		[
			// Host
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Host", "Host"))
				]
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.Padding(HorizontalPadding, 0)
				.MinWidth(124.0f)
				[
					AddressTextBox.ToSharedRef()
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0, VerticalPadding)
		[
			// Port
			SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("Port", "Port"))
				]
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.Padding(HorizontalPadding, 0, 0, 0)
				.MinWidth(56.0f)
				[
					PortEntryBox.ToSharedRef()
				]
				// Connect Button
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.AutoWidth()
				.Padding(HorizontalPadding, 0)
				[
					SNew(SButton)
					.Text(LOCTEXT("Connect", "Connect"))
					.IsEnabled_Lambda([this]
					{
						return bIsConnectEnabled;
					})
					.OnClicked_Lambda([OnConnect]()
					{
						OnConnect.ExecuteIfBound();
						return FReply::Handled();
					})
				]
		]
	];
}

void SMetaHumanNetworkLiveLinkSourceAddressPanel::Validate(const UMetaHumanNetworkLiveLinkSourceSettings& Settings)
{
	const bool bIsValid = Settings.IsValid();
	if (!bIsValid)
	{
		AddressTextBox->SetError(LOCTEXT("InvalidHostAddress", "Invalid Host Address"));
	}
	bIsConnectEnabled = bIsValid;
}

#undef LOCTEXT_NAMESPACE
