// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if LC_VERSION == 2

#include "ILiveCodingModule.h"
#include "Containers/Queue.h"
#include "Containers/Ticker.h"
#include "Delegates/Delegate.h"
#include "Modules/ModuleManager.h"
#include "Internationalization/Text.h"

namespace lpp { struct LppSynchronizedAgent; }


class FLiveCodingModule final : public ILiveCodingModule
{
public:
	FLiveCodingModule();
	~FLiveCodingModule();

	// IModuleInterface implementation
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	// ILiveCodingModule implementation
	virtual void EnableByDefault(bool bInEnabled) override;
	virtual bool IsEnabledByDefault() const override;
	virtual void EnableForSession(bool bInEnabled) override;
	virtual bool IsEnabledForSession() const override;
	virtual const FText& GetEnableErrorText() const override;
	virtual bool AutomaticallyCompileNewClasses() const override;
	virtual bool UsesLazyActivation() const override { return true; }
	virtual bool CanEnableForSession() const override;
	virtual bool HasStarted() const override;
	virtual void ShowConsole() override;
	virtual void Compile() override;
	virtual bool Compile(ELiveCodingCompileFlags CompileFlags, ELiveCodingCompileResult* Result) override;
	virtual bool IsCompiling() const override;
	virtual FOnCompileFinishedDelegate& GetOnCompileFinishedDelegate() override;
	virtual void Tick() override;
	virtual FOnPatchCompleteDelegate& GetOnPatchCompleteDelegate() override;
	virtual FOnActivatedDelegate& GetOnActivatedDelegate() override;
	virtual bool IsReadyForReload() const override;

private:
	struct FBrokerActivationResult
	{
		uint32 BrokerPid = 0;
		bool bRequestReload = false;
		bool bShowBroker = false;
	};

	static unsigned long STDCALL ListenerThreadProc(void* ModulePtr);
	void OnHotKeyPressed();
	void StartListenerThread();
	bool Activate(bool bRequestReload, bool bShowBroker);
	void RunAfterAutoStartPrompt(TUniqueFunction<void(FLiveCodingModule&)>&& Action);
	bool ShouldShowAutoStartPrompt();
	void ShowAutoStartPrompt();
	void EnsureTicking();
	void StopTicking();
	void ProcessBrokerActivationResults();
	void FailCompileRequest(const TCHAR* Reason);
	bool CreateAgent();
	bool CreateLiveCodingMutex();

	TSharedPtr<class ISettingsSection> SettingsSection;

	FText EnableErrorText;
	FDelegateHandle EndFrameDelegateHandle;
	FTSTicker::FDelegateHandle CoreTickerHandle;
	/** Ticker that shows the first-use prompt; valid while the prompt is waiting to be shown. */
	FTSTicker::FDelegateHandle AutoStartPromptTickerHandle;
	FOnPatchCompleteDelegate OnPatchCompleteDelegate;
	FOnActivatedDelegate OnActivatedDelegate;
	FOnCompileFinishedDelegate OnCompileFinishedDelegate;
	uint32 LastSeenBrokerPid = 0;
	bool HotReloadRequested = false;
	bool bEnabledForSession = false;
	bool bEnableRequested = false;
	bool bListenForHotKey = false;
	/** Set once the first-use prompt to enable automatic startup was shown or ruled out for this session. */
	bool bAutoStartPromptHandled = false;

	TAtomic<bool> bPendingBrokerActivation = false;
	TAtomic<bool> bPendingReloadRequest = false;
	TAtomic<bool> bPendingShowBroker = false;
	TAtomic<bool> bBrokerStartupInProgress = false;
	TAtomic<bool> bShuttingDown = false;
	TQueue<FBrokerActivationResult, EQueueMode::Spsc> BrokerActivationResults;

	uint32 AgentBrokerPid = 0;
	lpp::LppSynchronizedAgent* Agent = nullptr;
	/** Set after a failed Agent creation restarted the Broker, so that a second failure is reported instead of retried. Activate() clears it. */
	bool bRetriedAgentCreation = false;
	/** Set when the last Broker activation showed the Broker window, so that the Broker restarted for the retry is shown too. */
	bool bLastActivationShowedBroker = false;

	void* ListenerThread = nullptr;
	void* ListenerShutdownEvent = nullptr;
	void* ListenerActivateEvent = nullptr;
	void* LiveCodingMutex = nullptr;
};

#endif // LC_VERSION == 2
