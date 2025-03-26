// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceCustomization.h"

#include "SMetaHumanNetworkLiveLinkSourceDiscoveryPanel.h"
#include "SMetaHumanNetworkLiveLinkSourceAddressPanel.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "MetaHumanNetworkLiveLinkSourceSettings.h"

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
		.OnServerSelected_Lambda([this, Settings](const FString& InServerHost, const uint16 InServerPort)
		{
			Settings->SetHost(InServerHost);
			Settings->SetPort(InServerPort);
			AddressPanel->Validate(*Settings);
		})
	];

	AddressPanel = SNew(SMetaHumanNetworkLiveLinkSourceAddressPanel)
		.Settings(Settings)
		.OnConnect_Lambda([Settings]
		{
			Settings->RequestConnect();
		});
	
	CategoryBuilder.AddCustomRow(LOCTEXT("Address", "Address"))
	               .WholeRowContent()
	[
		AddressPanel.ToSharedRef()
	];
}

TSharedRef<IDetailCustomization> FMetaHumanNetworkLiveLinkSourceCustomization::MakeInstance()
{
	return MakeShared<FMetaHumanNetworkLiveLinkSourceCustomization>();
}

#undef LOCTEXT_NAMESPACE
