// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SConnectionCreationPanel.h"
#include "Utils.h"

#include "CaptureSourceFrameworkModule.h"

#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SGridPanel.h"

#include "IPAddress.h"
#include "SocketSubsystem.h" 

#define LOCTEXT_NAMESPACE "LiveLinkHubCaptureSourceWidgets_SConnectionCreationPanel"

namespace UE::CaptureManager
{

static bool ValidateIpAddress(const FString& InIpAddress)
{
	if (InIpAddress.IsEmpty())
	{
		return false;
	}

	ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);

	if (!SocketSubsystem)
	{
		return false;
	}

	TSharedPtr<FInternetAddr> InternetAddr = SocketSubsystem->CreateInternetAddr();

	if (!InternetAddr)
	{
		return false;
	}

	bool bIsValidIP = false;
	InternetAddr->SetIp(*InIpAddress, bIsValidIP);

	return bIsValidIP;
}

// We have to customize the spin box as it does not have an OnKeyDown handler we can easily hook into. So intead we need to override the 
// OnPreviewKeyDown method of the spin box.
class SPortNumberSpinBox : public SSpinBox<uint16>
{
public:
	SLATE_BEGIN_ARGS(SPortNumberSpinBox)
		{}
		SLATE_ARGUMENT(TSharedPtr<SWidget>, WidgetToFocus)
		SLATE_ARGUMENT(uint16, DefaultPort)
		SLATE_ARGUMENT(uint16, MinPortNumber)
	SLATE_END_ARGS()

	SPortNumberSpinBox() : SSpinBox<uint16>()
	{
	}

	void Construct(const FArguments& InArgs)
	{
		WidgetToFocus = InArgs._WidgetToFocus;

		SSpinBox<uint16>::Construct(
			SSpinBox<uint16>::FArguments()
			.MinValue(InArgs._MinPortNumber)
		);

		SetValue(InArgs._DefaultPort);
	}

private:
	// We override the default behaviour when the enter key is pressed on the port number widget, to keep the creation panel open. 
	// We instead forward the user's focus onto the next widget.
	virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		if (WidgetToFocus && InKeyEvent.GetKey() == EKeys::Enter)
		{
			return FReply::Handled().SetUserFocus(WidgetToFocus.ToSharedRef(), EFocusCause::Navigation);
		}

		return SSpinBox<uint16>::OnPreviewKeyDown(MyGeometry, InKeyEvent);
	}

	TSharedPtr<SWidget> WidgetToFocus;
};

const FText SConnectionCreationPanel::CreateText = LOCTEXT("Create", "Create");
const FText SConnectionCreationPanel::NameText = LOCTEXT("Name", "Name");
const FText SConnectionCreationPanel::IpAddressText = LOCTEXT("IpAddress", "IP Address");
const FText SConnectionCreationPanel::PortText = LOCTEXT("Port", "Port");

FReply SConnectionCreationPanel::CreateSource()
{
	const FString CaptureSourceName = SourceNameEntryBox->GetText().ToString();
	const uint16 PortNumber = PortNumberEntryBox->GetValue();
	FString IpAddress = IpAddressEntryBox->GetText().ToString();

	TMap<FString, FPropertyValue> ParamValues;
	ParamValues.Emplace(TEXT("IpAddress"), MakePropertyValue<FString>(IpAddress));
	ParamValues.Emplace(TEXT("Port"), MakePropertyValue<int64>(PortNumber));

	OnSourceConfigured.ExecuteIfBound(FactoryId, CaptureSourceName, ParamValues);

	// Reset the name to make it clear that we no longer have a valid name (it would be a duplicate)
	SourceNameEntryBox->SetText(FText::GetEmpty());
	OnValidityChanged();

	return FReply::Handled();
}

void SConnectionCreationPanel::OnValidityChanged()
{
	CreateButton->SetEnabled(IsReadyToCreate());
}

bool SConnectionCreationPanel::IsReadyToCreate() const
{
	return bSourceNameIsValid && bIpAddressIsValid;
}

bool SConnectionCreationPanel::OnSourceNameChanged(const FText& InSourceName, FText& OutErrorMessage)
{
	bSourceNameIsValid = ValidateCaptureSourceName(InSourceName, OutErrorMessage);
	OnValidityChanged();
	return bSourceNameIsValid;
}

void SConnectionCreationPanel::OnIpAddressCommitted(const FText& InIpAddress, ETextCommit::Type InCommitType)
{
	bIpAddressIsValid = ValidateIpAddress(InIpAddress.ToString());
	OnValidityChanged();

	if (!bIpAddressIsValid)
	{
		IpAddressEntryBox->SetError(TEXT("Invalid IP address"));
	}
}

