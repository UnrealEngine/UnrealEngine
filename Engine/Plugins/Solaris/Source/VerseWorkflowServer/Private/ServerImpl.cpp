// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ServerImpl.h"
#include "IVerseWorkflowServerModule.h"
#include "VerseWorkflowProtocol.h"

#include "CoreMinimal.h"

#include "uLang/Common/Common.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/UTF8String.h"
#include "ULangUEUtils.h" // for FULangConversionUtils::ULangStrToFString()

#include "IMessageLogListing.h"
#include "MessageLogModule.h"
#include "Widgets/SWindow.h"
#include "Framework/Docking/TabManager.h"

#include "uLang/JSON/JSON.h"

namespace VerseWorkflowServer
{

/**
 * Connect server with implementation
 */
void FServerImpl::Configure(ISender* InSender)
{
	Sender = InSender;
}

//------------------------------------------------------------------------------------
// Handlers for requests from client to server
//------------------------------------------------------------------------------------

/* 
* Note : The result of a `request` must specify whether it is a `result` or an `error ` when being returned from a request. For example:
* If a result -> return uLang::CUTF8String(R"("result": <your result JSON>)")
* If an error -> return uLang::CUTF8String(R"("error": <your error JSON>)")
*/

uLang::TOptional<uLang::CUTF8String> FServerImpl::OnLogMessage(const VerseWorkflowProtocol::SLogMessageParams& Params, AsyncHandlerArgs& Args) const
{
	UE_LOGF(LogVerseWorkflowServerImpl, Display, "OnLogMessage: %s", *(Params.Message));
	return uLang::EResult::Unspecified; // Since this is a one-way request no response is required
}

uLang::TOptional<uLang::CUTF8String> FServerImpl::OnFocusEditor(const VerseWorkflowProtocol::SFocusEditorParams& Params, AsyncHandlerArgs& Args) const
{
	TSharedPtr<SWindow> RootWindow = FGlobalTabmanager::Get()->GetRootWindow();
	if (RootWindow.IsValid() && RootWindow->IsWindowMinimized())
	{
		RootWindow->Maximize();
	}
	if (RootWindow.IsValid())
	{
		RootWindow->HACK_ForceToFront();
	}
	return uLang::EResult::Unspecified; // Since this is a one-way request no response is required
}

uLang::TOptional<uLang::CUTF8String> FServerImpl::OnCompileProject(const VerseWorkflowProtocol::SCompileProjectParams& Params, AsyncHandlerArgs& Args) const
{
	if (!CheckSender())
	{
		return uLang::EResult::Error;
	}

	IVerseWorkflowServerModule& VerseWorkflowServerModule = IVerseWorkflowServerModule::Get();
	if (!VerseWorkflowServerModule.OnBuildScripts().IsBound())
	{
		return uLang::CUTF8String(R"("error": "Compiling projects is currently unsupported.")");
	}

	if (VerseWorkflowServerModule.CanBuildScripts().IsBound()
		&& !VerseWorkflowServerModule.CanBuildScripts().Execute())
	{
		return uLang::CUTF8String(R"("warning": "Could not compile as UEFN process is busy... try again after it finishes its current actions")");
	}

	VerseWorkflowServerModule.OnBuildScripts().Execute();
	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	TSharedRef<IMessageLogListing> LogListing = (MessageLogModule.GetLogListing("VerseBuild"));
	int32 NumErrors = LogListing->NumMessages(EMessageSeverity::Error);
	int32 NumWarnings = LogListing->NumMessages(EMessageSeverity::Warning) - NumErrors;
	const uLang::CUTF8String Message = uLang::EscapeJSON(FULangConversionUtils::FStringToULangStr(LogListing->GetAllMessagesAsString()));
	return uLang::CUTF8String(R"("result": {"message": "%s", "numWarnings": %d, "numErrors": %d})", *Message, NumWarnings, NumErrors);
}

uLang::TOptional<uLang::CUTF8String> FServerImpl::OnPushChanges(const bool bVerseOnly, AsyncHandlerArgs& Args) const
{
	if (!CheckSender())
	{
		return uLang::EResult::Error;
	}

	IVerseWorkflowServerModule& VerseWorkflowServerModule = IVerseWorkflowServerModule::Get();
	if (!VerseWorkflowServerModule.OnPushChanges().IsBound() || !VerseWorkflowServerModule.OnPushVerseChanges().IsBound())
	{
		return uLang::CUTF8String(R"("error": "Pushing changes is currently unsupported.")");
	}

	TSharedPtr<FOnResponseString> OnResponse = MakeShared<FOnResponseString>();
	OnResponse->BindLambda([this, Args](const bool bIsError, const FString InMessage) {
		const uLang::CUTF8String Message = FULangConversionUtils::FStringToULangStr(InMessage);
		uLang::CUTF8String ResultJSON = bIsError ? uLang::CUTF8String(R"("error": "%s")", *Message) : uLang::CUTF8String(R"("result": "%s")", *Message);
		Sender->SendAsyncResponse({Args.Request, ResultJSON, Args.ClientId});
	});

	if (bVerseOnly)
	{
		VerseWorkflowServerModule.OnPushVerseChanges().Execute(OnResponse);
	}
	else
	{
		VerseWorkflowServerModule.OnPushChanges().Execute(OnResponse);
	}

	return uLang::EResult::Unspecified; // Return unspecified as our response will be sent asynchronously
}

//------------------------------------------------------------------------------------
// Handlers for responses to requests from server to client
//------------------------------------------------------------------------------------

//uLang::EResult FServerImpl::OnExampleResponseHandler(const uLang::TOptional<VerseWorkflowProtocol::SExampleResponseHandlerResult>& Result, const uLang::TOptional<VerseWorkflowProtocol::SExampleResponseHandlerError>& ErrorResult) const
//{
//	if (ErrorResult)
//	{
//		UE_LOGF(LogVerseWorkflowServerImpl, Error, "OnExampleResponseHandler: Error - %ls", **ErrorResult);
//		return uLang::EResult::Error;
//	}
//	else if (Result)
//	{
//		UE_LOGF(LogVerseWorkflowServerImpl, Display, "OnExampleResponseHandler: Success - %ls", *Result->ResultString);
//		return uLang::EResult::OK;
//	}
//	return uLang::EResult::Error;
//}

} // namespace VerseWorkflowServer
