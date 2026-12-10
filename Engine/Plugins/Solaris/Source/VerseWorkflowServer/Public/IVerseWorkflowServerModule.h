// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

#include "VerseWorkflowProtocol.h"
#include "uLang/Common/Common.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/UTF8String.h"

#include "VerseMessageServer.h"

namespace VerseWorkflowServer
{

DECLARE_DELEGATE_RetVal(bool, FOnBuildScripts);
DECLARE_DELEGATE_RetVal(bool, FCanBuildScripts);
DECLARE_DELEGATE_TwoParams(FOnResponseString, const bool bIsError, const FString Message);
DECLARE_DELEGATE_OneParam(FOnPushChanges, TSharedPtr<FOnResponseString> OnResponse);

// This is used by handlers who need to fire off an asynchronous response
struct AsyncHandlerArgs
{
	VerseWorkflowProtocol::BaseMessage Request;
	uLang::CUTF8String ResultJSON;
	VerseMessageServer::EClientId ClientId;
};

class ISender
{
public:
	/**
	 * Send a notification from server to client
	 */
	virtual bool SendNotification(const char* MethodName, const uLang::CUTF8String& ParamsJSON, const VerseMessageServer::EClientId ClientId = VerseMessageServer::EClientId::Default) = 0;

	/**
	 * Send a request from server to client and queue up response handler
	 */
	virtual bool SendRequest(const char* MethodName, const uLang::CUTF8String& ParamsJSON, const VerseMessageServer::EClientId ClientId = VerseMessageServer::EClientId::Default) = 0;

	/**
	 * Send an asynchronous response back to the client
	 */
	virtual bool SendAsyncResponse(const AsyncHandlerArgs& Args) = 0;
};

} // namespace VerseWorkflowServer

class IVerseWorkflowServerModule : public IModuleInterface
{
public:
	static inline IVerseWorkflowServerModule& Get()
	{
		return FModuleManager::LoadModuleChecked<IVerseWorkflowServerModule>("VerseWorkflowServer");
	}

	static inline bool IsLoaded()
	{
		return FModuleManager::Get().IsModuleLoaded("VerseWorkflowServer");
	}

	virtual bool StartServer() = 0;
	virtual void StopServer() = 0;

	// Public call-points for requests from VerseWorkflowServer to VerseWorkflow client(s)
	virtual void LogMessage(const VerseWorkflowProtocol::SLogMessageParams& Params) = 0;
	virtual void UpdateBuildState(const VerseWorkflowProtocol::EBuildState BuildState) = 0;
	virtual void UpdatePushChangesMode(const VerseWorkflowProtocol::EPushChangesMode UpdateMode) = 0;

	/**
	 * Provide the .vsix path and version that connecting clients should match. The value is cached
	 * and emitted verbatim as the `extensionVersionInfo` notification to each client when it connects,
	 * so the extension can decide whether to install the bundled .vsix and reload the window.
	 */
	virtual void SetVerseExtensionVsixInfo(const VerseWorkflowProtocol::SExtensionVersionInfoParams& Info) = 0;

	// Public delegates used to bind functionality to VerseWorkflowServerModule
	virtual VerseWorkflowServer::FOnBuildScripts& OnBuildScripts() = 0;
	virtual VerseWorkflowServer::FCanBuildScripts& CanBuildScripts() = 0;
	virtual VerseWorkflowServer::FOnPushChanges& OnPushChanges() = 0;
	virtual VerseWorkflowServer::FOnPushChanges& OnPushVerseChanges() = 0;
	virtual VerseMessageServer::FOnClient& OnClientConnected() = 0;
};