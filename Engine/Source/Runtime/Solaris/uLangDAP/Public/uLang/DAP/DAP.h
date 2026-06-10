// Copyright Epic Games, Inc. All Rights Reserved.
// uLang language server protocol subsystem

#pragma once

#include "AutoRTFM/Defines.h"
#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Misc/Optional.h"

#define UE_API ULANGDAP_API

namespace uLang
{
namespace DAP
{

/**
 * This file is adapted from https://microsoft.github.io/debug-adapter-protocol/specification
 */

 //====================================================================================
 // Request structs
 //====================================================================================

/**
 * Dummy empty struct used for request without arguments
 */
struct SNoArguments {};

/**
 * A Source is a descriptor for source code.
 */
struct SSource
{
    /**
     * The short name of the source. Every source returned from the debug adapter has a name.
     * When sending a source to the debug adapter this name is optional.
     */
    TOptional<CUTF8String> _Name;

    /**
     * The path of the source to be shown in the UI.
     * It is only used to locate and load the content of the source if no
     * sourceReference is specified (or its value is 0).
     */
    TOptional<CUTF8String> _Path;

    /**
     * If sourceReference > 0 the contents of the source must be retrieved through
     * the SourceRequest (even if a path is specified).
     * A sourceReference is only valid for a session, so it must not be used to
     * persist a source.
     * The value should be less than or equal to 2147483647 (2^31-1).
     */
    TOptional<int> _SourceReference;
};

/**
 * Properties of a breakpoint or logpoint passed to the setBreakpoints request.
 */
struct SSourceBreakpoint
{
    /**
     * The source line of the breakpoint or logpoint.
     */
    int _Line;

    /**
     * An optional source column of the breakpoint.
     */
    TOptional<int> _Column;

    /**
     * An optional expression for conditional breakpoints.
     * It is only honored by a debug adapter if the capability
     * 'supportsConditionalBreakpoints' is true.
     */
    TOptional<CUTF8String> _Condition;

    /**
     * An optional expression that controls how many hits of the breakpoint are
     * ignored.
     * The backend is expected to interpret the expression as needed.
     * The attribute is only honored by a debug adapter if the capability
     * 'supportsHitConditionalBreakpoints' is true.
     */
    TOptional<CUTF8String> _HitCondition;

    /**
     * If this attribute exists and is non-empty, the backend must not 'break'
     * (stop)
     * but log the message instead. Expressions within {} are interpolated.
     * The attribute is only honored by a debug adapter if the capability
     * 'supportsLogPoints' is true.
     */
    TOptional<CUTF8String> _LogMessage;
};

/**
  * The initialize request is sent as the first request from the client to the debug adapter
  * in order to configure it with client capabilities and to retrieve capabilities from the debug adapter.
  */
struct SInitializeRequestArguments
{
    /**
      * The ID of the (frontend) client using this adapter.
      */
    TOptional<CUTF8String> _ClientID;

    /**
     * The human readable name of the (frontend) client using this adapter.
     */
    TOptional<CUTF8String> _ClientName;

    /**
     * The ID of the debug adapter.
     */
    TOptional<CUTF8String> _AdapterID;

    /**
     * The ISO-639 locale of the (frontend) client using this adapter, e.g. en-US
     * or de-CH.
     */
    TOptional<CUTF8String> _Locale;

    /**
     * If true all line numbers are 1-based (default).
     */
    TOptional<bool> _LinesStartAt1;

    /**
     * If true all column numbers are 1-based (default).
     */
    TOptional<bool> _ColumnsStartAt1;

    /**
     * Determines in what format paths are specified. The default is 'path', which
     * is the native format.
     * Values: 'path', 'uri', etc.
     */
    TOptional<CUTF8String> _PathFormat;

    /**
     * Client supports the optional type attribute for variables.
     */
    TOptional<bool> _SupportsVariableType;

    /**
     * Client supports the paging of variables.
     */
    TOptional<bool> _SupportsVariablePaging;

    /**
     * Client supports the runInTerminal request.
     */
    TOptional<bool> _SupportsRunInTerminalRequest;

    /**
     * Client supports memory references.
     */
    TOptional<bool> _SupportsMemoryReferences;

    /**
     * Client supports progress reporting.
     */
    TOptional<bool> _SupportsProgressReporting;

    /**
     * Client supports the invalidated event.
     */
    TOptional<bool> _SupportsInvalidatedEvent;
};

/**
 * The attach request is sent from the client to the debug adapter to attach to a debuggee that is already running.
 */
struct SAttachRequestArguments : SNoArguments {};

/**
 * The disconnect request is sent from the client to the debug adapter in order to stop debugging.
 */
struct SDisconnectArguments : SNoArguments {};

/**
 * This optional request indicates that the client has finished initialization of the debug adapter.
 */
struct SConfigurationDoneArguments : SNoArguments {};

/**
 * Sets multiple breakpoints for a single source and clears all previous breakpoints in that source.
 */
struct SSetBreakpointsArguments
{
    /**
     * The source location of the breakpoints; either 'source.path' or
     * 'source.reference' must be specified.
     */
    SSource _Source;

    /**
     * The code locations of the breakpoints.
     */
    TOptional<TArray<SSourceBreakpoint>> _BreakPoints;

