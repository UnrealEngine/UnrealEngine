// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"

#include "Widgets/SDefaultCaptureSourceCreator.h"

class SButton;
class SEditableTextBox;

namespace UE::CaptureManager
{
class SPortNumberSpinBox;

class LIVELINKHUBCAPTURESOURCEWIDGETS_API SConnectionCreationPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SConnectionCreationPanel) {}
		SLATE_ARGUMENT(FString, FactoryId)
		SLATE_ARGUMENT(FOnCaptureSourceConfigured, OnSourceConfigured)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FReply CreateSource();
	void OnValidityChanged();
	bool IsReadyToCreate() const;

	bool OnSourceNameChanged(const FText& InText, FText& OutErrorMessage);
	void OnIpAddressCommitted(const FText& InIpAddress, ETextCommit::Type InCommitType);
	FReply OnSourceNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent);
	FReply OnIpAddressKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent);

	TSharedPtr<SButton> CreateButton;
	TSharedPtr<SEditableTextBox> SourceNameEntryBox;
	TSharedPtr<SEditableTextBox> IpAddressEntryBox;
	TSharedPtr<SPortNumberSpinBox> PortNumberEntryBox;

	FString FactoryId;
	FOnCaptureSourceConfigured OnSourceConfigured;

	bool bSourceNameIsValid = false;
	bool bIpAddressIsValid = false;

	static const FText CreateText;
	static const FText NameText;
	static const FText IpAddressText;
	static const FText PortText;
};

}
