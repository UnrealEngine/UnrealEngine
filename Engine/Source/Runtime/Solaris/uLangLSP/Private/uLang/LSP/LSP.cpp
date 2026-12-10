// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "uLang/LSP/LSP.h"
#include "uLang/Common/Common.h"
#include "uLang/JSON/JSON.h"

namespace uLang
{

// SPosition/SRange are aliases for STextPosition/STextRange.
bool FromJSON(const JSONValue& JSON, STextPosition* Value)
{
    return FromJSON(JSON, "line", &Value->_Row)
        && FromJSON(JSON, "character", &Value->_Column);
}

bool FromJSON(const JSONValue& JSON, STextRange* Value)
{
    STextPosition Begin, End;
    if (!FromJSON(JSON, "start", &Begin) || !FromJSON(JSON, "end", &End))
    {
        return false;
    }
    Value->SetBegin(Begin);
    Value->SetEnd(End);
    return true;
}

namespace LSP
{

bool FromJSON(const JSONValue& JSON, SFlagSet32* Value)
{
    if (!JSON.IsNull())
    {
        if (!JSON.IsArray())
        {
            return false;
        }
        JSONValue::ConstArray IntArray = JSON.GetArray();
        for (const JSONValue& Item : IntArray)
        {
            if (!Item.IsInt())
            {
                return false;
            }
            int FlagValue = Item.GetInt();
            if (FlagValue >= 32)
            {
                return false;
            }
            Value->_Flags |= (1 << FlagValue);
        }
    }

    return true;
}

bool FromJSON(const JSONValue& JSON, EDiagnosticSeverity* Value)
{
    if (JSON.IsInt())
    {
        *Value = EDiagnosticSeverity(JSON.GetInt());
        return true;
    }

    return false;
}

bool FromJSON(const JSONValue& JSON, ETraceLevel* Value)
{
    if (JSON.IsString())
    {
        const CUTF8StringView ValueString(JSON.GetString(), JSON.GetStringLength());
        if (ValueString == "off")
        {
            *Value = ETraceLevel::Off;
            return true;
        }
        if (ValueString == "messages")
        {
            *Value = ETraceLevel::Messages;
            return true;
        }
        if (ValueString == "verbose")
        {
            *Value = ETraceLevel::Verbose;
            return true;
        }
    }

    return false;
}

bool FromJSON(const JSONValue& JSON, EFileChangeType* Value)
{
    if (JSON.IsInt())
    {
        *Value = EFileChangeType(JSON.GetInt());
        return true;
    }

    return false;
}

bool FromJSON(const JSONValue& JSON, EMarkupKind* Value)
{
    if (!JSON.IsString())
    {
        return false;
    }
    const unsigned int Size = JSON.GetStringLength();
    const char* const StringVal = JSON.GetString();
    if (memcmp(StringVal, "plaintext", Size) == 0)
    {
        *Value = EMarkupKind::PlainText;
        return true;
    }
    else if (memcmp(StringVal, "markdown", Size) == 0)
    {
        *Value = EMarkupKind::Markdown;
        return true;
    }
    else
    {
        return false;
    }
}

bool FromJSON(const JSONValue& JSON, SNoParams* Value)
{
    return true;
}

bool FromJSON(const JSONValue& JSON, SDiagnostic* Value)
{
    return FromJSON(JSON, "range", &Value->_Range)
        && FromJSON(JSON, "severity", &Value->_Severity)
        && FromJSON(JSON, "message", &Value->_Message);
}

bool FromJSON(const JSONValue& JSON, STextDocumentIdentifier* Value)
{
    return FromJSON(JSON, "uri", &Value->_Uri);
}

bool FromJSON(const JSONValue& JSON, STextDocumentItem* Value)
{
    return FromJSON(JSON, "uri", &Value->_Uri)
        && FromJSON(JSON, "languageId", &Value->_LanguageId)
        && FromJSON(JSON, "version", &Value->_Version)
        && FromJSON(JSON, "text", &Value->_Text);
}

bool FromJSON(const JSONValue& JSON, SVersionedTextDocumentIdentifier* Value)
{
    return FromJSON(JSON, static_cast<STextDocumentIdentifier*>(Value))
        && FromJSON(JSON, "version", &Value->_Version);
}

bool FromJSON(const JSONValue& JSON, ECompletionTriggerKind* Value)
{
    if (JSON.IsInt())
    {
        *Value = static_cast<ECompletionTriggerKind>(JSON.GetInt());
        return true;
    }
    else
    {
        return false;
    }
}

bool FromJSON(const JSONValue& JSON, SCompletionContext* Value)
{
    return FromJSON(JSON, "triggerKind", &Value->_TriggerKind)
        && FromJSON(JSON, "triggerCharacter", &Value->_TriggerCharacter);
}

bool FromJSON(const JSONValue& JSON, SFileEvent* Value)
{
    return FromJSON(JSON, "uri", &Value->_Uri)
        && FromJSON(JSON, "type", &Value->_Type);
}

bool FromJSON(const JSONValue& JSON, SWorkspaceFoldersChangeEvent* Value)
{
    return FromJSON(JSON, "added", &Value->_Added)
        && FromJSON(JSON, "removed", &Value->_Removed);
}

bool FromJSON(const JSONValue& JSON, STextDocumentContentChangeEvent* Value)
{
    return FromJSON(JSON, "range", &Value->_Range)
        && FromJSON(JSON, "rangeLength", &Value->_RangeLength)
        && FromJSON(JSON, "text", &Value->_Text);
}

bool FromJSON(const JSONValue& JSON, SCodeActionContext* Value)
{
    return FromJSON(JSON, "diagnostics", &Value->_Diagnostics);
}

bool FromJSON(const JSONValue& JSON, SFormattingOptions* Value)
{
    return FromJSON(JSON, "tabSize", &Value->_TabSize)
        && FromJSON(JSON, "insertSpaces", &Value->_InsertSpaces);
}

bool FromJSON(const JSONValue& JSON, SSymbolKindClientCapabilities* Value)
{
    return FromJSON(JSON, "valueSet", &Value->_ValueSet);
}

bool FromJSON(const JSONValue& JSON, SSymbolClientCapabilities* Value)
{
    return FromJSON(JSON, "dynamicRegistration", &Value->_DynamicRegistration)
        && FromJSON(JSON, "symbolKind", &Value->_SymbolKind);
}

bool FromJSON(const JSONValue& JSON, SWorkspaceClientCapabilities* Value)
{
    return FromJSON(JSON, "symbol", &Value->_Symbol);
}

bool FromJSON(const JSONValue& JSON, SCompletionItemClientCapabilities* Value)
{
    return FromJSON(JSON, "snippetSupport", &Value->_SnippetSupport)
        && FromJSON(JSON, "commitCharactersSupport", &Value->_CommitCharactersSupport)
        && FromJSON(JSON, "documentationFormat", &Value->_DocumentationFormat)
        && FromJSON(JSON, "insertReplaceSupport", &Value->_InsertReplaceSupport)
        && FromJSON(JSON, "labelDetailsSupport", &Value->_LabelDetailsSupport);
}

bool FromJSON(const JSONValue& JSON, SCompletionClientCapabilities* Value)
{
    return FromJSON(JSON, "dynamicRegistration", &Value->_DynamicRegistration)
        && FromJSON(JSON, "completionItem", &Value->_CompletionItem);
}

bool FromJSON(const JSONValue& JSON, SDocumentSymbolClientCapabilities* Value)
{
    return FromJSON(JSON, "dynamicRegistration", &Value->_DynamicRegistration)
        && FromJSON(JSON, "symbolKind", &Value->_SymbolKind)
        && FromJSON(JSON, "hierarchicalDocumentSymbolSupport", &Value->_HierarchicalDocumentSymbolSupport);
}

bool FromJSON(const JSONValue& JSON, STextDocumentClientCapabilities* Value)
{
    return FromJSON(JSON, "completion", &Value->_Completion)
        && FromJSON(JSON, "documentSymbol", &Value->_DocumentSymbol);
}

bool FromJSON(const JSONValue& JSON, SClientCapabilities* Value)
{
    return FromJSON(JSON, "workspace", &Value->_Workspace)
        && FromJSON(JSON, "textDocument", &Value->_TextDocument);
}

bool FromJSON(const JSONValue& JSON, SWorkspaceFolder* Value)
{
    return FromJSON(JSON, "uri", &Value->_Uri)
        && FromJSON(JSON, "name", &Value->_Name);
}

bool FromJSON(const JSONValue& JSON, SInitializeParams* Value)
{
    return FromJSON(JSON, "processId", &Value->_ProcessId)
        && FromJSON(JSON, "rootPath", &Value->_RootPath)
        && FromJSON(JSON, "rootUri", &Value->_RootUri)
        && FromJSON(JSON, "capabilities", &Value->_Capabilities)
        && FromJSON(JSON, "trace", &Value->_Trace)
        && FromJSON(JSON, "workspaceFolders", &Value->_WorkspaceFolders);
}

bool FromJSON(const JSONValue& JSON, SDidChangeWatchedFilesParams* Value)
{
    return FromJSON(JSON, "changes", &Value->_Changes);
}

bool FromJSON(const JSONValue& JSON, SDidChangeWorkspaceFoldersParams* Value)
{
    return FromJSON(JSON, "event", &Value->_Event);
}

bool FromJSON(const JSONValue& JSON, SWorkspaceSymbolParams* Value)
{
    return FromJSON(JSON, "query", &Value->_Query);
}

bool FromJSON(const JSONValue& JSON, SExecuteCommandParams* Value)
{
    return FromJSON(JSON, "command", &Value->_Command);
}

bool FromJSON(const JSONValue& JSON, SDidOpenTextDocumentParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument);
}

bool FromJSON(const JSONValue& JSON, SDidChangeTextDocumentParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument)
        && FromJSON(JSON, "contentChanges", &Value->_ContentChanges);
}

