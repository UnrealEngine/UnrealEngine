// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Customizations/DeviceSettingsCustomization.h"

#include "LiveLinkFaceDevice.h"
#include "LiveLinkDevice.h"

#include "LiveLinkDeviceSubsystem.h"
#include "Engine/Engine.h"

#include "PropertyHandle.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "IPAddress.h"
#include "IPropertyUtilities.h"
#include "Network/NetworkMisc.h"
#include "SocketSubsystem.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Notifications/SPopUpErrorText.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "DeviceSettingsCustomization"

namespace UE::CaptureManager
{

FDeviceSettingsCustomization::FDeviceSettingsCustomization()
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

			if (IpStringProperty)
			{
				IpStringProperty->SetValue(TEXT(""));
			}
			
			if (PortProperty)
			{
				PortProperty->SetValue(14785);
			}
		}

		if (DiscoveryPanel.IsValid())
		{
			DiscoveryPanel->Refresh();
		}
	});

	LiveLinkFaceDiscovery->Start();
}

FDeviceSettingsCustomization::~FDeviceSettingsCustomization()
{
	LiveLinkFaceDiscovery->OnServersUpdated.Unbind();
	LiveLinkFaceDiscovery->Stop();
}

void FDeviceSettingsCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder)
{
	const TArray<TWeakObjectPtr<UObject>>& SelectedObjects = InDetailBuilder.GetSelectedObjects();
	if (SelectedObjects.IsEmpty())
	{
		return;
	}

	TWeakObjectPtr<ULiveLinkFaceDeviceSettings> WeakDeviceSettings = Cast<ULiveLinkFaceDeviceSettings>(InDetailBuilder.GetSelectedObjects()[0]);

	if (!WeakDeviceSettings.IsValid())
	{
		return;
	}

	if (TStrongObjectPtr<ULiveLinkFaceDeviceSettings> StrongDeviceSettings = WeakDeviceSettings.Pin())
	{
		DeviceGuid = StrongDeviceSettings->ConnectAction.DeviceGuid;
	
		TSharedRef<IPropertyHandle> IpAddressProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(ULiveLinkFaceDeviceSettings, IpAddress));

		PortProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(ULiveLinkFaceDeviceSettings, Port));
		IpStringProperty = IpAddressProperty->GetChildHandle(GET_MEMBER_NAME_CHECKED(FDeviceIpAddress, IpAddressString));

		DiscoveryPanel = SNew(SLiveLinkFaceDiscoveryPanel)
			.Servers(&ListServers)
			.OnServerSingleClicked_Lambda([this](const FString& InServerHost, const uint16 InServerPort)
			{
				IpStringProperty->SetValue(InServerHost);
				PortProperty->SetValue(InServerPort);
			})
			.OnServerDoubleClicked_Lambda([this](const FString& InServerHost, const uint16 InServerPort)
			{
				IpStringProperty->SetValue(InServerHost);
				PortProperty->SetValue(InServerPort);

				ULiveLinkDevice* Device = GetDevice();
				if (Device)
				{
					ELiveLinkDeviceConnectionStatus Status = ILiveLinkDeviceCapability_Connection::Execute_GetConnectionStatus(Device);
					if (Status == ELiveLinkDeviceConnectionStatus::Disconnected)
					{
						ILiveLinkDeviceCapability_Connection::Execute_Connect(Device);
					}
				}
			});

		IDetailCategoryBuilder& CategoryBuilder = InDetailBuilder.EditCategory("Discovery", LOCTEXT("Discovery", "Discovery"));
		CategoryBuilder.AddCustomRow(LOCTEXT("Discovery", "Discovery"))
			.Visibility(TAttribute<EVisibility>::CreateLambda([this]()
			{
				ULiveLinkDevice* Device = GetDevice();
				if (Device)
				{
					ELiveLinkDeviceConnectionStatus Status = ILiveLinkDeviceCapability_Connection::Execute_GetConnectionStatus(Device);

					return Status == ELiveLinkDeviceConnectionStatus::Connected ? EVisibility::Hidden : EVisibility::Visible;
				}

				return EVisibility::Visible;
			}))
			.WholeRowContent()
			[
				DiscoveryPanel.ToSharedRef()
			];

		TSharedRef<IPropertyHandle> DisplayNameProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(ULiveLinkDeviceSettings, DisplayName));
		TSharedRef<IPropertyHandle> ConnectActionProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(ULiveLinkFaceDeviceSettings, ConnectAction));

		IDetailCategoryBuilder& DisplayNameCategory = InDetailBuilder.EditCategory(DisplayNameProperty->GetDefaultCategoryName());

		InDetailBuilder.AddPropertyToCategory(DisplayNameProperty);
		InDetailBuilder.AddPropertyToCategory(IpAddressProperty);
		InDetailBuilder.AddPropertyToCategory(ConnectActionProperty);

		// Advanced connection controls follow the Connect action in the existing category.
		InDetailBuilder.AddPropertyToCategory(PortProperty);
		BindLocalAddressProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(ULiveLinkFaceDeviceSettings, bBindLocalAddress));
		InDetailBuilder.AddPropertyToCategory(BindLocalAddressProperty);
		LocalAddressProperty = InDetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(ULiveLinkFaceDeviceSettings, LocalAddress));
		InDetailBuilder.HideProperty(LocalAddressProperty);
		RefreshLocalAddressOptions();

		const FText LocalAddressLabel = LOCTEXT("LocalAddress", "Local Address");
		const FText LocalAddressTooltip = LocalAddressProperty->GetToolTipText();
		FString LocalAddress;
		LocalAddressProperty->GetValue(LocalAddress);
		IDetailCategoryBuilder& LocalAddressCategory = InDetailBuilder.EditCategory(LocalAddressProperty->GetDefaultCategoryName());
		LocalAddressCategory.AddCustomRow(LocalAddressLabel, /*bForAdvanced=*/true)
			.NameContent()
			[
				LocalAddressProperty->CreatePropertyNameWidget(LocalAddressLabel, LocalAddressTooltip)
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
						bool bBindLocalAddress = false;
						return BindLocalAddressProperty->GetValue(bBindLocalAddress) == FPropertyAccess::Success &&
							bBindLocalAddress && LocalAddressProperty->IsEditable();
					})
					.OnGenerateWidget_Lambda([](TSharedPtr<FString> InOption)
					{
						return SNew(STextBlock)
							.Font(IDetailLayoutBuilder::GetDetailFont())
							.Text(FText::FromString(*InOption));
					})
					.OnSelectionChanged_Lambda([this](TSharedPtr<FString> InOption, ESelectInfo::Type InSelectInfo)
					{
						if (InOption.IsValid() && InSelectInfo != ESelectInfo::Direct)
						{
							LocalAddressProperty->SetValue(*InOption);
						}
					})
					[
						SNew(STextBlock)
						.Font(IDetailLayoutBuilder::GetDetailFont())
						.Text(this, &FDeviceSettingsCustomization::GetLocalAddressText)
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(3, 0)
				[
					SAssignNew(LocalAddressErrorWidget, SPopupErrorText)
				]
			];

		CategoryBuilder.SetSortOrder(1000);
		DisplayNameCategory.SetSortOrder(1001);

		if (ULiveLinkFaceDevice* FaceDevice = Cast<ULiveLinkFaceDevice>(GetDevice()))
		{
			FaceDevice->OnLocalAddressValidated().AddSPLambda(this, [this, &LocalAddressCategory]
			{
				UpdateLocalAddressError(LocalAddressCategory);
			});
		}
		// Present an existing connection/edit error, without validating on panel creation.
		UpdateLocalAddressError(LocalAddressCategory);
	}
}

