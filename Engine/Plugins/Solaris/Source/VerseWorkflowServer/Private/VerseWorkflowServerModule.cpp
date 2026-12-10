// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreGlobals.h"
#include "IVerseWorkflowServerModule.h"
#include "ServerImpl.h"
#include "uLang/JSON/JSON.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseWorkflowServerModule, Log, All);

namespace uLang
{
// ---- Base Protocol  ------------------------------------------------------------------------------------------------

bool FromJSON(const JSONValue& JSON, VerseWorkflowProtocol::EMessageType* Value)
{
	if (JSON.IsInt())
	{
		*Value = static_cast<VerseWorkflowProtocol::EMessageType>(JSON.GetInt());
		return true;
	}

	return false;
}

bool FromJSON(JSONDocument& JSON, VerseWorkflowProtocol::Message* Value)
{
	JSONGenericMemberIterator ParamsMember = JSON.FindMember("params");
	if (ParamsMember == JSON.MemberEnd())
	{
		return false;
	}
	Value->ParamsJSON = ParamsMember->value;

	return FromJSON(JSON, "seq", &Value->Seq)
		&& FromJSON(JSON, "type", &Value->Type)
		&& FromJSON(JSON, "command", &Value->Command);
}

bool FromJSON(JSONDocument& JSON, VerseWorkflowProtocol::Response* Value)
{
	JSONGenericMemberIterator ResultMember = JSON.FindMember("result");
	JSONGenericMemberIterator ErrorMember = JSON.FindMember("error");
	if (ResultMember != JSON.MemberEnd())
	{
		Value->ResultJSON = &ResultMember->value;
	}
	else if (ErrorMember != JSON.MemberEnd())
	{
		Value->ErrorJSON = &ErrorMember->value;
	}
	else
	{
		return false;
	}

	return FromJSON(JSON, "seq", &Value->Seq)
		&& FromJSON(JSON, "type", &Value->Type)
		&& FromJSON(JSON, "command", &Value->Command);
}

// ---- parameters & results ------------------------------------------------------------------------------------------

bool FromJSON(const JSONValue& JSON, VerseWorkflowProtocol::SNoParams*)
{
	return true;
}

bool FromJSON(const JSONValue& JSON, VerseWorkflowProtocol::ESeverity* Value)
{
	if (JSON.IsInt())
	{
		*Value = static_cast<VerseWorkflowProtocol::ESeverity>(JSON.GetInt());
		return true;
	}

	return false;
}

bool FromJSON(const JSONValue& JSON, VerseWorkflowProtocol::SLogMessageParams* Value)
{
	return FromJSON(JSON, "type", &Value->Type)
		&& FromJSON(JSON, "message", &Value->Message);
}

// bool FromJSON(const JSONValue& JSON, VerseWorkflowProtocol::SExampleResponseHandlerResult* Value)
//{
//	return FromJSON(JSON, "resultString", &Value->ResultString);
// }

} // namespace uLang

