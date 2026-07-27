// Copyright Epic Games, Inc. All Rights Reserved.

#include "Customizations/DeviceSettingsCustomization.h"

#include "LiveLinkFaceDevice.h"
#include "LiveLinkDevice.h"

#include "LiveLinkDeviceSubsystem.h"
#include "Engine/Engine.h"

#include "PropertyHandle.h"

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
		InDetailBuilder.AddPropertyToCategory(PortProperty);
		InDetailBuilder.AddPropertyToCategory(ConnectActionProperty);

		CategoryBuilder.SetSortOrder(1000);
		DisplayNameCategory.SetSortOrder(1001);
	}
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