    /**
     * A value of true indicates that the underlying source has been modified
     * which results in new breakpoint locations.
     */
    TOptional<bool> _SourceModified;
};

/**
 * The request returns a stacktrace from the current execution state.
 */
struct SStackTraceArguments
{
    /**
      * Retrieve the stacktrace for this thread.
      */
    int _ThreadId;

    /**
     * The index of the first frame to return; if omitted frames start at 0.
     */
    TOptional<int> _StartFrame;

    /**
     * The maximum number of frames to return. If levels is not specified or 0,
     * all frames are returned.
     */
    TOptional<int> _Levels;

    /**
     * Specifies details on how to format the stack frames.
     * The attribute is only honored by a debug adapter if the capability
     * 'supportsValueFormattingOptions' is true.
     */
    //TOptional<SStackFrameFormat> _Format;
};

/**
 * The request returns the variable scopes for a given stackframe ID.
 */
struct SScopesArguments
{
    /**
     * Retrieve the scopes for this stackframe.
     */
    int _FrameId;
};

/**
 * Retrieves all child variables for the given variable reference.
 */
struct SVariablesArguments
{
    /**
      * The Variable reference.
      */
    int _VariablesReference;

    /**
     * The index of the first variable to return; if omitted children start at 0.
     */
    TOptional<int> _Start;

    /**
     * The number of variables to return. If count is missing or 0, all variables
     * are returned.
     */
    TOptional<int> _Count;

    /**
     * Specifies details on how to format the Variable values.
     * The attribute is only honored by a debug adapter if the capability
     * 'supportsValueFormattingOptions' is true.
     */
    // TOptional<SValueFormat> _Format;
};

/**
 * The request starts the debuggee to run again.
 */
struct SContinueArguments
{
    /**
     * Continue execution for the specified thread (if possible).
     * If the backend cannot continue on a single thread but will continue on all
     * threads, it should set the 'allThreadsContinued' attribute in the response
     * to true.
     */
    int _ThreadId;
};

//====================================================================================
// Response structs
//====================================================================================

// TBD

//====================================================================================
// Server API
//====================================================================================

/**
 * Interface for debug server implementation for a single connection
 */
class AUTORTFM_DISABLE IServerImpl
{
public:
    virtual ~IServerImpl() = default;

    //------------------------------------------------------------------------------------
    // Handlers for requests from client to server
    //------------------------------------------------------------------------------------

    /**
     * The initialize request is sent as the first request from the client to the debug adapter.
     */
    virtual TOptional<CUTF8String> OnInitialize(const SInitializeRequestArguments& Arguments) = 0;

    /**
     * The attach request is sent from the client to the debug adapter to attach to a debuggee that is already running.
     */
    virtual TOptional<CUTF8String> OnAttach(const SAttachRequestArguments& Arguments) = 0;

    /**
     * The disconnect request is sent from the client to the debug adapter in order to stop debugging.
     */
    virtual TOptional<CUTF8String> OnDisconnect(const SDisconnectArguments& Arguments) = 0;

    /**
     * This optional request indicates that the client has finished initialization of the debug adapter.
     */
    virtual TOptional<CUTF8String> OnConfigurationDone(const SConfigurationDoneArguments& Arguments) = 0;

    /**
     * Sets multiple breakpoints for a single source and clears all previous breakpoints in that source.
     */
    virtual TOptional<CUTF8String> OnSetBreakpoints(const SSetBreakpointsArguments& Arguments) = 0;    

    /**
     * The request retrieves a list of all threads.
     */
    virtual TOptional<CUTF8String> OnThreads(const SNoArguments& Arguments) = 0;

    /**
     * The request returns a stacktrace from the current execution state.
     */
    virtual TOptional<CUTF8String> OnStackTrace(const SStackTraceArguments& Arguments) = 0;

    /**
     * The request returns the variable scopes for a given stackframe ID.
     */
    virtual TOptional<CUTF8String> OnScopes(const SScopesArguments& Arguments) = 0;

    /**
     * Retrieves all child variables for the given variable reference.
     */
    virtual TOptional<CUTF8String> OnVariables(const SVariablesArguments& Arguments) = 0;

    /**
     * The request starts the debuggee to run again.
     */
    virtual TOptional<CUTF8String> OnContinue(const SContinueArguments& Arguments) = 0;
};

/**
 * Message transport protocol interface for a single connection
 */
class AUTORTFM_DISABLE ITransport
{
public:

    /**
     * Send a JSON-RPC message to the client
     */
    virtual bool SendMessage(const CUTF8String& MessageJSON) const = 0;
};

/**
 * The server-side DAP dispatcher for a single connection
 */
class CServerDispatcher
{
public:
    CServerDispatcher(IServerImpl* Impl, ITransport* Transport)
        : _Impl(Impl)
        , _Transport(Transport)
        , _CurrentSeq(0)
    {}

    virtual ~CServerDispatcher() = default;

    /**
     * Process a message coming in from the client
     * Returns the response message JSON and/or result code
     */
    UE_API EResult ProcessMessage(const CUTF8StringView& MessageJSON) const;

    /**
     * Send a event from server to client
     */
    UE_API bool SendEvent(const char* EventName, const CUTF8String& BodyJSON = CUTF8String("null")) const;

    IServerImpl* _Impl;
    ITransport*  _Transport;

    mutable int32_t _CurrentSeq; // Current seq number for server->client messages

};

} // namespace DAP
} // namespace uLang

#undef UE_API