namespace VerseWorkflowServer
{

bool ShouldRun()
{
	if (!GIsEditor || IsRunningCommandlet() || IsRunningCookCommandlet() || IsRunningCookOnTheFly())
	{
		return false;
	}
#if defined(FORTNITE_CONTENT_WORKER_BUILD) && FORTNITE_CONTENT_WORKER_BUILD == 1
	return false;
#elif WITH_EDITOR
	return true;
#else
	return false;
#endif
}

class FVerseWorkflow final : public VerseMessageServer::IVerseMessageReceiver
	, public ISender
{
public:
	FVerseWorkflow();
	~FVerseWorkflow() = default;

	//~ Begin IVerseMessageReceiver interface
	void Configure(VerseMessageServer::FVerseMessageServer* InMessageServer) override;
	uLang::TOptional<uLang::CUTF8String> OnReceiveMessage(const uLang::CUTF8StringView& MessageJSON, const VerseMessageServer::EClientId ClientId) override;
	//~ End IVerseMessageReceiver interface

	//~ Begin ISender interface
	bool SendNotification(const char* CommandText, const uLang::CUTF8String& ParamsJSON, const VerseMessageServer::EClientId ClientId = VerseMessageServer::EClientId::Default) override;
	bool SendRequest(const char* CommandText, const uLang::CUTF8String& ParamsJSON, const VerseMessageServer::EClientId ClientId = VerseMessageServer::EClientId::Default) override;
	bool SendAsyncResponse(const AsyncHandlerArgs& Args) override;
	//~ End ISender interface
private:
	VerseMessageServer::FVerseMessageServer* MessageServer = nullptr;
	FServerImpl Impl;

	struct SRequestInFlight
	{
		int32_t Seq;
		const char* CommandText;
	};
	mutable uLang::TArray<SRequestInFlight> RequestsInFlight;
	mutable int32_t CurrentRequestSeq = 0; // Current seq for server->client requests
};

FVerseWorkflow::FVerseWorkflow()
{
	Impl.Configure(this);
}

void FVerseWorkflow::Configure(VerseMessageServer::FVerseMessageServer* InMessageServer)
{
	if (ensure(!MessageServer || !InMessageServer)) // For now, only single configuration allowed
	{
		MessageServer = InMessageServer;
	}
}

namespace
{
//====================================================================================
// Handler mapping
//====================================================================================

using RequestHandlerFn = uLang::TOptional<uLang::CUTF8String> (*)(const uLang::JSONValue& ParamsJSON, const FServerImpl& Handlers, AsyncHandlerArgs& Args);
using ResponseHandlerFn = uLang::EResult (*)(const VerseWorkflowProtocol::Response& Response, const FServerImpl& Handlers);

struct SRequestHandlerEntry
{
	uLang::CUTF8StringView _Method; //< VerseWorkflowServer method of the request
	RequestHandlerFn _HandlerFn;    //< Function to execute for this method
};

struct SResponseHandlerEntry
{
	uLang::CUTF8StringView _Method; //< VerseWorkflowServer method of the original request
	ResponseHandlerFn _HandlerFn;   //< Function to execute for this method
};

#define ULANGLSP_MAKEREQWRAPPER(MethodString, ParamsType, HandlerFunction)                                                                                  \
	{                                                                                                                                                       \
		MethodString, [](const uLang::JSONValue& ParamsJSON, const FServerImpl& Handlers, AsyncHandlerArgs& Args) -> uLang::TOptional<uLang::CUTF8String> { \
			ParamsType Params;                                                                                                                              \
			return uLang::FromJSON(ParamsJSON, &Params) ? Handlers.HandlerFunction(Params, Args) : uLang::EResult::Error;                                   \
		}                                                                                                                                                   \
	}
const SRequestHandlerEntry RequestHandlerMap[] =
	{
		ULANGLSP_MAKEREQWRAPPER("logMessage", VerseWorkflowProtocol::SLogMessageParams, OnLogMessage),
		ULANGLSP_MAKEREQWRAPPER("focusEditor", VerseWorkflowProtocol::SFocusEditorParams, OnFocusEditor),
		ULANGLSP_MAKEREQWRAPPER("compileProject", VerseWorkflowProtocol::SCompileProjectParams, OnCompileProject),
		ULANGLSP_MAKEREQWRAPPER("pushChanges", bool, OnPushChanges),
};
#undef ULANGLSP_MAKEREQWRAPPER

#define ULANGLSP_MAKERESWRAPPER(MethodString, ResultType, ErrorType, HandlerFunction)                                      \
	{                                                                                                                      \
		MethodString, [](const VerseWorkflowProtocol::Response& Response, const FServerImpl& Handlers) -> uLang::EResult { \
			if (Response.ResultJSON)                                                                                       \
			{                                                                                                              \
				/*Is the result type we are expecting?*/                                                                   \
				ResultType Result;                                                                                         \
				if (uLang::FromJSON(*Response.ResultJSON, &Result))                                                        \
				{                                                                                                          \
					return Handlers.HandlerFunction(Result, uLang::EResult::Unspecified);                                  \
				}                                                                                                          \
			}                                                                                                              \
			if (Response.ErrorJSON)                                                                                        \
			{                                                                                                              \
				/*Is this the error type we are expecting?*/                                                               \
				ErrorType ErrorResult;                                                                                     \
				if (uLang::FromJSON(*Response.ErrorJSON, &ErrorResult))                                                    \
				{                                                                                                          \
					return Handlers.HandlerFunction(uLang::EResult::Unspecified, ErrorResult);                             \
				}                                                                                                          \
			}                                                                                                              \
			/*Return Error as we have neither an expected Error nor Result*/                                               \
			return uLang::EResult::Error;                                                                                  \
		}                                                                                                                  \
	}
const SResponseHandlerEntry ResponseHandlerMap[1] = // TODO: (jcotton) Remove '1' once response handlers have been added
	{
		// ULANGLSP_MAKERESWRAPPER("ExampleResponseHandler", VerseWorkflowProtocol::SExampleResponseHandlerResult, VerseWorkflowProtocol::SExampleResponseHandlerError, OnExampleResponseHandler)
};
#undef ULANGLSP_MAKERESWRAPPER

} // namespace

//====================================================================================
// Actual dispatch code
//====================================================================================
uLang::TOptional<uLang::CUTF8String> FVerseWorkflow::OnReceiveMessage(const uLang::CUTF8StringView& MessageJSON, const VerseMessageServer::EClientId ClientId)
{
	// Set up RapidJSON document
	uLang::JSONAllocator Allocator;
	uLang::JSONMemoryPoolAllocator MemoryPoolAllocator(RAPIDJSON_ALLOCATOR_DEFAULT_CHUNK_CAPACITY, &Allocator);
	const size_t StackCapacity = 1024;
	uLang::JSONDocument MessageDocument(&MemoryPoolAllocator, StackCapacity, &Allocator);

	// Parse request message into document
	MessageDocument.Parse((const char*)MessageJSON._Begin, MessageJSON.ByteLen());
	if (!MessageDocument.HasParseError())
	{
		uLang::JSONGenericMemberIterator TypeMember = MessageDocument.FindMember("type");
		bool HasTypeMember = (TypeMember != MessageDocument.MemberEnd() && TypeMember->value.IsInt());
		if (!HasTypeMember)
		{
			return uLang::EResult::Error;
		}

		const VerseWorkflowProtocol::EMessageType Type = static_cast<VerseWorkflowProtocol::EMessageType>(TypeMember->value.GetInt());
		if (Type == VerseWorkflowProtocol::EMessageType::Notification
			|| Type == VerseWorkflowProtocol::EMessageType::Request)
		{
			VerseWorkflowProtocol::Message Message;
			if (!uLang::FromJSON(MessageDocument, &Message))
			{
				return uLang::EResult::Error;
			}

			// Find handler and execute
			for (const SRequestHandlerEntry& Entry : RequestHandlerMap)
			{
				if (Message.Command == Entry._Method)
				{
					AsyncHandlerArgs Args{
						{Message.Command,
						 VerseWorkflowProtocol::EMessageType::Response,
						 Message.Seq},
						"null",
						ClientId
					};

					uLang::TOptional<uLang::CUTF8String> ResultJSON = Entry._HandlerFn(Message.ParamsJSON, Impl, Args);
					if (ResultJSON)
					{
						if (Type == VerseWorkflowProtocol::EMessageType::Notification)
						{
							return uLang::EResult::Error;
						}

						return uLang::CUTF8String(R"({"seq": %d, "type": %d, "command": "%s", %s})",
							Message.Seq,
							VerseWorkflowProtocol::EMessageType::Response,
							*Message.Command,
							**ResultJSON); // This could be `"error": X` or `"result": X`
					}

					// TODO: (jcotton)
					//  We probably want to return 'null' result response's for when a request is received but has invalid parameters/results
					//  so the client can choose how it wants to handle that error rather than simply not sending a response.

					// Returning unspecified from a handled notification
					return uLang::EResult::Unspecified;
				}
			}

			// It's not an error to not handle an incoming request
			return uLang::EResult::Unspecified;
		}
		else if (Type == VerseWorkflowProtocol::EMessageType::Response)
		{
			VerseWorkflowProtocol::Response Response;
			if (!uLang::FromJSON(MessageDocument, &Response))
			{
				return uLang::EResult::Error;
			}

			// For incoming responses, look up their method strings
			int32_t Index = RequestsInFlight.IndexOfByPredicate([&Response](const SRequestInFlight& Request) -> bool { return Request.Seq == Response.Seq; });
			if (Index != uLang::IndexNone)
			{
				const uLang::CUTF8StringView CommandText(RequestsInFlight[Index].CommandText);
				RequestsInFlight.RemoveAtSwap(Index);
				// Find handler and execute
				for (const SResponseHandlerEntry& Entry : ResponseHandlerMap)
				{
					if (CommandText == Entry._Method)
					{
						return Entry._HandlerFn(Response, Impl);
					}
				}
			}

			// Not finding the handler for a response _is_ an error
		}
	}

	return uLang::EResult::Error;
}

bool FVerseWorkflow::SendNotification(const char* CommandText, const uLang::CUTF8String& ParamsJSON, const VerseMessageServer::EClientId ClientId)
{
	if (!ShouldRun())
	{
		return false;
	}
	if (!MessageServer)
	{
		UE_LOGF(LogVerseWorkflowServerModule, Log, "Cannot send message! Verse Message Server has not been configured!");
		return false;
	}

	uLang::CUTF8String Message(R"({"seq": %d, "type": %d, "command": "%s", "params": %s})", ++CurrentRequestSeq, VerseWorkflowProtocol::EMessageType::Notification, CommandText, *ParamsJSON);
	return MessageServer->SendMessageToClient(Message, ClientId);
}

bool FVerseWorkflow::SendRequest(const char* CommandText, const uLang::CUTF8String& ParamsJSON, const VerseMessageServer::EClientId ClientId)
{
	if (!ShouldRun())
	{
		return false;
	}
	if (!MessageServer)
	{
		UE_LOGF(LogVerseWorkflowServerModule, Log, "Cannot send message! Verse Message Server has not been configured!");
		return false;
	}

	RequestsInFlight.Add({++CurrentRequestSeq, CommandText});
	uLang::CUTF8String Message(R"({"seq": %d, "type": %d, "command": "%s", "params": %s})", CurrentRequestSeq, VerseWorkflowProtocol::EMessageType::Request, CommandText, *ParamsJSON);
	return MessageServer->SendMessageToClient(Message, ClientId);
}

bool FVerseWorkflow::SendAsyncResponse(const AsyncHandlerArgs& Args)
{
	if (!ShouldRun())
	{
		return false;
	}
	if (!MessageServer)
	{
		UE_LOGF(LogVerseWorkflowServerModule, Log, "Cannot send message! Verse Message Server has not been configured!");
		return false;
	}

	uLang::CUTF8String Message;
	Message = uLang::CUTF8String(R"({"seq": %d, "type": %d, "command": "%s", %s})",
		Args.Request.Seq,
		VerseWorkflowProtocol::EMessageType::Response,
		*Args.Request.Command,
		*Args.ResultJSON);
	return MessageServer->SendMessageToClient(Message, Args.ClientId);
}

} // namespace VerseWorkflowServer

