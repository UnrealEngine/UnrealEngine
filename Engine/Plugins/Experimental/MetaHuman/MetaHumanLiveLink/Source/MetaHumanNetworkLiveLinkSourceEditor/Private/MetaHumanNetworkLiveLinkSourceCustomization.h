// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IDetailCustomization.h"
#include "SMetaHumanNetworkLiveLinkSourceAddressPanel.h"

class FMetaHumanNetworkLiveLinkSourceCustomization : public IDetailCustomization
{
public:

	// Start IDetailCustomization Interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;
	// End IDetailCustomization Interface

	static TSharedRef<IDetailCustomization> MakeInstance();

private:
			
	TSharedPtr<SMetaHumanNetworkLiveLinkSourceAddressPanel> AddressPanel;

};
