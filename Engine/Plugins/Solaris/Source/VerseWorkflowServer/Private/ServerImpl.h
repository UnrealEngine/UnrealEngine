// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "IVerseWorkflowServerModule.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseWorkflowServerImpl, Log, All);

namespace VerseWorkflowServer
{

class FServerImpl
{
public:
	FServerImpl() = default;
	~FServerImpl() = default;

	/**
	 * Connect server with implementation
	 */
	void Configure(ISender* InSender);

	inline bool CheckSender() const
	{
		if (!Sender)
		{
			UE_LOGF(LogVerseWorkflowServerImpl, Error, "Sender is null! Cannot handle request.");
			return false;
		}
		return true;
	}

	/**
	 * The `logMessage` request is sent from the client to the server and logs a message under the category "LogVerseWorkflowServerImpl".
	 */
	uLang::TOptional<uLang::CUTF8String> OnLogMessage(const VerseWorkflowProtocol::SLogMessageParams& Params,
		AsyncHandlerArgs& Args) const;

	/**
	 * The `focusEditor` request is sent from the client to the server requesting the editor un-minize/focus.
	 */
	uLang::TOptional<uLang::CUTF8String> OnFocusEditor(const VerseWorkflowProtocol::SFocusEditorParams& Params,
		AsyncHandlerArgs& Args) const;

	/**
	 * The `compileProject` request is sent from the client to the server and returns a result once the compilation is complete.
	 */
	uLang::TOptional<uLang::CUTF8String> OnCompileProject(const VerseWorkflowProtocol::SCompileProjectParams& Params,
		AsyncHandlerArgs& Args) const;

	/**
	 * The `pushChanges` request is sent from a client to the server:
	 * - if bVerseOnly is true, push only Verse changes.
	 * - if bStartGame is true, force end any current game and start a new game after pushing.
	 */
	uLang::TOptional<uLang::CUTF8String> OnPushChanges(const bool bVerseOnly,
		AsyncHandlerArgs& Args) const;

	// (jcotton) Keep this example for reference until we have a real ResponseHandler
	// uLang::EResult OnExampleResponseHandler(const uLang::TOptional<VerseWorkflowProtocol::SExampleResponseHandlerResult>& Result, const uLang::TOptional<VerseWorkflowProtocol::SExampleResponseHandlerError>& ErrorResult) const;

	ISender* Sender = nullptr;
};

} // namespace VerseWorkflowServer