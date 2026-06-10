// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ISolarisDebuggee.h"
#include "SolarisDebuggeeConnection.h"
#include "SolarisDebugDatabase.h"

/**
 * Debuggee implementation doing the the actual work of debugging Verse BPVM code
 */
class AUTORTFM_DISABLE FSolarisDebuggee : public ISolarisDebuggee
{
public:
	FSolarisDebuggee();
	virtual ~FSolarisDebuggee();

	ISolarisDebugClients* GetClientInterface() const { return ClientInterface; }

	void SetDatabase(TSharedPtr<FSolarisDebugDatabase> InDatabase);

	// Called by connections to let us know they want to listen for breakpoints
	void EnableBreakpointHandling(bool bEnable);

protected:

	//~ Begin ISolarisDebuggee interface
	void Configure(ISolarisDebugClients* InClientInterface) override;
	void ProcessMessageFromClient(const FSolarisDebugMessage& Message) override;
	//~ End ISolarisDebuggee interface

private:

	void OnScriptException(const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info);

	TSharedPtr<FSolarisDebugDatabase> Database;
	ISolarisDebugClients* ClientInterface;

	TArray<TUniquePtr<FSolarisDebuggeeConnection>> Connections;

	FDelegateHandle ScriptExceptionHandle;
	int32 NumBreakpointListeners;
};