bool FromJSON(const JSONValue& JSON, SDidCloseTextDocumentParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument);
}

bool FromJSON(const JSONValue& JSON, STextDocumentPositionParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument)
        && FromJSON(JSON, "position", &Value->_Position);
}

bool FromJSON(const JSONValue& JSON, SCompletionParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument)
        && FromJSON(JSON, "position", &Value->_Position)
        && FromJSON(JSON, "context", &Value->_CompletionContext);
}

bool FromJSON(const JSONValue& JSON, SDocumentSymbolParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument);
}

bool FromJSON(const JSONValue& JSON, SCodeActionParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument)
        && FromJSON(JSON, "range", &Value->_Range)
        && FromJSON(JSON, "context", &Value->_Context);
}

bool FromJSON(const JSONValue& JSON, SDocumentFormattingParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument)
        && FromJSON(JSON, "options", &Value->_Options);
}

bool FromJSON(const JSONValue& JSON, SDocumentRangeFormattingParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument)
        && FromJSON(JSON, "range", &Value->_Range)
        && FromJSON(JSON, "options", &Value->_Options);
}

bool FromJSON(const JSONValue& JSON, SDocumentOnTypeFormattingParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument)
        && FromJSON(JSON, "position", &Value->_Position)
        && FromJSON(JSON, "ch", &Value->_Ch)
        && FromJSON(JSON, "options", &Value->_Options);
}

