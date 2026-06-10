// Copyright Epic Games, Inc. All Rights Reserved.

#include "uLang/DAP/DAP.h"
#include "uLang/JSON/JSON.h"

namespace uLang
{
namespace DAP
{

bool FromJSON(const JSONValue& JSON, SNoArguments* Value)
{
    return true;
}

bool FromJSON(const JSONValue& JSON, SSource* Value)
{
    return FromJSON(JSON, "name", &Value->_Name)
        && FromJSON(JSON, "path", &Value->_Path)
        && FromJSON(JSON, "sourceReference", &Value->_SourceReference);
}

bool FromJSON(const JSONValue& JSON, SSourceBreakpoint* Value)
{
    return FromJSON(JSON, "line", &Value->_Line)
        && FromJSON(JSON, "column", &Value->_Column)
        && FromJSON(JSON, "condition", &Value->_Condition)
        && FromJSON(JSON, "hitCondition", &Value->_HitCondition)
        && FromJSON(JSON, "logMessage", &Value->_LogMessage);
}

bool FromJSON(const JSONValue& JSON, SInitializeRequestArguments* Value)
{
    return FromJSON(JSON, "clientID", &Value->_ClientID)
        && FromJSON(JSON, "clientName", &Value->_ClientName)
        && FromJSON(JSON, "adapterID", &Value->_AdapterID)
        && FromJSON(JSON, "locale", &Value->_Locale)
        && FromJSON(JSON, "linesStartAt1", &Value->_LinesStartAt1)
        && FromJSON(JSON, "columnsStartAt1", &Value->_ColumnsStartAt1)
        && FromJSON(JSON, "supportsVariableType", &Value->_SupportsVariableType)
        && FromJSON(JSON, "supportsVariablePaging", &Value->_SupportsVariablePaging)
        && FromJSON(JSON, "supportsRunInTerminalRequest", &Value->_SupportsRunInTerminalRequest)
        && FromJSON(JSON, "supportsMemoryReferences", &Value->_SupportsMemoryReferences)
        && FromJSON(JSON, "supportsProgressReporting", &Value->_SupportsProgressReporting)
        && FromJSON(JSON, "supportsInvalidatedEvent", &Value->_SupportsInvalidatedEvent);
}

bool FromJSON(const JSONValue& JSON, SSetBreakpointsArguments* Value)
{
    return FromJSON(JSON, "source", &Value->_Source)
        && FromJSON(JSON, "breakpoints", &Value->_BreakPoints)
        && FromJSON(JSON, "sourceModified", &Value->_SourceModified);
}

bool FromJSON(const JSONValue& JSON, SStackTraceArguments* Value)
{
    return FromJSON(JSON, "threadId", &Value->_ThreadId)
        && FromJSON(JSON, "startFrame", &Value->_StartFrame)
        && FromJSON(JSON, "levels", &Value->_Levels);
}

bool FromJSON(const JSONValue& JSON, SScopesArguments* Value)
{
    return FromJSON(JSON, "frameId", &Value->_FrameId);
}

bool FromJSON(const JSONValue& JSON, SVariablesArguments* Value)
{
    return FromJSON(JSON, "variablesReference", &Value->_VariablesReference)
        && FromJSON(JSON, "start", &Value->_Start)
        && FromJSON(JSON, "count", &Value->_Count);
}

bool FromJSON(const JSONValue& JSON, SContinueArguments* Value)
{
    return FromJSON(JSON, "threadId", &Value->_ThreadId);
}

namespace
{

//====================================================================================
// Handler mapping
//====================================================================================

using RequestHandlerFn = TOptional<CUTF8String>(*)(const JSONValue& Value, IServerImpl* Handlers);

struct SRequestHandlerEntry
{
    CUTF8StringView   _Command;   //< DAP command of the request
    RequestHandlerFn  _HandlerFn; //< Function to execute for this command
};

#define ULANGDAP_MAKEREQWRAPPER(CommandString, ArgumentsType, HandlerFunction) { CommandString, [](const JSONValue& Value, IServerImpl* Handlers)->TOptional<CUTF8String>{ ArgumentsType Arguments; return FromJSON(Value, &Arguments) ? Handlers->HandlerFunction(Arguments) : TOptional<CUTF8String>(EResult::Error); }}
const SRequestHandlerEntry RequestHandlerMap[] =
{
    ULANGDAP_MAKEREQWRAPPER("initialize", SInitializeRequestArguments, OnInitialize),
    ULANGDAP_MAKEREQWRAPPER("attach", SAttachRequestArguments, OnAttach),
    ULANGDAP_MAKEREQWRAPPER("disconnect", SDisconnectArguments, OnDisconnect),
    ULANGDAP_MAKEREQWRAPPER("configurationDone", SConfigurationDoneArguments, OnConfigurationDone),
    ULANGDAP_MAKEREQWRAPPER("setBreakpoints", SSetBreakpointsArguments, OnSetBreakpoints),
    ULANGDAP_MAKEREQWRAPPER("threads", SNoArguments, OnThreads),
    ULANGDAP_MAKEREQWRAPPER("stackTrace", SStackTraceArguments, OnStackTrace),
    ULANGDAP_MAKEREQWRAPPER("scopes", SScopesArguments, OnScopes),
    ULANGDAP_MAKEREQWRAPPER("variables", SVariablesArguments, OnVariables),
    ULANGDAP_MAKEREQWRAPPER("continue", SContinueArguments, OnContinue),
};
#undef ULANGDAP_MAKEREQWRAPPER

} // namespace

//====================================================================================
// Actual dispatch code
//====================================================================================

EResult CServerDispatcher::ProcessMessage(const CUTF8StringView& MessageJSON) const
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
        enum class EType { Unknown, Request, Response, Event };

