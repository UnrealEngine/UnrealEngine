// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "IDetailCustomization.h"

class UMetaHumanNetworkLiveLinkSourceSettings;

class FMetaHumanNetworkLiveLinkSourceCustomization : public IDetailCustomization
{
public:

	// Start IDetailCustomization Interface
	virtual void CustomizeDetails(IDetailLayoutBuilder& InDetailBuilder) override;
	// End IDetailCustomization Interface

	static TSharedRef<IDetailCustomization> MakeInstance();

private:

	bool bIsConnectEnabled = false;

	FTextBlockStyle ButtonTextStyle;
	
	TSharedPtr<SEditableTextBox> AddressTextBox;
	TSharedPtr<SNumericEntryBox<uint16>> PortEntryBox;
	TSharedPtr<SEditableTextBox> SubjectNameTextBox;
	
	bool Validate(const UMetaHumanNetworkLiveLinkSourceSettings* InSettings);

};