bool FromJSON(const JSONValue& JSON, SRenameParams* Value)
{
    return FromJSON(JSON, "textDocument", &Value->_TextDocument)
        && FromJSON(JSON, "position", &Value->_Position)
        && FromJSON(JSON, "newName", &Value->_NewName);
}

bool FromJSON(const JSONValue& JSON, EProgressTokenTag* Value)
{
    if (JSON.IsInt())
    {
        *Value = static_cast<EProgressTokenTag>(JSON.GetInt());
        return true;
    }
    else
    {
        return false;
    }
}

bool FromJSON(const JSONValue& JSON, SProgressToken* Value)
{
    if (JSON.IsInt())
    {
        Value->_Tag = EProgressTokenTag::Integer;
        Value->_Integer = JSON.GetInt();
    }
    else if(JSON.IsString())
    {
        Value->_Tag = EProgressTokenTag::String;
        Value->_String = JSON.GetString();
    }
    else
    {
        return false;
    }
    return true;
}

bool FromJSON(const JSONValue& JSON, SDocumentDiagnosticParams* Value)
{
    return FromJSON(JSON, "identifer", &Value->_Identifier)
        && FromJSON(JSON, "partialResultToken", &Value->_PartialResultToken)
        && FromJSON(JSON, "previousResultId", &Value->_PreviousResultId)
        && FromJSON(JSON, "textDocument", &Value->_TextDocument)
        && FromJSON(JSON, "workDoneToken", &Value->_WorkDoneToken);
}