/**
 * Opens TCP/IP server and communicates with VerseWorkflowClient(s) via JSON-formatted, UTF8-encoded messages
 */
class FVerseWorkflowServerModule final : public IVerseWorkflowServerModule
{
public:
	FVerseWorkflowServerModule() = default;

private:
	//~ Begin IModuleInterface interface
	void StartupModule() override;
	void ShutdownModule() override;
	//~ End IModuleInterface interface

	//~ Begin IVerseWorkflowServerModule interface
	bool StartServer() override;
	void StopServer() override;
	void LogMessage(const VerseWorkflowProtocol::SLogMessageParams& Params) override;
	void UpdateBuildState(const VerseWorkflowProtocol::EBuildState BuildState) override;
	void UpdatePushChangesMode(const VerseWorkflowProtocol::EPushChangesMode UpdateMode) override;
	void SetVerseExtensionVsixInfo(const VerseWorkflowProtocol::SExtensionVersionInfoParams& Info) override;
	VerseWorkflowServer::FOnBuildScripts& OnBuildScripts() override;
	VerseWorkflowServer::FCanBuildScripts& CanBuildScripts() override;
	VerseWorkflowServer::FOnPushChanges& OnPushChanges() override;
	VerseWorkflowServer::FOnPushChanges& OnPushVerseChanges() override;
	VerseMessageServer::FOnClient& OnClientConnected() override;
	//~ End IVerseWorkflowServerModule

