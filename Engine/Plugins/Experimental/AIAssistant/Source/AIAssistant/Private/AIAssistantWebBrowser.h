// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/RecursiveMutex.h"
#include "Containers/UnrealString.h"
#include "Containers/Ticker.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "SWebBrowser.h"
#include "Widgets/Layout/SWidgetSwitcher.h"

#include "AIAssistantCurrentConfig.h"
#include "AIAssistantWebApplication.h"
#include "AIAssistantWebConnectionWidget.h"
#include "AIAssistantWebJavaScriptDelegateBinder.h"
#include "AIAssistantWebJavaScriptExecutor.h"

//
// SAIAssistantWebBrowser
//
// See all NOTE_JAVASCRIPT_CPP_FUNCTIONS.
// A UObject can be bound to SWebBrowser.
// That will make that Object's UFUNCTIONs available for calling in JavaScript.
// They will be available as "window.ue.namespace.functionname".
// In our case, we may choose to bind the UAIAssistantSubsystem to this web browser, as 'aiassistantsubsystem'.
// So, for example, JavaScript would then be able to call - "window.ue.aiassistantsubsystem.executepythonscriptviajavascript(code)".
// IMPORTANT - Yes, it must be all lowercase, or the call will fail.
//


namespace UE::AIAssistant
{
	// Where to load a URL.
	enum class EOpenBrowserMode
	{
		Embedded,  // Open in the Unreal embedded browser.
		System,    // Open in the system web browser.
	};
}


class SAIAssistantWebBrowser :
	public SCompoundWidget,
	public UE::AIAssistant::IWebJavaScriptDelegateBinder,
	public UE::AIAssistant::IWebJavaScriptExecutor
{
private:
	// Page load state.
	enum EPageLoadState
	{
		NotLoaded, // Browser is initialized but no pages have started loading.
		Loading,   // A page has started loading.
		Loaded,    // A page finished loading.
		Error,     // A page finished loading with a failure.
	};

	// Manages load timeout state.
	class FLoadTimeout
	{
	public:
		FLoadTimeout(
			float InitialLoadTimeoutInSeconds,
			int InMaximumAttempts = 5) :
			LoadTimeoutInSeconds(InitialLoadTimeoutInSeconds),
			MaximumAttempts(InMaximumAttempts)
		{
		}

		// Get the next timeout or the maximum value if all attempts have been used.
		float NextLoadTimeoutInSeconds()
		{
			float CurrentLoadTimeoutInSeconds = LoadTimeoutInSeconds;
			if (!HasUsedAllAttempts())
			{
				LoadTimeoutInSeconds =
					(LoadTimeoutInSeconds * 2) +
					// Jitter to avoid synchronized retries.
					FMath::RandRange(0.0f, 0.1f);
				Attempt++;
			}
			return CurrentLoadTimeoutInSeconds;
		}

		// Whether all attempts have been used.
		bool HasUsedAllAttempts() const { return Attempt >= MaximumAttempts; }

	private:
		// Initial load timeout in seconds.
		float LoadTimeoutInSeconds;
		// Sets the limit for the backoff timeout at which point the page will try to
		// reconnect at a fixed period.
		int MaximumAttempts;
		int Attempt = 0;
	};

public:
	SLATE_BEGIN_ARGS(SAIAssistantWebBrowser) {}
		// This *must* be set to construct this widget.
		SLATE_ARGUMENT(TSharedPtr<UE::AIAssistant::FCurrentConfig>, CurrentConfig);
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<class SDockTab>& InParentTab);

	virtual ~SAIAssistantWebBrowser();

	/** Loads a URL.
	 * @param Url Url to load.
	 * @param Mode Where to open the URL.
	 */
	void LoadUrl(const FString& Url, UE::AIAssistant::EOpenBrowserMode Mode) const;

	/**
	 * JavaScript string to immediately execute in the web browser.
	 * @param JavaScript
	 */
	virtual void ExecuteJavaScript(const FString& JavaScript) override;

	// See IWebBrowserWindow::BindUObject() / IWebBrowserWindow::UnbindUObject().
	virtual void BindUObject(const FString& Name, UObject* Object, bool bIsPermanent = true) override;
	virtual void UnbindUObject(const FString& Name, UObject* Object, bool bIsPermanent = true) override;

	// Treat all keys as handled by this widget when it has focus. This prevents hotkeys from firing when users chat with the assistant.
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	// Accept asset drops so the user can drag assets into the chat panel. CEF does not
	// consume Slate-level drag-drop, so this widget sees the operation.
	virtual FReply OnDragOver(
		const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;


	// High level conversation API.

	// Asynchronously create a new conversation.
	void CreateConversation();

	// Add a message to the existing conversation.
	// If a new conversation is being currently being created, clear enqueued messages and
	// enqueue the specified message.
	void AddUserMessageToConversation(
		const FString& VisiblePrompt, const FString& HiddenContext = FString());

	// Get a reference to the current web application, if it's valid.
	// If the reference is not valid and the editor is not shutting down,
	// assert / check on if bCheckUsingWebApplicationIsCalled is true.
	// When the editor is shutting down UsingWebApplication will not be called.
	// Returns true iff UsingWebApplication was invoked.
	bool WithWebApplication(
		TFunction<void(TSharedRef<UE::AIAssistant::FWebApplication>)>&& UsingWebApplication,
		bool bCheckUsingWebApplicationIsCalled = true) const;

protected:
	// Create the WebApplication for this browser. Override to provide a custom
	// WebApplication subclass (e.g. for testing).
	virtual TSharedPtr<UE::AIAssistant::FWebApplication> CreateWebApplication(
		UE::AIAssistant::IWebJavaScriptExecutor& Executor,
		UE::AIAssistant::IWebJavaScriptDelegateBinder& Binder,
		FSimpleMulticastDelegate& OnPreExit);

private:
	// Load the main page.
	void LoadMainUrl();

	// Handle a page load error.
	void OnPageLoadError();

	// Initialize this object to its initial state.
	// This is used on construction and when reloading the page after the system has gone offline.
	void InitializeWebApplication();

	// Initialize the web application if it's not already initialized.
	void EnsureWebApplication();

	// Start / restart the page load timer.
	void StartPageLoadTimer();
	// Stop the page load timer.
	void StopPageLoadTimer();
	// Reset the page load timer.
	FLoadTimeout& ResetPageLoadTimer(bool bOnlyIfExpired = false);

	// Get the current connection state.
	SAIAssistantWebConnectionWidget::EConnectionState GetConnectionState() const;

	// Widgets.
	TSharedPtr<SWebBrowser> WebBrowserWidget;
	TSharedPtr<SAIAssistantWebConnectionWidget> WebConnectionWidget;
	// Switches between web browser and connection widgets.
	TSharedPtr<SWidgetSwitcher> WebBrowserOrWebConnectionSwitcherWidget;

	// Configuration.
	TSharedPtr<UE::AIAssistant::FCurrentConfig> CurrentConfig;

	// Guards MaybeWebApplication.
	mutable UE::FRecursiveMutex WebApplicationMutex;
	// Web application used by the widget.
	TSharedPtr<UE::AIAssistant::FWebApplication> MaybeWebApplication;

	// Handle to the page load ticker.
	FTSTicker::FDelegateHandle PageLoadTickerHandle;
	TOptional<FLoadTimeout> PageLoadTimeout;

	// Page load state.
	EPageLoadState PageLoadState = EPageLoadState::NotLoaded;
};
