// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IEditorMainFrameProvider.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

class SWindow;

// Seeds the valid IMainFrameModule::GetParentWindow() PIE requires, loading the LevelEditor module but never its tab.
class FModularTestHubMainFrame : public IEditorMainFrameProvider
{
public:
	explicit FModularTestHubMainFrame(const FText& InWindowTitle);
	virtual ~FModularTestHubMainFrame() override;

	// Owns a modular feature registration released in the destructor.
	FModularTestHubMainFrame(const FModularTestHubMainFrame&) = delete;
	FModularTestHubMainFrame& operator=(const FModularTestHubMainFrame&) = delete;

	TSharedPtr<SWindow> CreateFrameWithRunnerTab();

	virtual bool IsRequestingMainFrameControl() const override;
	virtual FMainFrameWindowOverrides GetDesiredWindowConfiguration() const override;
	virtual TSharedRef<SWidget> CreateMainFrameContentWidget() const override;

private:
	FText WindowTitle;
};