bool FromJSON(const JSONValue& JSON, SPreviousResultId* Value)
{
    return FromJSON(JSON, "uri", &Value->_Uri)
        && FromJSON(JSON, "value", &Value->_Value);
}

bool FromJSON(const JSONValue& JSON, SWorkspaceDiagnosticParams* Value)
{
    return FromJSON(JSON, "identifier", &Value->_Identifier)
        && FromJSON(JSON, "partialResultToken", &Value->_PartialResultToken)
        && FromJSON(JSON, "previousResultIds", &Value->_PreviousResultIds)
        && FromJSON(JSON, "workDoneToken", &Value->_WorkDoneToken);
}

namespace
{

//====================================================================================
// Handler mapping
//====================================================================================

using RequestHandlerFn = TOptional<CUTF8String>(*)(const CUTF8String& RequestIdJSON, const JSONValue& Value, IServerImpl* Handlers);
using ResponseHandlerFn = EResult(*)(const JSONValue& Value, IServerImpl* Handlers);

struct SRequestHandlerEntry
{
    CUTF8StringView   _Method;    //< LSP method of the request
    RequestHandlerFn  _HandlerFn; //< Function to execute for this method
};

struct SResponseHandlerEntry
{
    CUTF8StringView   _Method;    //< LSP method of the original request
    ResponseHandlerFn _HandlerFn; //< Function to execute for this method
};

#define ULANGLSP_MAKEREQWRAPPER(MethodString, ParamsType, HandlerFunction) { MethodString, [](const CUTF8String&, const JSONValue& Value, IServerImpl* Handlers)->TOptional<CUTF8String>{ ParamsType Params; return FromJSON(Value, &Params) ? Handlers->HandlerFunction(Params) : TOptional<CUTF8String>(EResult::Error); }}
#define ULANGLSP_MAKEREQWRAPPERWITHID(MethodString, ParamsType, HandlerFunction) { MethodString, [](const CUTF8String& RequestIdJSON, const JSONValue& Value, IServerImpl* Handlers)->TOptional<CUTF8String>{ ParamsType Params; return FromJSON(Value, &Params) ? Handlers->HandlerFunction(RequestIdJSON, Params) : TOptional<CUTF8String>(EResult::Error); }}
const SRequestHandlerEntry RequestHandlerMap[] =
{
    ULANGLSP_MAKEREQWRAPPER("exit", SExitParams, OnExit),
    ULANGLSP_MAKEREQWRAPPER("initialize", SInitializeParams, OnInitialize),
    ULANGLSP_MAKEREQWRAPPER("initialized", SInitializedParams, OnInitialized),
    ULANGLSP_MAKEREQWRAPPER("shutdown", SShutdownParams, OnShutdown),
    ULANGLSP_MAKEREQWRAPPERWITHID("workspace/diagnostic", SWorkspaceDiagnosticParams, OnWorkspaceDiagnostic),
    ULANGLSP_MAKEREQWRAPPER("workspace/didChangeWatchedFiles", SDidChangeWatchedFilesParams, OnDidChangeWatchedFiles),
    ULANGLSP_MAKEREQWRAPPER("workspace/didChangeWorkspaceFolders", SDidChangeWorkspaceFoldersParams, OnDidChangeWorkspaceFolders),
    ULANGLSP_MAKEREQWRAPPER("workspace/executeCommand", SExecuteCommandParams, OnExecuteCommand),
    ULANGLSP_MAKEREQWRAPPER("workspace/symbol", SWorkspaceSymbolParams, OnWorkspaceSymbol),
    ULANGLSP_MAKEREQWRAPPER("textDocument/codeAction", SCodeActionParams, OnCodeAction),
    ULANGLSP_MAKEREQWRAPPER("textDocument/completion", SCompletionParams, OnCompletion),
    ULANGLSP_MAKEREQWRAPPER("textDocument/definition", STextDocumentPositionParams, OnGoToDefinition),
    ULANGLSP_MAKEREQWRAPPERWITHID("textDocument/diagnostic", SDocumentDiagnosticParams, OnDocumentDiagnostic),
    ULANGLSP_MAKEREQWRAPPER("textDocument/didOpen", SDidOpenTextDocumentParams, OnDidOpenTextDocument),
    ULANGLSP_MAKEREQWRAPPER("textDocument/didChange", SDidChangeTextDocumentParams, OnDidChangeTextDocument),
    ULANGLSP_MAKEREQWRAPPER("textDocument/didClose", SDidCloseTextDocumentParams, OnDidCloseTextDocument),
    ULANGLSP_MAKEREQWRAPPER("textDocument/documentHighlight", STextDocumentPositionParams, OnDocumentHighlight),
    ULANGLSP_MAKEREQWRAPPER("textDocument/documentSymbol", SDocumentSymbolParams, OnDocumentSymbol),
    ULANGLSP_MAKEREQWRAPPER("textDocument/formatting", SDocumentFormattingParams, OnDocumentFormatting),
    ULANGLSP_MAKEREQWRAPPER("textDocument/hover", STextDocumentPositionParams, OnHover),
    ULANGLSP_MAKEREQWRAPPER("textDocument/onTypeFormatting", SDocumentOnTypeFormattingParams, OnDocumentOnTypeFormatting),
    ULANGLSP_MAKEREQWRAPPER("textDocument/rangeFormatting", SDocumentRangeFormattingParams, OnDocumentRangeFormatting),
    ULANGLSP_MAKEREQWRAPPER("textDocument/rename", SRenameParams, OnRename),
    ULANGLSP_MAKEREQWRAPPER("textDocument/signatureHelp", STextDocumentPositionParams, OnSignatureHelp),
};
#undef ULANGLSP_MAKEREQWRAPPER

#define ULANGLSP_MAKERESWRAPPER(MethodString, ParamsType, HandlerFunction) { MethodString, [](const JSONValue& Value, IServerImpl* Handlers)->EResult{ ParamsType Params; return FromJSON(Value, &Params) ? EResult::OK : EResult::Error; }}
const SResponseHandlerEntry ResponseHandlerMap[] =
{
    ULANGLSP_MAKERESWRAPPER("client/registerCapability", SRegistrationResult, OnRegistrationResult),
};
#undef ULANGLSP_MAKERESWRAPPER

} // namespace

