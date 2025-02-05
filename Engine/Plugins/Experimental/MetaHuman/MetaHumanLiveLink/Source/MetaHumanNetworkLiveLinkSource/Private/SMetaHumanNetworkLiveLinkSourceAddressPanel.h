// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SNumericEntryBox.h"

#include "IPAddress.h"

DECLARE_DELEGATE_TwoParams(FOnMetaHumanManuallyCreatedServer, FString InIpAddress, uint16 InPort);

class SMetaHumanNetworkLiveLinkSourceAddressPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetaHumanNetworkLiveLinkSourceAddressPanel) {}
		SLATE_EVENT(FOnMetaHumanManuallyCreatedServer, OnManuallyCreatedServer)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);
	
	TSharedPtr<SEditableTextBox> AddressTextBox;
	TSharedPtr<SNumericEntryBox<uint16>> PortEntryBox;

private:
	void OnAddressCommitted(const FText& InAddress, ETextCommit::Type InCommitType);
	
	TOptional<uint16> GetPort() const;
	void OnPortChanged(uint16 InPort);

	TSharedPtr<FInternetAddr> Address;

	FOnMetaHumanManuallyCreatedServer OnManuallyCreatedServer;
};