	inline bool CheckMessageServer()
	{
		if (!VerseWorkflowServer::ShouldRun())
		{
			return false;
		}
		if (!MessageServer.IsRunning())
		{
			UE_LOGF(LogVerseWorkflowServerModule, Warning, "LogMessage: Cannot send message as Verse Workflow Server has not been initialized!");
			return false;
		}
		if (!MessageServer.NumClients())
		{
			return false; /*No clients to send message to, ignore*/
		}
		return true;
	}

	const int32 DefaultPortNumber = 1962; // TODO: (jcotton) Reach out to cross-platform / engine to discuss what port this should actually be on.

	// Cache this so we can check we've changed before sending a notification to clients so we dont spam them with updates.
	VerseWorkflowProtocol::EPushChangesMode PushChangesMode = VerseWorkflowProtocol::EPushChangesMode::Inactive;
	FDelegateHandle OnClientConnected_Handle;

	// Cached Verse extension info which is sent to every client on connect
	VerseWorkflowProtocol::SExtensionVersionInfoParams VerseExtensionInfo;

	VerseMessageServer::FVerseMessageServer MessageServer;
	VerseWorkflowServer::FVerseWorkflow VerseWorkflow;

	VerseWorkflowServer::FOnBuildScripts OnBuildScripts_Delegate;
	VerseWorkflowServer::FCanBuildScripts CanBuildScripts_Delegate;
	VerseWorkflowServer::FOnPushChanges OnPushChanges_Delegate;
	VerseWorkflowServer::FOnPushChanges OnPushVerseChanges_Delegate;
};

