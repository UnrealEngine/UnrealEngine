// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

class FString;
class SWindow;

namespace UE::Sequencer::NavigationTool
{

class FModalTextInputDialog
{
public:
	FModalTextInputDialog();

	/** @return True if the text input was accepted. False if cancel was clicked. */
	bool Open(const FString& InDefaultText, FString& OutText, const TSharedPtr<SWindow>& InParentWindow = nullptr);

	bool IsOpen();

	void Close();

	FText DialogTitle;
	FText InputLabel;

protected:
	TSharedPtr<SWindow> WindowWidget;
};

}
