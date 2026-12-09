// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LiveLinkFaceSourceCustomization.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "LiveLinkFaceSourceSettings.h"
#include "CoreMinimal.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "IPAddress.h"
#include "IPropertyUtilities.h"
#include "SLiveLinkFaceDiscoveryPanel.h"
#include "SocketSubsystem.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Notifications/SPopUpErrorText.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "LiveLinkFaceSourceCustomization"

FLiveLinkFaceSourceCustomization::FLiveLinkFaceSourceCustomization()
	: LiveLinkFaceDiscovery(MakeShared<FLiveLinkFaceDiscovery>())
{
	LiveLinkFaceDiscovery->OnServersUpdated.BindLambda([this](const TSet<FLiveLinkFaceDiscovery::FServer>& InServers)
	{
		if (!InServers.IsEmpty())
		{
			// Only add new elements
			for (const FLiveLinkFaceDiscovery::FServer& Server : InServers)
			{
				if (ListServers.ContainsByPredicate([Server](const TSharedPtr<FLiveLinkFaceDiscovery::FServer>& InServer)
					{
						return Server == *InServer;
					}))
				{
					continue;
				}

				ListServers.Add(MakeShared<FLiveLinkFaceDiscovery::FServer>(Server));
			}

			// Delete stale elements
			ListServers.RemoveAll([&InServers](const TSharedPtr<FLiveLinkFaceDiscovery::FServer>& InServer)
			{
				return !InServers.Contains(*InServer);
			});

			ListServers.Sort([](const TSharedPtr<FLiveLinkFaceDiscovery::FServer>& Server1, const TSharedPtr<FLiveLinkFaceDiscovery::FServer>& Server2)
			{
				if (Server1->Name == Server2->Name)
				{
					return Server1->Id < Server2->Id;
				}
				else
				{
					return Server1->Name < Server2->Name;
				}
			});
		}
		else
		{
			ListServers.Reset();
		}

		if (DiscoveryPanel.IsValid())
		{
			DiscoveryPanel->Refresh();
		}
	});
	LiveLinkFaceDiscovery->Start();
}

FLiveLinkFaceSourceCustomization::~FLiveLinkFaceSourceCustomization()
{
	LiveLinkFaceDiscovery->OnServersUpdated.Unbind();
	LiveLinkFaceDiscovery->Stop();
}

void FLiveLinkFaceSourceCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	InDetailBuilder.GetObjectsBeingCustomized(Objects);
	check(Objects.Num() == 1);
	ULiveLinkFaceSourceSettings* Settings = Cast<ULiveLinkFaceSourceSettings>(Objects[0]);
	
	IDetailCategoryBuilder& CategoryBuilder = InDetailBuilder.EditCategory("Connection", LOCTEXT("Connection", "Connection"), ECategoryPriority::Important);

	DiscoveryPanel = SNew(SLiveLinkFaceDiscoveryPanel)
		.Servers(&ListServers)
		.OnServerSingleClicked_Lambda([this, Settings, &CategoryBuilder](const FString& InServerHost, const uint16 InServerPort)
		{
			Settings->SetAddress(InServerHost);
			Settings->SetPort(InServerPort);
			Validate(Settings, CategoryBuilder);
		})
		.OnServerDoubleClicked_Lambda([this, Settings, &CategoryBuilder](const FString& InServerHost, const uint16 InServerPort)
		{
			Settings->SetAddress(InServerHost);
			Settings->SetPort(InServerPort);
			RequestConnect(Settings, CategoryBuilder);
		});
	
	CategoryBuilder.AddCustomRow(LOCTEXT("Discovery", "Discovery"))
	               .WholeRowContent()
	[
		DiscoveryPanel.ToSharedRef()
	];

	AddressTextBox = SNew(SEditableTextBox)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		
		.Text_Lambda([Settings]
		{
			return FText::FromString(Settings->GetAddress());
		})
		.OnTextChanged_Lambda([this, Settings, &CategoryBuilder](const FText& InAddress)
		{
			Settings->SetAddress(InAddress.ToString());
			Validate(Settings, CategoryBuilder);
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

	SubjectNameTextBox = SNew(SEditableTextBox)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Text_Lambda([Settings]
		{
			return FText::FromString(Settings->GetSubjectName());
		})
		.OnTextChanged_Lambda([this, Settings, &CategoryBuilder](const FText& InSubjectName)
		{
			Settings->SetSubjectName(InSubjectName.ToString());
			Validate(Settings, CategoryBuilder);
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
		.OnClicked_Lambda([this, Settings, &CategoryBuilder]()
		{
			RequestConnect(Settings, CategoryBuilder);
			return FReply::Handled();
		})
	];

	PortEntryBox = SNew(SNumericEntryBox<uint16>)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Value_Lambda([Settings]
		{
			return Settings->GetPort();
		})
		.OnValueChanged_Lambda([this, Settings, &CategoryBuilder](const uint16 InPort)
		{
			Settings->SetPort(InPort);
			Validate(Settings, CategoryBuilder);
		});

	const FText PortLabel = LOCTEXT("Port", "Port");
	CategoryBuilder.AddCustomRow(PortLabel, /*bForAdvanced=*/true)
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

	RefreshLocalAddressOptions();

	bBindLocalAddress = Settings->GetLocalAddress().IsSet();
	if (bBindLocalAddress)
	{
		LocalAddress = Settings->GetLocalAddress().GetValue();
	}

	const FText BindLocalAddressLabel = LOCTEXT("BindLocalAddress", "Bind Local Address");
	const FText BindLocalAddressTooltip = LOCTEXT("BindLocalAddressTooltip", "Bind TCP sockets to the selected local address before connecting. When disabled, sockets are not explicitly bound and the operating system chooses the local address.");
	CategoryBuilder.AddCustomRow(BindLocalAddressLabel, /*bForAdvanced=*/true)
	.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.ToolTipText(BindLocalAddressTooltip)
		.Text(BindLocalAddressLabel)
	]
	.ValueContent()
	[
		SNew(SCheckBox)
		.ToolTipText(BindLocalAddressTooltip)
		.IsChecked_Lambda([this]
		{
			return bBindLocalAddress ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		})
		.OnCheckStateChanged_Lambda([this, Settings, &CategoryBuilder](ECheckBoxState InCheckState)
		{
			bBindLocalAddress = InCheckState == ECheckBoxState::Checked;
			Settings->SetLocalAddress(bBindLocalAddress ? TOptional<FString>(LocalAddress) : NullOpt);
			Validate(Settings, CategoryBuilder);
		})
	];

	const FText LocalAddressLabel = LOCTEXT("LocalAddress", "Local Address");
	const FText LocalAddressTooltip = LOCTEXT("LocalAddressTooltip", "The local source address to bind TCP sockets to when Bind Local Address is enabled.");
	CategoryBuilder.AddCustomRow(LocalAddressLabel, /*bForAdvanced=*/true)
	.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.ToolTipText(LocalAddressTooltip)
		.Text(LocalAddressLabel)
	]
	.ValueContent()
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			SNew(SComboBox<TSharedPtr<FString>>)
			.OptionsSource(&LocalAddressOptions)
			.InitiallySelectedItem(FindLocalAddressOption(LocalAddress))
			.ToolTipText(LocalAddressTooltip)
			.IsEnabled_Lambda([this]
			{
				return bBindLocalAddress;
			})
			.OnGenerateWidget_Lambda([](TSharedPtr<FString> InOption)
			{
				return SNew(STextBlock)
					.Font(IDetailLayoutBuilder::GetDetailFont())
					.Text(FText::FromString(*InOption));
			})
			.OnSelectionChanged_Lambda([this, Settings, &CategoryBuilder](TSharedPtr<FString> InOption, ESelectInfo::Type InSelectInfo)
			{
				if (InOption.IsValid() && InSelectInfo != ESelectInfo::Direct && bBindLocalAddress)
				{
					LocalAddress = *InOption;
					Settings->SetLocalAddress(LocalAddress);
					Validate(Settings, CategoryBuilder);
				}
			})
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text_Lambda([this]
				{
					return FText::FromString(LocalAddress);
				})
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(3, 0)
		[
			SAssignNew(LocalAddressErrorWidget, SPopupErrorText)
			.Visibility(EVisibility::Collapsed)
		]
	];
}

