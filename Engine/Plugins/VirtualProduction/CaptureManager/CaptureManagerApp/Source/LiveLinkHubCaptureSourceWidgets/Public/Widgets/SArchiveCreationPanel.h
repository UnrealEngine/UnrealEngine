// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"

#include "Widgets/SDefaultCaptureSourceCreator.h"

class SButton;
class SEditableTextBox;
class STextBlock;

namespace UE::CaptureManager
{

class LIVELINKHUBCAPTURESOURCEWIDGETS_API SArchiveCreationPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SArchiveCreationPanel) {}
		SLATE_ARGUMENT(FString, FactoryId)
		SLATE_ARGUMENT(FOnCaptureSourceConfigured, OnSourceConfigured)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	FReply CreateSource();

	void OnValidityChanged();
	bool OnSourceNameChanged(const FText& InText, FText& OutErrorMessage);
	FReply OnSourceNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent);

	FString GetLastLocation() const;
	void SetLastLocation(const FString& Location);

	TSharedPtr<SButton> CreateButton;
	TSharedPtr<SEditableTextBox> SourceNameEntryBox;
	FString FactoryId;
	FOnCaptureSourceConfigured OnSourceConfigured;

	bool bSourceNameIsValid = false;

	static const FText BrowseToLocationText;
	static const FText CreateText;
	static const FText NameText;

	// A place to persist the last browse location, at least for the duration of the program.
	static TMap<FString, FString> LastLocationByFactoryId;
	// We protect the last location map with a mutex out of an abundance of caution
	static FCriticalSection LastLocationCriticalSection;
};

}
