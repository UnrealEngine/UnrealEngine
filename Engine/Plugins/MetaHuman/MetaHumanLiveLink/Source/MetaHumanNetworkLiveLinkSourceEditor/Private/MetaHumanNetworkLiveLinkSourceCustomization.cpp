// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceCustomization.h"

#include "SMetaHumanNetworkLiveLinkSourceDiscoveryPanel.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "MetaHumanNetworkLiveLinkSourceSettings.h"
#include "Widgets/Input/SButton.h"

#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MetaHumanNetworkLiveLinkSourceCustomization"

void FMetaHumanNetworkLiveLinkSourceCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	InDetailBuilder.GetObjectsBeingCustomized(Objects);
	check(Objects.Num() == 1);
	UMetaHumanNetworkLiveLinkSourceSettings* Settings = Cast<UMetaHumanNetworkLiveLinkSourceSettings>(Objects[0]);
	
	IDetailCategoryBuilder& CategoryBuilder = InDetailBuilder.EditCategory("Server", LOCTEXT("Server", "Server"), ECategoryPriority::Important);

	CategoryBuilder.AddCustomRow(LOCTEXT("Discovery", "Discovery"))
	               .WholeRowContent()
	[
		SNew(SMetaHumanNetworkLiveLinkSourceDiscoveryPanel)
		.OnServerSingleClicked_Lambda([this, Settings](const FString& InServerHost, const uint16 InServerPort)
		{
			Settings->SetAddress(InServerHost);
			Settings->SetPort(InServerPort);
			Validate(Settings);
		})
		.OnServerDoubleClicked_Lambda([this, Settings](const FString& InServerHost, const uint16 InServerPort)
		{
			Settings->SetAddress(InServerHost);
			Settings->SetPort(InServerPort);
			if (Validate(Settings))
			{
				Settings->RequestConnect();
			}
		})
	];

	AddressTextBox = SNew(SEditableTextBox)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		
		.Text_Lambda([Settings]
		{
			return FText::FromString(Settings->GetAddress());
		})
		.OnTextChanged_Lambda([this, Settings](const FText& InAddress)
		{
			Settings->SetAddress(InAddress.ToString());
			Validate(Settings);
		});

	const FText AddressLabel = LOCTEXT("Address", "Address");
	CategoryBuilder.AddCustomRow(AddressLabel)
	.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.ToolTipText(LOCTEXT("AddressTooltip", "The network address of the server."))
		.Text(AddressLabel)
	]
	.ValueContent()
	[
		AddressTextBox.ToSharedRef()
	];

	PortEntryBox = SNew(SNumericEntryBox<uint16>)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Value_Lambda([Settings]
		{
			return Settings->GetPort();
		})
		.OnValueChanged_Lambda([this, Settings](const uint16 InPort)
		{
			Settings->SetPort(InPort);
			Validate(Settings);
		});

	const FText PortLabel = LOCTEXT("Port", "Port");
	CategoryBuilder.AddCustomRow(PortLabel)
	.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.ToolTipText(LOCTEXT("PortTooltip", "The control port of the server."))
		.Text(PortLabel)
	]
	.ValueContent()
	[
		PortEntryBox.ToSharedRef()
	];

	SubjectNameTextBox = SNew(SEditableTextBox)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Text_Lambda([Settings]
		{
			return FText::FromString(Settings->GetSubjectName());
		})
		.OnTextChanged_Lambda([this, Settings](const FText& InSubjectName)
		{
			Settings->SetSubjectName(InSubjectName.ToString());
			Validate(Settings);
		});

	const FText SubjectNameLabel = LOCTEXT("SubjectName", "Subject Name");
	CategoryBuilder.AddCustomRow(SubjectNameLabel)
	.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.ToolTipText(LOCTEXT("SubjectNameTooltip", "The subject name to assign to this animation stream."))
		.Text(SubjectNameLabel)
	]
	.ValueContent()
	[
		SubjectNameTextBox.ToSharedRef()
	];
	
	ButtonTextStyle = FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("ButtonText");
	ButtonTextStyle.SetFont(IDetailLayoutBuilder::GetDetailFont());

	CategoryBuilder.AddCustomRow(LOCTEXT("Connect", "Connect"))
	.ValueContent()
	[
		SNew(SButton)
		.Text(LOCTEXT("Connect", "Connect"))
		.TextStyle(&ButtonTextStyle)
		.HAlign(HAlign_Center)
		.IsEnabled_Lambda([this]
		{
			return bIsConnectEnabled;
		})
		.OnClicked_Lambda([Settings]()
		{
			Settings->RequestConnect();
			return FReply::Handled();
		})
	];
}

TSharedRef<IDetailCustomization> FMetaHumanNetworkLiveLinkSourceCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanNetworkLiveLinkSourceCustomization>();
}

bool FMetaHumanNetworkLiveLinkSourceCustomization::Validate(const UMetaHumanNetworkLiveLinkSourceSettings* InSettings)
{
	if (ensure(IsValid(InSettings)))
	{
		const bool bIsAddressValid = InSettings->IsAddressValid();
		if (!bIsAddressValid)
		{
			AddressTextBox->SetError(LOCTEXT("InvalidAddress", "Invalid address"));
		}
		else
		{
			AddressTextBox->SetError(TEXT(""));
		}
		bIsConnectEnabled = bIsAddressValid;
		return bIsAddressValid;
	}

	return false;
}

#undef LOCTEXT_NAMESPACE