//====================================================================================
// Actual dispatch code
//====================================================================================

TOptional<CUTF8String> CServer::OnReceiveMessage(const CUTF8StringView& MessageJSON) const
{
    // Set up RapidJSON document
    JSONAllocator Allocator;
    JSONMemoryPoolAllocator MemoryPoolAllocator(RAPIDJSON_ALLOCATOR_DEFAULT_CHUNK_CAPACITY, &Allocator);
    const size_t StackCapacity = 1024;
    JSONDocument MessageDocument(&MemoryPoolAllocator, StackCapacity, &Allocator);

    // Parse request message into document
    MessageDocument.Parse((const char*)MessageJSON._Begin, MessageJSON.ByteLen());
    if (!MessageDocument.HasParseError())
    {
        // Decode message
        auto IdMember = MessageDocument.FindMember("id");
        auto MethodMember = MessageDocument.FindMember("method");
        auto ParamsMember = MessageDocument.FindMember("params");
        auto ResultMember = MessageDocument.FindMember("result");
        const bool bHasIdMember = IdMember != MessageDocument.MemberEnd();
        const bool bHasMethodMember = (MethodMember != MessageDocument.MemberEnd() && MethodMember->value.IsString());
        const bool bHasParamsMember = (ParamsMember != MessageDocument.MemberEnd() && (ParamsMember->value.IsObject() || ParamsMember->value.IsNull()));
        const bool bHasResultMember = (ResultMember != MessageDocument.MemberEnd() && (ResultMember->value.IsObject() || ResultMember->value.IsNull()));
        const bool bIsRequest = (bHasMethodMember && bHasIdMember);
        const bool bIsNotification = (bHasMethodMember && !bHasIdMember);
        const bool bIsResponse = (bHasResultMember && bHasIdMember);
        if (bHasMethodMember && bHasParamsMember && (bIsNotification || bHasIdMember))
        {
            // For incoming requests and notifications, read their method string
            const CUTF8StringView MethodText(MethodMember->value.GetString(), MethodMember->value.GetStringLength());
            // Find handler and execute
            for (const SRequestHandlerEntry& Entry : RequestHandlerMap)
            {
                if (MethodText == Entry._Method)
                {
                    CUTF8String RequestIdJSON;
                    if (bIsRequest && IdMember->value.IsInt())
                    {
                        RequestIdJSON = CUTF8String("%d", IdMember->value.GetInt());
                    }
                    else if (bIsRequest && IdMember->value.IsString())
                    {
                        RequestIdJSON = CUTF8String(R"("%s")", IdMember->value.GetString());
                    }
                    TOptional<CUTF8String> ResultJSON = Entry._HandlerFn(RequestIdJSON, ParamsMember->value, _Impl);
                    if (ResultJSON)
                    {
                        // Cannot return results from notifications
                        if (!bIsRequest)
                        {
                            return EResult::Error;
                        }
                        // In the LSP specification, the ID can either be a number or a string (for example, to represent a UUID.)
                        if (IdMember->value.IsInt())
                        {
                            return CUTF8String(R"({"jsonrpc":"2.0","id":%d,%s})", IdMember->value.GetInt(), *ResultJSON.GetValue());
                        }
                        else if (IdMember->value.IsString())
                        {
                            return CUTF8String(R"({"jsonrpc":"2.0","id":%s,%s})", IdMember->value.GetString(), *ResultJSON.GetValue());
                        }
                    }

                    // Result was not OK - pass on the result code
                    return ResultJSON;
                }
            }

            // It's not an error to not handle an incoming request
            return EResult::Unspecified;
        }
        else if (bIsResponse)
        {
            // For incoming responses, look up their method strings
            if (!IdMember->value.IsInt())
            {
                return EResult::Error;
            }
            const int32_t Id = IdMember->value.GetInt();
            int32_t Index = _RequestsInFlight.IndexOfByPredicate([=](const SRequestInFlight& Request)->bool{ return Request._Id == Id; });
            if (Index != IndexNone)
            {
                const CUTF8StringView MethodText(_RequestsInFlight[Index]._MethodName);
                _RequestsInFlight.RemoveAtSwap(Index);
                // Find handler and execute
                for (const SResponseHandlerEntry& Entry : ResponseHandlerMap)
                {
                    if (MethodText == Entry._Method)
                    {
                        EResult Result = Entry._HandlerFn(ParamsMember->value, _Impl);
                        return Result == EResult::OK ? EResult::Unspecified : Result;
                    }
                }
            }

            // Not finding the handler for a response _is_ an error
        }
    }

    return EResult::Error;
}

bool CServer::SendNotification(const char* MethodName, const CUTF8String& ParamsJSON)
{
    std::lock_guard<std::mutex> Lock(_ServerMutex);
    return _Transport->SendMessage(CUTF8String(R"({"jsonrpc":"2.0","method":"%s","params":%s})", MethodName, *ParamsJSON));
}

bool CServer::SendRequest(const char* MethodName, const CUTF8String& ParamsJSON)
{
    std::lock_guard<std::mutex> Lock(_ServerMutex);
    int32_t Id = ++_CurrentRequestId;
    _RequestsInFlight.Add({ Id, MethodName });
    return _Transport->SendMessage(CUTF8String(R"({"jsonrpc":"2.0","id":%d,"method":"%s","params":%s})", Id, MethodName, *ParamsJSON));
}

bool CServer::SendResponse(const CUTF8String& RequestIdJSON, const CUTF8String& ResultJSON)
{
    std::lock_guard<std::mutex> Lock(_ServerMutex);
    return _Transport->SendMessage(CUTF8String(R"({"jsonrpc":"2.0","id":%s,%s})", *RequestIdJSON, *ResultJSON));
}

} // namespace LSP
} // namespace uLang
