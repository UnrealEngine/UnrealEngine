// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ISandboxManager.h"
#include "SandboxInstance.h"
#include "Templates/UnrealTemplate.h"

namespace UE::FileSandboxCore
{
/** Manges the sandbox lifetime for the module */
class FSandboxManager : public ISandboxManager, public FNoncopyable
{
public:

	FSandboxManager();
	virtual ~FSandboxManager() override;

	//~ Begin ISandboxManager Interface
	virtual FNewSandboxResult CreateNewSandbox(const FNewSandboxArgs& InArgs) override;
	virtual FLoadSandboxResult LoadSandbox(const FLoadSandboxByDirectoryArgs& InLoadArgs) override;
	virtual FDeleteSandboxResult DeleteSandbox(const FDeleteSandboxByDirectoryArgs& InArgs) override;
	virtual void LeaveSandbox(const FLeaveSandboxArgs& InLeaveArgs = FLeaveSandboxArgs()) override;
	virtual ISandboxInstance* GetActiveSandboxInstance() const override { return ActiveSandbox.Get(); }
	virtual FSandboxInstanceEvent& OnPostSandboxStartup() override { return OnPostSandboxStartupDelegate; }
	virtual FSandboxInstanceEvent& OnPreSandboxShutdown() override { return OnPreSandboxShutdownDelegate; }
	virtual FSandboxShutdownEvent& OnPostSandboxShutdown() override { return OnPostSandboxShutdownDelegate; }
	//~ End ISandboxManager Interface

private:

	/** Current sandbox. Nullptr if not in any sandbox. */
	TUniquePtr<FSandboxInstance> ActiveSandbox;

	/** Invoked after a sandbox has been successfully created. */
	FSandboxInstanceEvent OnPostSandboxStartupDelegate;
	/** Invoked when it has been decided, that a sandbox instance will be taken down, but before any core destruction logic runs. */
	FSandboxInstanceEvent OnPreSandboxShutdownDelegate;
	/** Invoked at the end of shutting down a sandbox, i.e. after all core destruction logic has run. */
	FSandboxShutdownEvent OnPostSandboxShutdownDelegate;

	/** Stops the current sandbox. */
	void OnEngineExit();
};
}


