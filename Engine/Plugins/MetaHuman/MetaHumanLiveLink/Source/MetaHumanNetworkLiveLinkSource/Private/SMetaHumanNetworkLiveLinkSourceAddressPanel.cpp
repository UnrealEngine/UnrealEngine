// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanNetworkLiveLinkSourceAddressPanel.h"

#include "SocketSubsystem.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Input/SButton.h"

#define LOCTEXT_NAMESPACE "SMHNetworkManuallyCreateLLSPanel"

void SMetaHumanNetworkLiveLinkSourceAddressPanel::Construct(const FArguments& InArgs)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
	check(SocketSubsystem);

	OnManuallyCreatedServer = InArgs._OnManuallyCreatedServer;

	Address = SocketSubsystem->CreateInternetAddr();
	bool bInitialIpIsValid = false;
	Address->SetIp(TEXT("127.0.0.1"), bInitialIpIsValid);
	Address->SetPort(14785);
	
	constexpr float MinTextBoxWidth = 100.0f;
	constexpr float HorizontalPadding = 8.0f;
	constexpr float VerticalPadding = 4.0f;

	AddressTextBox = SNew(SEditableTextBox)
		.MinDesiredWidth(MinTextBoxWidth)
		.OnTextCommitted(this, &SMetaHumanNetworkLiveLinkSourceAddressPanel::OnAddressCommitted);

	AddressTextBox->SetText(FText::FromString(Address->ToString(false)));

	PortEntryBox = SNew(SNumericEntryBox<uint16>)
		.MinDesiredValueWidth(MinTextBoxWidth)
		.Value(this, &SMetaHumanNetworkLiveLinkSourceAddressPanel::GetPort)
		.OnValueChanged(this, &SMetaHumanNetworkLiveLinkSourceAddressPanel::OnPortChanged);
	
	ChildSlot
	[
		SNew(SGridPanel)
			+ SGridPanel::Slot(0, 0)
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("IpAddress", "IP Address"))
			]
			+ SGridPanel::Slot(0, 1)
			.Padding(0, VerticalPadding ,0, 0)
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("Port", "Port"))
			]
			+ SGridPanel::Slot(1, 0)
			.Padding(HorizontalPadding, 0 ,0, 0)
			.VAlign(VAlign_Center)
			[
				AddressTextBox.ToSharedRef()
			]
			+ SGridPanel::Slot(1, 1)
			.Padding(HorizontalPadding, VerticalPadding ,0, 0)
			.VAlign(VAlign_Center)
			[
				PortEntryBox.ToSharedRef()
			]
			+ SGridPanel::Slot(2, 1)
			.Padding(HorizontalPadding, VerticalPadding, 0, 0)
			.VAlign(VAlign_Center)
			[
				SNew(SButton)
				.Text(LOCTEXT("Create", "Create"))
				.OnClicked_Lambda([this]()
					{
						OnManuallyCreatedServer.ExecuteIfBound(Address->ToString(false), Address->GetPort());
						return FReply::Handled();
					})
			]
	];
}

void SMetaHumanNetworkLiveLinkSourceAddressPanel::OnAddressCommitted(const FText& InAddress, ETextCommit::Type InCommitType)
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get();
	check(SocketSubsystem);

	TSharedPtr<FInternetAddr> NewAddress = SocketSubsystem->CreateInternetAddr();
	check(NewAddress);

	bool bIsAddressValid = false;
	NewAddress->SetIp(*AddressTextBox->GetText().ToString(), bIsAddressValid);

	if (!bIsAddressValid)
	{
		AddressTextBox->SetError(LOCTEXT("InvalidIpAddress", "Invalid IP Address"));
		return;
	}
	
	NewAddress->SetPort(Address->GetPort());
	Address = NewAddress;
}

TOptional<uint16> SMetaHumanNetworkLiveLinkSourceAddressPanel::GetPort() const
{
	return Address->GetPort();
}

void SMetaHumanNetworkLiveLinkSourceAddressPanel::OnPortChanged(uint16 InPort)
{
	Address->SetPort(InPort);
}

#undef LOCTEXT_NAMESPACE
