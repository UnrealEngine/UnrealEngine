// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Interfaces/IEditorMainFrameProvider.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

class SWindow;

// Registered before EditorInit so the stock editor boot seeds the hub's root window instead of the level editor layout.
class FModularTestHubMainFrame : public IEditorMainFrameProvider
{
public:
	explicit FModularTestHubMainFrame(const FText& InWindowTitle);
	virtual ~FModularTestHubMainFrame() override;

	// Owns a modular feature registration released in the destructor.
	FModularTestHubMainFrame(const FModularTestHubMainFrame&) = delete;
	FModularTestHubMainFrame& operator=(const FModularTestHubMainFrame&) = delete;

	// Docks the runner tab into the root window EditorInit created through this provider.
	TSharedPtr<SWindow> InstallRunnerTab();

	virtual bool IsRequestingMainFrameControl() const override;
	virtual FMainFrameWindowOverrides GetDesiredWindowConfiguration() const override;
	virtual TSharedRef<SWidget> CreateMainFrameContentWidget() const override;

private:
	FText WindowTitle;
};