        // Decode message
        auto SeqMember = MessageDocument.FindMember("seq");
        auto TypeMember = MessageDocument.FindMember("type");
        bool HasSeqMember = (SeqMember != MessageDocument.MemberEnd() && SeqMember->value.IsInt());
        bool HasTypeMember = (TypeMember != MessageDocument.MemberEnd() && TypeMember->value.IsString());
        if (!HasSeqMember || !HasTypeMember)
        {
            return EResult::Error;
        }
        int32_t MessageSeq = SeqMember->value.GetInt();
        const char* TypeText = TypeMember->value.GetString();
        EType Type =
            (::strcmp(TypeText, "request") == 0) ? EType::Request :
            (::strcmp(TypeText, "response") == 0) ? EType::Response :
            (::strcmp(TypeText, "event") == 0) ? EType::Event : EType::Unknown;

        // What type of command is it?
        if (Type == EType::Request)
        {
            // For incoming requests, read their command and arguments
            auto CommandMember = MessageDocument.FindMember("command");
            auto ArgumentsMember = MessageDocument.FindMember("arguments");
            if (CommandMember != MessageDocument.MemberEnd() && CommandMember->value.IsString()
                && (ArgumentsMember == MessageDocument.MemberEnd() || ArgumentsMember->value.IsObject() || ArgumentsMember->value.IsNull()))
            {
                CUTF8String ReponseMessageJSON;

                // Find handler and execute
                const CUTF8StringView CommandText(CommandMember->value.GetString(), CommandMember->value.GetStringLength());
                for (const SRequestHandlerEntry& Entry : RequestHandlerMap)
                {
                    if (CommandText == Entry._Command)
                    {
                        TOptional<CUTF8String> ResponseBodyJSON = Entry._HandlerFn(ArgumentsMember->value, _Impl);
                        if (ResponseBodyJSON.GetResult() != EResult::Error)
                        {
                            ReponseMessageJSON = CUTF8String(R"({"seq":%d,"type":"response","request_seq":%d,"success":true,"command":"%s","body":%s})",
                                _CurrentSeq, MessageSeq, CommandMember->value.GetString(), ResponseBodyJSON ? **ResponseBodyJSON : "{}");
                        }
                        break;
                    }
                }

                // If no command was found and successfully executed, report error
                if (ReponseMessageJSON.IsEmpty())
                {
                    ReponseMessageJSON = CUTF8String(R"({"seq":%d,"type":"response","request_seq":%d,"success":false,"command":"%s"})",
                        ++_CurrentSeq, MessageSeq, CommandMember->value.GetString());
                }

                return _Transport->SendMessage(ReponseMessageJSON) ? EResult::OK : EResult::Error;
            }
        }
    }

    return EResult::Error;
}

bool CServerDispatcher::SendEvent(const char* EventName, const CUTF8String& BodyJSON) const
{
    return _Transport->SendMessage(CUTF8String(R"({"seq":%d,"type":"event","event":"%s","body":%s})",
        ++_CurrentSeq, EventName, *BodyJSON));
}

} // namespace DAP
} // namespace uLang