void FVerseWorkflowServerModule::StartupModule()
{
	OnClientConnected_Handle = MessageServer.OnClientConnected().AddLambda([this](const VerseMessageServer::EClientId ClientId) {
		VerseWorkflow.SendNotification("updatePushChangesMode", uLang::CUTF8String(R"(%d)", static_cast<int32>(PushChangesMode)), ClientId);
		if (!VerseExtensionInfo.VsixPath.IsEmpty() && !VerseExtensionInfo.ExpectedVersion.IsEmpty())
		{
			VerseWorkflow.SendNotification("extensionVersionInfo",
				uLang::CUTF8String(R"({"vsixPath": "%s", "expectedVersion": "%s"})",
					*uLang::EscapeJSON(VerseExtensionInfo.VsixPath),
					*uLang::EscapeJSON(VerseExtensionInfo.ExpectedVersion)),
				ClientId);
		}
	});
	StartServer();
}

void FVerseWorkflowServerModule::ShutdownModule()
{
	MessageServer.OnClientConnected().Remove(OnClientConnected_Handle);
	StopServer();
}

bool FVerseWorkflowServerModule::StartServer()
{
	if (!VerseWorkflowServer::ShouldRun())
	{
		return false;
	}
	if (MessageServer.IsRunning())
	{
		UE_LOGF(LogVerseWorkflowServerModule, Log, "Verse Workflow Server is already running.");
		return false;
	}

	if (!MessageServer.Initialize(DefaultPortNumber))
	{
		UE_LOGF(LogVerseWorkflowServerModule, Error, "Failed to initialize Verse Workflow Server!");
		return false;
	}

	MessageServer.Configure(&VerseWorkflow);
	return true;
}

void FVerseWorkflowServerModule::StopServer()
{
	MessageServer.Stop();
}

// Accessible requests from VerseWorkflowServer to VerseWorkflowClient(s)
void FVerseWorkflowServerModule::LogMessage(const VerseWorkflowProtocol::SLogMessageParams& Params)
{
	if (CheckMessageServer())
	{
		VerseWorkflow.SendNotification("logMessage", uLang::CUTF8String(R"({"type": %d, "message": "%s"})", Params.Type, *Params.Message));
	}
}

void FVerseWorkflowServerModule::UpdateBuildState(const VerseWorkflowProtocol::EBuildState BuildState) 
{
	if (CheckMessageServer())
	{
		VerseWorkflow.SendNotification("updateBuildState", uLang::CUTF8String(R"(%d)", static_cast<int32>(BuildState)));
	}
}

void FVerseWorkflowServerModule::UpdatePushChangesMode(const VerseWorkflowProtocol::EPushChangesMode UpdateMode)
{
	if (PushChangesMode == UpdateMode)
	{
		return;
	}

	// Replayed to clients on connect, so the mode must be updated even when nobody is attached yet.
	PushChangesMode = UpdateMode;

	if (CheckMessageServer())
	{
		VerseWorkflow.SendNotification("updatePushChangesMode", uLang::CUTF8String(R"(%d)", static_cast<int32>(UpdateMode)));
	}
}

void FVerseWorkflowServerModule::SetVerseExtensionVsixInfo(const VerseWorkflowProtocol::SExtensionVersionInfoParams& Info)
{
	VerseExtensionInfo = Info;
}

// Public delegates used to bind functionality to VerseWorkflowServerModule
VerseWorkflowServer::FOnBuildScripts& FVerseWorkflowServerModule::OnBuildScripts()
{
	return OnBuildScripts_Delegate;
}

VerseWorkflowServer::FCanBuildScripts& FVerseWorkflowServerModule::CanBuildScripts()
{
	return CanBuildScripts_Delegate;
}

VerseWorkflowServer::FOnPushChanges& FVerseWorkflowServerModule::OnPushChanges()
{
	return OnPushChanges_Delegate;
}

VerseWorkflowServer::FOnPushChanges& FVerseWorkflowServerModule::OnPushVerseChanges()
{
	return OnPushVerseChanges_Delegate;
}

VerseMessageServer::FOnClient& FVerseWorkflowServerModule::OnClientConnected()
{
	return MessageServer.OnClientConnected();
}

IMPLEMENT_MODULE(FVerseWorkflowServerModule, VerseWorkflowServer);
