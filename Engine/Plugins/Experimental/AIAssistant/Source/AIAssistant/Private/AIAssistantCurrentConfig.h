// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreGlobals.h"
#include "Templates/SharedPointer.h"

#include "AIAssistantConfig.h"

namespace UE::AIAssistant
{
	// Central location for the plugin's static configuration.
	//
	// At the moment, FWebApplication currently independently manages subscriptions to
	// FUefnModeSubscription and FInternationalization::Get().OnCultureChanged() to monitor
	// for restricted / unrestricted and language changes but they should probably be moved
	// into this class to make it easier to test that functionality without modifying the
	// global state of the editor.
	class FCurrentConfig : public TSharedFromThis<FCurrentConfig, ESPMode::ThreadSafe>
	{
	public:
		FCurrentConfig(const FString& EditorIniFilename = GEditorIni);
		~FCurrentConfig() = default;

		// Load or reload the static configuration.
		TSharedPtr<const FConfig> Load();

		// Get the currently loaded configuration.
		TSharedPtr<const FConfig> GetOrLoad();

		// Whether the assistant plugin should be enabled.
		// This is set on construction and never modified for the lifetime of this instance.
		bool IsEnabled() const { return bIsEnabled;  }

	private:
		TSharedPtr<const FConfig> Config;
		bool bIsEnabled = true;
	};

}