TSharedRef<IDetailCustomization> FLiveLinkFaceSourceCustomization::MakeInstance()
{
	return MakeShared<FLiveLinkFaceSourceCustomization>();
}

void FLiveLinkFaceSourceCustomization::RefreshLocalAddressOptions()
{
	LocalAddressOptions.Reset();

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TArray<TSharedPtr<FInternetAddr>> AdapterAddresses;
	if (!SocketSubsystem || !SocketSubsystem->GetLocalAdapterAddresses(AdapterAddresses))
	{
		return;
	}

	TArray<uint32> AddressValues;
	for (const TSharedPtr<FInternetAddr>& AdapterAddress : AdapterAddresses)
	{
		if (AdapterAddress.IsValid() && AdapterAddress->GetProtocolType() == FNetworkProtocolTypes::IPv4)
		{
			uint32 AddressValue = 0;
			AdapterAddress->GetIp(AddressValue);
			const FIPv4Address Address(AddressValue);
			if (Address != FIPv4Address::Any && Address.A != 127)
			{
				AddressValues.AddUnique(AddressValue);
			}
		}
	}

	AddressValues.Sort();
	for (uint32 AddressValue : AddressValues)
	{
		LocalAddressOptions.Add(MakeShared<FString>(FIPv4Address(AddressValue).ToString()));
	}
}

TSharedPtr<FString> FLiveLinkFaceSourceCustomization::FindLocalAddressOption(const FString& InLocalAddress) const
{
	TOptional<FIPv4Address> ParsedAddress;
	FText Error;
	if (!ULiveLinkFaceSourceSettings::ParseLocalAddress(InLocalAddress, ParsedAddress, Error))
	{
		return nullptr;
	}

	const FString Address = ParsedAddress->ToString();
	const TSharedPtr<FString>* Option = LocalAddressOptions.FindByPredicate([&Address](const TSharedPtr<FString>& InOption)
	{
		return *InOption == Address;
	});
	return Option ? *Option : nullptr;
}

void FLiveLinkFaceSourceCustomization::RequestConnect(ULiveLinkFaceSourceSettings* InSettings, IDetailCategoryBuilder& InCategoryBuilder)
{
	if (Validate(InSettings, InCategoryBuilder))
	{
		InSettings->RequestConnect();
	}
}

bool FLiveLinkFaceSourceCustomization::Validate(const ULiveLinkFaceSourceSettings* InSettings, IDetailCategoryBuilder& InCategoryBuilder)
{
	bool bIsAddressValid = false;
	bool bIsSubjectValid = false;
	bool bIsLocalAddressValid = false;
	
	if (ensure(IsValid(InSettings)))
	{
		bIsAddressValid = InSettings->IsAddressValid();
		if (!bIsAddressValid)
		{
			AddressTextBox->SetError(LOCTEXT("InvalidAddress", "Invalid address"));
		}
		else
		{
			AddressTextBox->SetError(TEXT(""));
		}

		FText InvalidReason;
		const FName TestSubjectName(InSettings->GetSubjectName());
		bIsSubjectValid = TestSubjectName.IsValidObjectName(InvalidReason);
		SubjectNameTextBox->SetError(InvalidReason);

		TOptional<FIPv4Address> ParsedLocalAddress;
		FText LocalAddressError;
		bIsLocalAddressValid = ULiveLinkFaceSourceSettings::ValidateLocalAddress(InSettings->GetLocalAddress(), ParsedLocalAddress, LocalAddressError);
		if (!bIsLocalAddressValid)
		{
			// Reveal the advanced row without rebuilding the customization and losing its error state.
			InCategoryBuilder.SetShowAdvanced(true);
			InCategoryBuilder.GetParentLayout().GetPropertyUtilities()->RequestRefresh();
		}

		LocalAddressErrorWidget->SetVisibility(bIsLocalAddressValid ? EVisibility::Collapsed : EVisibility::Visible);
		LocalAddressErrorWidget->SetError(LocalAddressError);
	}

	bIsConnectEnabled = bIsAddressValid && bIsSubjectValid && bIsLocalAddressValid;
	return bIsConnectEnabled;
}

#undef LOCTEXT_NAMESPACE
