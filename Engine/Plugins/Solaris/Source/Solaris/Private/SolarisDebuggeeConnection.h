// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ISolarisDebuggee.h"
#include "SolarisDebugPackageMapping.h"
#include "uLang/DAP/DAP.h"

struct FFrame;
class FSolarisDebuggee;
class FSolarisDebugDatabase;
class FSolarisBreakpointManager;
struct FSolarisDebugSnapshot;
enum class ESolarisDebugMessageClientId : int32;

/**
 * Debuggee connection implementation doing the the actual work of debugging Verse BPVM code
 */
class AUTORTFM_DISABLE FSolarisDebuggeeConnection : public uLang::DAP::ITransport, public uLang::DAP::IServerImpl
{
public:
	FSolarisDebuggeeConnection(FSolarisDebuggee* InOwner, ESolarisDebugMessageClientId InClientId, TSharedPtr<FSolarisDebugDatabase> InDatabase);
	virtual ~FSolarisDebuggeeConnection();

	ESolarisDebugMessageClientId GetClientId() const { return ClientId; }
	bool IsDisconnectRequested() const { return bDisconnectRequested; }

	void SetDatabase(TSharedPtr<FSolarisDebugDatabase> InDatabase);

	bool ProcessMessage(const TArray<uint8>& MessageBodyUTF8);

	bool ProcessPackageMapping(const TArray<uint8>& PackageMappingJsonUTF8);

	void OnBreakpointHit(const UObject* ActiveObject, const FFrame& StackFrame);

protected:

	//~ Begin ITransport interface
	bool SendMessage(const uLang::CUTF8String& MessageJSON) const override;
	//~ End ITransport interface

	//~ Begin IServerImpl interface
	uLang::TOptional<uLang::CUTF8String> OnInitialize(const uLang::DAP::SInitializeRequestArguments& Arguments) override;
	uLang::TOptional<uLang::CUTF8String> OnAttach(const uLang::DAP::SAttachRequestArguments& Arguments) override;
	uLang::TOptional<uLang::CUTF8String> OnDisconnect(const uLang::DAP::SDisconnectArguments& Arguments) override;
	uLang::TOptional<uLang::CUTF8String> OnConfigurationDone(const uLang::DAP::SConfigurationDoneArguments& Arguments) override;
	uLang::TOptional<uLang::CUTF8String> OnSetBreakpoints(const uLang::DAP::SSetBreakpointsArguments& Arguments) override;
	uLang::TOptional<uLang::CUTF8String> OnThreads(const uLang::DAP::SNoArguments& Arguments) override;	
	uLang::TOptional<uLang::CUTF8String> OnStackTrace(const uLang::DAP::SStackTraceArguments& Arguments) override;
	uLang::TOptional<uLang::CUTF8String> OnScopes(const uLang::DAP::SScopesArguments& Arguments) override;
	uLang::TOptional<uLang::CUTF8String> OnVariables(const uLang::DAP::SVariablesArguments& Arguments) override;
	uLang::TOptional<uLang::CUTF8String> OnContinue(const uLang::DAP::SContinueArguments& Arguments) override;
	//~ End IServerImpl interface

private:

	static FString DemangleVariableName(const FName PotentiallyMangledName);

	FSolarisDebuggee* Owner;
	ESolarisDebugMessageClientId ClientId;
	uLang::DAP::CServerDispatcher Dispatcher;

	uLang::DAP::SInitializeRequestArguments ClientInfo;

	TUniquePtr<FSolarisBreakpointManager> Breakpoints;
	TUniquePtr<FSolarisDebugSnapshot> Snapshot;

	FSolarisDebugPackageMapping ExplicitPackageMapping;
	FSolarisDebugPackageMapping ImplicitPackageMapping;

	// If (from client perspective) this debug adapter is in "running" state
	bool bRunning;

	// If the client has requested disconnection
	bool bDisconnectRequested;
};
