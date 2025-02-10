// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"

#include "MetaHumanNetworkLiveLinkSourceSettings.h"

DECLARE_DELEGATE(FOnConnect);

class SMetaHumanNetworkLiveLinkSourceAddressPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanNetworkLiveLinkSourceAddressPanel) {}
		SLATE_EVENT(FOnConnect, OnConnect)
		SLATE_ARGUMENT(UMetaHumanNetworkLiveLinkSourceSettings*, Settings)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);

	void Validate(const UMetaHumanNetworkLiveLinkSourceSettings& Settings);
	
private:

	bool bIsConnectEnabled = false;
	
	TSharedPtr<SEditableTextBox> AddressTextBox;
	TSharedPtr<SNumericEntryBox<uint16>> PortEntryBox;
	
};
