// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "Misc/Optional.h"
#include "SWebBrowser.h"

#include "AIAssistantConfig.h"
#include "AIAssistantWebJavaScriptDelegateBinder.h"
#include "AIAssistantWebJavaScriptExecutor.h"
#include "AIAssistantWebApi.h"

//
// Notes
//


// NOTE_JAVASCRIPT_CPP_FUNCTIONS
// A UObject can be bound to SWebBrowser.
// That will make that Object's UFUNCTIONs available for calling in JavaScript.
// They will be available as "window.ue.namespace.functionname".
// In our case, we bind the UAIAssistantSubsystem to this web browser, as 'aiassistantsubsystem'.
// So, for example, JavaScript can call - "window.ue.aiassistantsubsystem.executepythonscriptviajavascript(code)".
// IMPORTANT - On the JavaScript side, it must be all lowercase, or the call will fail.


//
// SAIAssistantWebBrowser
//


class SAIAssistantWebBrowser :
	public SCompoundWidget,
	public UE::AIAssistant::IWebJavaScriptDelegateBinder,
	public UE::AIAssistant::IWebJavaScriptExecutor
{
public:


	SLATE_BEGIN_ARGS(SAIAssistantWebBrowser) {}
	SLATE_END_ARGS()


	void Construct(const FArguments& InArgs);

	
	/** Loads a URL.
	 * @param Url Url to load.
	 * @param bOpenInExternalBrowser to open the URL in an external web browser.
	 */
	bool LoadUrl(const FString& Url, const bool bOpenInExternalBrowser) const;
	
	/**
	 * JavaScript string to immediately execute in the web browser.
	 * @param JavaScript 
	 */
	void ExecuteJavaScript(const FString& JavaScript) override;

	// See IWebBrowserWindow::BindUObject() / IWebBrowserWindow::UnbindUObject().
	void BindUObject(const FString& Name, UObject* Object, bool bIsPermanent = true) override;
	void UnbindUObject(const FString& Name, UObject* Object, bool bIsPermanent = true) override;
	// Treat all keys as handled by this widget when it has focus. This prevents hotkeys from firing when users chat with the assistant.
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override { return FReply::Handled(); }
	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override { return FReply::Handled(); }


	// Assistant web API.
	UE::AIAssistant::FWebApi& GetWebApi();
	
	
private:

	
	// Determine whether a URL can be loaded.
	bool CanLoadUrl(const FString& Url) const;

	// Load or reload the assistant configuration.
	void LoadConfig();
	
	// Widgets.
	TSharedPtr<SWebBrowser> WebBrowserWidget;
	
	// Configuration.
	FAIAssistantConfig Config;
	TArray<FRegexPattern> AllowedUrlRegexPatterns;
	
	// Previously opened URL.
	FString LastOpenedUrl;
	// Whether navigation changed.
	bool bOpenedUrlChanged = false;
	// Previously loaded URL that was not a redirect.
	FString LastOpenedNonRedirectUrl;

	TOptional<UE::AIAssistant::FWebApi> WebApi;
	// Whether the agent environment has been configured since loading the page.
	bool bConfiguredAgentEnvironment = false;
};