// We override the default behaviour when the enter key is pressed on the source name widget, to keep the creation panel open. 
// We instead forward the user's focus onto the next widget.
FReply SConnectionCreationPanel::OnSourceNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent)
{
	if (KeyEvent.GetKey() == EKeys::Enter)
	{
		return FReply::Handled().SetUserFocus(IpAddressEntryBox.ToSharedRef(), EFocusCause::Navigation);
	}

	return FReply::Unhandled();
}

// We override the default behaviour when the enter key is pressed on the ip address widget, to keep the creation panel open. 
// We instead forward the user's focus onto the next widget.
FReply SConnectionCreationPanel::OnIpAddressKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent)
{
	if (KeyEvent.GetKey() == EKeys::Enter)
	{
		return FReply::Handled().SetUserFocus(PortNumberEntryBox.ToSharedRef(), EFocusCause::Navigation);
	}

	return FReply::Unhandled();
}

void SConnectionCreationPanel::Construct(const FArguments& InArgs)
{
	constexpr float MinTextBoxWidth = 100.0f;
	constexpr float GridPanelPadding = 2.0f;

	FactoryId = InArgs._FactoryId;
	OnSourceConfigured = InArgs._OnSourceConfigured;

	CreateButton = SNew(SButton)
		.HAlign(EHorizontalAlignment::HAlign_Center)
		.VAlign(EVerticalAlignment::VAlign_Center)
		.ContentPadding(FMargin(6, 2))
		.Text(CreateText)
		.OnClicked(this, &SConnectionCreationPanel::CreateSource);

	// For whatever reason, the default foreground color for the text box does not match the spin box, which 
	// makes it look like the spin box has focus, so here we just make them the same.
	const static FEditableTextBoxStyle InfoWidgetStyle =
		FEditableTextBoxStyle(FAppStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"))
		.SetForegroundColor(FAppStyle::Get().GetWidgetStyle<FSpinBoxStyle>("SpinBox").ForegroundColor);

	SourceNameEntryBox = SNew(SEditableTextBox)
		.MinDesiredWidth(MinTextBoxWidth)
		.OnVerifyTextChanged(this, &SConnectionCreationPanel::OnSourceNameChanged)
		.Style(&InfoWidgetStyle)
		.OnKeyDownHandler(this, &SConnectionCreationPanel::OnSourceNameKeyDown);

	IpAddressEntryBox = SNew(SEditableTextBox)
		.MinDesiredWidth(MinTextBoxWidth)
		// We only check the ip address on commit, as it logs every error to the console
		.OnTextCommitted(this, &SConnectionCreationPanel::OnIpAddressCommitted)
		.Style(&InfoWidgetStyle)
		.OnKeyDownHandler(this, &SConnectionCreationPanel::OnIpAddressKeyDown);

	// Try to set up some useful defaults, mostly for dev testing purposes
	IpAddressEntryBox->SetText(FText::FromString(TEXT("127.0.0.1")));

	PortNumberEntryBox = SNew(SPortNumberSpinBox)
		.WidgetToFocus(CreateButton)
		.DefaultPort(14785)
		.MinPortNumber(1025);

	ChildSlot
		[
			SNew(SGridPanel)
				// First row
				+ SGridPanel::Slot(0, 0)
				.Padding(GridPanelPadding)
				.HAlign(EHorizontalAlignment::HAlign_Left)
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(STextBlock)
						.Text(NameText)
				]
				+ SGridPanel::Slot(0, 1)
				.Padding(GridPanelPadding)
				.HAlign(EHorizontalAlignment::HAlign_Left)
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(STextBlock)
						.Text(IpAddressText)
				]
				+ SGridPanel::Slot(0, 2)
				.Padding(GridPanelPadding)
				.HAlign(EHorizontalAlignment::HAlign_Left)
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SNew(STextBlock)
						.Text(PortText)
				]
				// Second row
				+ SGridPanel::Slot(1, 0)
				.Padding(GridPanelPadding)
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					SourceNameEntryBox.ToSharedRef()
				]
				+ SGridPanel::Slot(1, 1)
				.Padding(GridPanelPadding)
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					IpAddressEntryBox.ToSharedRef()
				]
				+ SGridPanel::Slot(1, 2)
				.Padding(GridPanelPadding)
				.VAlign(EVerticalAlignment::VAlign_Center)
				[
					PortNumberEntryBox.ToSharedRef()
				]
				+ SGridPanel::Slot(1, 3)
				.VAlign(EVerticalAlignment::VAlign_Center)
				.Padding(GridPanelPadding)
				[
					CreateButton.ToSharedRef()
				]
		];

	// Update the starting validity
	FText ErrorMessage;

	if (OnSourceNameChanged(SourceNameEntryBox->GetText(), ErrorMessage))
	{
		SourceNameEntryBox->SetError(ErrorMessage.ToString());
	}

	OnIpAddressCommitted(IpAddressEntryBox->GetText(), ETextCommit::Default);
}

} // UE::CaptureManager

#undef LOCTEXT_NAMESPACE