void FDeviceSettingsCustomization::UpdateLocalAddressError(IDetailCategoryBuilder& InCategoryBuilder)
{
	const ULiveLinkFaceDevice* FaceDevice = Cast<ULiveLinkFaceDevice>(GetDevice());
	const FText Error = FaceDevice ? FaceDevice->GetLocalAddressError() : FText::GetEmpty();
	LocalAddressErrorWidget->SetError(Error);
	LocalAddressErrorWidget->SetVisibility(Error.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
	if (!Error.IsEmpty())
	{
		InCategoryBuilder.SetShowAdvanced(true);
		InCategoryBuilder.GetParentLayout().GetPropertyUtilities()->RequestRefresh();
	}
}

void FDeviceSettingsCustomization::RefreshLocalAddressOptions()
{
	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	TArray<TSharedPtr<FInternetAddr>> AdapterAddresses;
	if (!SocketSubsystem || !SocketSubsystem->GetLocalAdapterAddresses(AdapterAddresses))
	{
		AdapterAddresses.Reset();
	}

	LocalAddressOptions.Reset();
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

TSharedPtr<FString> FDeviceSettingsCustomization::FindLocalAddressOption(const FString& InLocalAddress) const
{
	FIPv4Address Address;
	if (ValidateIPv4Address(InLocalAddress).IsSet() || !FIPv4Address::Parse(InLocalAddress, Address))
	{
		return nullptr;
	}
	const FString CanonicalAddress = Address.ToString();
	const TSharedPtr<FString>* Option = LocalAddressOptions.FindByPredicate([&CanonicalAddress](const TSharedPtr<FString>& InOption)
	{
		return *InOption == CanonicalAddress;
	});
	return Option ? *Option : nullptr;
}

FText FDeviceSettingsCustomization::GetLocalAddressText() const
{
	FString LocalAddress;
	LocalAddressProperty->GetValue(LocalAddress);
	return FText::FromString(LocalAddress);
}

ULiveLinkDevice* FDeviceSettingsCustomization::GetDevice()
{
	ULiveLinkDeviceSubsystem* Subsystem = GEngine->GetEngineSubsystem<ULiveLinkDeviceSubsystem>();

	const TObjectPtr<ULiveLinkDevice>* MaybeDevice = Subsystem->GetDeviceMap().Find(DeviceGuid);

	if (!MaybeDevice)
	{
		return nullptr;
	}

	if (!(*MaybeDevice)->Implements<ULiveLinkDeviceCapability_Connection>())
	{
		return nullptr;
	}

	return *MaybeDevice;
}

}

#undef LOCTEXT_NAMESPACE
