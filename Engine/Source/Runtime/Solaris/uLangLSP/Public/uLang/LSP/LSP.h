// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// uLang language server protocol subsystem

#pragma once

#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Containers/Map.h"
#include "uLang/Common/Text/TextRange.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Common/Misc/Optional.h"

#include <mutex>

#define UE_API ULANGLSP_API

namespace uLang
{
namespace LSP
{

/**
 * This file is adapted from https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/
 */

 //====================================================================================
 // Defined Error Codes
 //====================================================================================

namespace ErrorCodes
{
    // Defined by JSON-RPC
    constexpr int32_t ParseError = -32700;
    constexpr int32_t InvalidRequest = -32600;
    constexpr int32_t MethodNotFound = -32601;
    constexpr int32_t InvalidParams = -32602;
    constexpr int32_t InternalError = -32603;

    /**
        * This is the start range of JSON-RPC reserved error codes.
        * It doesn't denote a real error code. No LSP error codes should
        * be defined between the start and end range. For backwards
        * compatibility the `ServerNotInitialized` and the `UnknownErrorCode`
        * are left in the range.
        *
        * @since 3.16.0
        */
    constexpr int32_t jsonrpcReservedErrorRangeStart = -32099;
    /** @deprecated use jsonrpcReservedErrorRangeStart */
    //constexpr int32_t serverErrorStart = jsonrpcReservedErrorRangeStart;

    /**
        * Error code indicating that a server received a notification or
        * request before the server received the `initialize` request.
        */
    constexpr int32_t ServerNotInitialized = -32002;
    constexpr int32_t UnknownErrorCode = -32001;

    /**
        * This is the end range of JSON-RPC reserved error codes.
        * It doesn't denote a real error code.
        *
        * @since 3.16.0
        */
    constexpr int32_t jsonrpcReservedErrorRangeEnd = -32000;
    /** @deprecated use jsonrpcReservedErrorRangeEnd */
    constexpr int32_t serverErrorEnd = jsonrpcReservedErrorRangeEnd;

    /**
        * This is the start range of LSP reserved error codes.
        * It doesn't denote a real error code.
        *
        * @since 3.16.0
        */
    constexpr int32_t lspReservedErrorRangeStart = -32899;

    /**
        * A request failed but it was syntactically correct, e.g the
        * method name was known and the parameters were valid. The error
        * message should contain human readable information about why
        * the request failed.
        *
        * @since 3.17.0
        */
    constexpr int32_t RequestFailed = -32803;

    /**
        * The server cancelled the request. This error code should
        * only be used for requests that explicitly support being
        * server cancellable.
        *
        * @since 3.17.0
        */
    constexpr int32_t ServerCancelled = -32802;

    /**
        * The server detected that the content of a document got
        * modified outside normal conditions. A server should
        * NOT send this error code if it detects a content change
        * in its unprocessed messages. The result even computed
        * on an older state might still be useful for the client.
        *
        * If a client decides that a result is not of any use anymore
        * the client should cancel the request.
        */
    constexpr int32_t ContentModified = -32801;

    /**
        * The client has canceled a request and a server has detected
        * the cancel.
        */
    constexpr int32_t RequestCancelled = -32800;

    /**
        * This is the end range of LSP reserved error codes.
        * It doesn't denote a real error code.
        *
        * @since 3.16.0
        */
    constexpr int32_t lspReservedErrorRangeEnd = -32800;
}

 //====================================================================================
 // Request structs
 //====================================================================================

/**
 * Many of the interfaces contain fields that correspond to the URI of a document.
 * For clarity, the type of such a field is declared as a DocumentUri.
 * Over the wire, it will still be transferred as a string, but this guarantees
 * that the contents of that string can be parsed as a valid URI.
 */
using CDocumentUri = CUTF8String;

/**
 * Position in a text document expressed as zero-based line and zero-based character offset.
 * The "_Row" and "_Column" members map directly to "line" and "character" in the LSP.
 * A position is between two characters like an ‘insert’ cursor in a editor.
 * Special values like for example -1 to denote the end of a line are not supported.
 */
using SPosition = uLang::STextPosition;

/**
 * A range in a text document expressed as (zero-based) start and end positions.
 * The "Begin" and "End" positions map directly to "start" and "end" positions in the LSP.
 * A range is comparable to a selection in an editor. Therefore the end position is exclusive.
 * If you want to specify a range that contains a line including the line ending character(s)
 * then use an end position denoting the start of the next line.
 */
using SRange = uLang::STextRange;

/**
 * The protocol currently supports the following diagnostic severities
 */
enum class EDiagnosticSeverity : int
{
    /**
     * Reports an error.
     */
    Error = 1,
    /**
     * Reports a warning.
     */
    Warning = 2,
    /**
     * Reports an information.
     */
    Information = 3,
    /**
     * Reports a hint.
     */
    Hint = 4,
};

/**
 * Represents a diagnostic, such as a compiler error or warning. Diagnostic objects are only valid in the scope of a resource.
 */
struct SDiagnostic
{
    /**
     * The range at which the message applies.
     */
    SRange _Range;

    /**
     * The diagnostic's severity. Can be omitted. If omitted it is up to the
     * client to interpret diagnostics as error, warning, info or hint.
     */
    TOptional<EDiagnosticSeverity> _Severity;

    /**
     * The diagnostic's code, which might appear in the user interface.
     */
    //code?: number | string;

    /**
     * A human-readable string describing the source of this
     * diagnostic, e.g. 'typescript' or 'super lint'.
     */
    //source?: string;

    /**
     * The diagnostic's message.
     */
    CUTF8String _Message;

    /**
     * An array of related diagnostic information, e.g. when symbol-names within
     * a scope collide all definitions can be marked via this property.
     */
    //relatedInformation?: DiagnosticRelatedInformation[];
};

/**
 * Text documents are identified using a URI. On the protocol level, URIs are passed as strings.
 */
struct STextDocumentIdentifier
{
    /**
     * The text document's URI.
     */
    CDocumentUri _Uri;
};

/**
 * An item to transfer a text document from the client to the server.
 */
struct STextDocumentItem
{
    /**
     * The text document's URI.
     */
    CDocumentUri _Uri;

    /**
     * The text document's language identifier.
     */
    CUTF8String _LanguageId;

    /**
     * The version number of this document (it will increase after each
     * change, including undo/redo).
     */
    int _Version;

    /**
     * The content of the opened text document.
     */
    CUTF8String _Text;
};

/**
 * An identifier to denote a specific version of a text document.
 */
struct SVersionedTextDocumentIdentifier : STextDocumentIdentifier
{
    /**
     * The version number of this document. If a versioned text document identifier
     * is sent from the server to the client and the file is not open in the editor
     * (the server has not received an open notification before) the server can send
     * `null` to indicate that the version is known and the content on disk is the
     * truth (as speced with document content ownership).
     *
     * The version number of a document will increase after each change, including
     * undo/redo. The number doesn't need to be consecutive.
     */
    TOptional<int> _Version;
};

enum class ECompletionTriggerKind : uint8_t
{
    Invoked = 1,
    TriggerCharacter = 2,
    TriggerForIncompleteCompletions = 3
};

struct SCompletionContext
{
    /**
     * Contains additional information about the context in which a completion
     * request is triggered.
     */
    ECompletionTriggerKind _TriggerKind;

    /**
     * The trigger character (a single character) that has trigger code
     * complete. Is undefined if
     * `triggerKind !== CompletionTriggerKind.TriggerCharacter`
     */
    TOptional<CUTF8String> _TriggerCharacter;
};

/**
 * Describes the content type that a client supports in various
 * result literals like `Hover`, `ParameterInfo` or `CompletionItem`.
 *
 * Please note that `MarkupKinds` must not start with a `$`. This kinds
 * are reserved for internal usage.
 */
enum class EMarkupKind : uint8_t
{
	PlainText,
	Markdown
};

/**
 * A symbol kind.
 */
enum class ESymbolKind
{
    File = 1,
    Module = 2,
    Namespace = 3,
    Package = 4,
    Class = 5,
    Method = 6,
    Property = 7,
    Field = 8,
    Constructor = 9,
    Enum = 10,
    Interface = 11,
    Function = 12,
    Variable = 13,
    Constant = 14,
    String = 15,
    Number = 16,
    Boolean = 17,
    Array = 18,
    Object = 19,
    Key = 20,
    Null = 21,
    EnumMember = 22,
    Struct = 23,
    Event = 24,
    Operator = 25,
    TypeParameter = 26
};

/**
 * Wrapper for a set of integer values
 */
struct SFlagSet32
{
    uint32_t _Flags = 0;
};

/**
 * Specific capabilities for the `SymbolKind` in the `workspace/symbol` request.
 */
struct SSymbolKindClientCapabilities
{
   /**
     * The symbol kind values the client supports. When this
     * property exists the client also guarantees that it will
     * handle values outside its set gracefully and falls back
     * to a default value when unknown.
     *
     * If this property is not present the client only supports
     * the symbol kinds from `File` to `Array` as defined in
     * the initial version of the protocol.
     */
    SFlagSet32 _ValueSet;
};

/**
 * Capabilities specific to the `workspace/symbol` request.
 */
struct SSymbolClientCapabilities
{
    /**
     * Symbol request supports dynamic registration.
     */
    TOptional<bool> _DynamicRegistration;

    /**
     * Specific capabilities for the `SymbolKind` in the `workspace/symbol` request.
     */
    TOptional<SSymbolKindClientCapabilities> _SymbolKind;
};

/**
 * Workspace specific client capabilities.
 */
struct SWorkspaceClientCapabilities
{
    // @TODO: Implement omitted fields

    /**
     * Capabilities specific to the `workspace/symbol` request.
     */
    TOptional<SSymbolClientCapabilities> _Symbol;

    // @TODO: Implement omitted fields
};


/**
 * `CompletionItem` specific capabilities
 */
struct SCompletionItemClientCapabilities
{
    /**
     * The client supports snippets as insert text.
     *
     * A snippet can define tab stops and placeholders with `$1`, `$2`
     * and `${3:foo}`. `$0` defines the final tab stop, it defaults to
     * the end of the snippet. Placeholders with equal identifiers are linked,
     * that is typing in one will update others too.
     */
    TOptional<bool> _SnippetSupport;

    /**
     * The client supports commit characters on a completion item.
     */
    TOptional<bool> _CommitCharactersSupport;

    /**
     * Client supports the following content formats for the documentation
     * property. The order describes the preferred format of the client.
     */
    TOptional<TArray<EMarkupKind>> _DocumentationFormat;

    /**
     * Client supports insert replace edit to control different behavior if
     * a completion item is inserted in the text or should replace text.
     *
     * @since 3.16.0
     */
    TOptional<bool> _InsertReplaceSupport;

    /**
     * The client has support for completion item label
     * details (see also `CompletionItemLabelDetails`).
     *
     * @since 3.17.0
     */
    TOptional<bool> _LabelDetailsSupport;

    // @TODO: Implement omitted fields
};

/**
 * Capabilities specific to the `textDocument/completion` request.
 */
struct SCompletionClientCapabilities
{
    /**
     * Whether completion supports dynamic registration.
     */
    TOptional<bool> _DynamicRegistration;

    /**
     * The client supports the following `CompletionItem` specific
     * capabilities.
     */
    TOptional<SCompletionItemClientCapabilities> _CompletionItem;

    /**
     * The client supports to send additional context information for a
     * `textDocument/completion` request.
     */
    TOptional<bool> _ContextSupport;
    // @TODO: Implement omitted fields
};

/**
 * Capabilities specific to the `textDocument/documentSymbol` request.
 */
struct SDocumentSymbolClientCapabilities
{
    /**
     * Whether document symbol supports dynamic registration.
     */
    TOptional<bool> _DynamicRegistration;

    /**
     * Specific capabilities for the `SymbolKind` in the `textDocument/documentSymbol` request.
     */
    TOptional<SSymbolKindClientCapabilities> _SymbolKind;

    /**
     * The client supports hierarchical document symbols.
     */
    TOptional<bool> _HierarchicalDocumentSymbolSupport;
};

/**
 * The kind of a completion entry.
 */
enum class ECompletionItemKind : uint8_t
{
    Invalid = 0,
    Text = 1,
    Method = 2,
    Function = 3,
    Constructor = 4,
    Field = 5,
    Variable = 6,
    Class = 7,
    Interface = 8,
    Module = 9,
    Property = 10,
    Unit = 11,
    Value = 12,
    Enum = 13,
    Keyword = 14,
    Snippet = 15,
    Color = 16,
    File = 17,
    Reference = 18,
    Folder = 19,
    EnumMember = 20,
    Constant = 21,
    Struct = 22,
    Event = 23,
    Operator = 24,
    TypeParameter = 25
};

/**
 * Text document specific client capabilities.
 */
struct STextDocumentClientCapabilities
{
    // @TODO: Implement omitted fields

    /**
     * Capabilities specific to the `textDocument/completion`
     */
    TOptional<SCompletionClientCapabilities> _Completion;

    /**
     * Capabilities specific to the `textDocument/documentSymbol` request.
     */
    TOptional<SDocumentSymbolClientCapabilities> _DocumentSymbol;
};


/**
 * Capabilities supported by the client
 */
struct SClientCapabilities
{
    /**
     * Workspace specific client capabilities.
     */
    TOptional<SWorkspaceClientCapabilities> _Workspace;

    /**
     * Text document specific client capabilities.
     */
    TOptional<STextDocumentClientCapabilities> _TextDocument;

    /**
     * Experimental client capabilities.
     */
    //experimental?: any;
};

/**
 * A folder in the client workspace
 */
struct SWorkspaceFolder
{
    /**
     * The associated URI for this workspace folder.
     */
    CDocumentUri _Uri;

    /**
     * The name of the workspace folder. Used to refer to this
     * workspace folder in the user interface.
     */
    CUTF8String _Name;
};

/**
 * A change type.
 */
enum class EFileChangeType
{
    /**
     * The file got created.
     */
    Created = 1,
    /**
     * The file got changed.
     */
    Changed = 2,
    /**
     * The file got deleted.
     */
    Deleted = 3
};

/**
 * The file event type.
 */
struct SFileEvent
{
    /**
     * The file's URI.
     */
    CDocumentUri _Uri;

    /**
     * The change type.
     */
    EFileChangeType _Type;
};

/**
 * The workspace folder change event.
 */
struct SWorkspaceFoldersChangeEvent
{
    /**
     * The array of added workspace folders
     */
    TArray<SWorkspaceFolder> _Added;

    /**
     * The array of the removed workspace folders
     */
    TArray<SWorkspaceFolder> _Removed;
};

/**
 * An event describing a change to a text document. If range and rangeLength are omitted
 * the new text is considered to be the full content of the document.
 */
struct STextDocumentContentChangeEvent
{
    /**
     * The range of the document that changed.
     */
    TOptional<SRange> _Range;

    /**
     * The length of the range that got replaced.
     */
    TOptional<int> _RangeLength;

    /**
     * The new text of the range/document.
     */
    CUTF8String _Text;
};

/**
 * Contains additional diagnostic information about the context in which
 * a code action is run.
 */
struct SCodeActionContext
{
    /**
     * An array of diagnostics.
     */
    TArray<SDiagnostic> _Diagnostics;

    /**
     * Requested kind of actions to return.
     *
     * Actions not of this kind are filtered out by the client before being shown. So servers
     * can omit computing them.
     */
    //only?: CodeActionKind[];
};

/**
 * Value-object describing what options formatting should use.
 */
struct SFormattingOptions
{
    /**
     * Size of a tab in spaces.
     */
    int _TabSize;

    /**
     * Prefer spaces over tabs.
     */
    bool _InsertSpaces;

    /**
     * Signature for further properties.
     */
    //[key: string]: boolean | number | string;
};


/**
 * #Requests
 */

enum class ETraceLevel : int
{
    Off = 0,
    Messages = 1,
    Verbose = 2,
};

/**
 * Dummy empty struct used for request without parameters
 */
struct SNoParams {};

/**
 * The initialize request is sent as the first request from the client to the server.
 */
struct SInitializeParams
{
    /**
     * The process Id of the parent process that started
     * the server. Is null if the process has not been started by another process.
     * If the parent process is not alive then the server should exit (see exit notification) its process.
     */
    TOptional<int> _ProcessId;

    /**
     * The rootPath of the workspace. Is null
     * if no folder is open.
     *
     * @deprecated in favour of rootUri.
     */
    TOptional<CUTF8String> _RootPath;

    /**
     * The rootUri of the workspace. Is null if no
     * folder is open. If both `rootPath` and `rootUri` are set
     * `rootUri` wins.
     */
    TOptional<CDocumentUri> _RootUri;

    /**
     * User provided initialization options.
     */
    //initializationOptions?: any;

    /**
     * The capabilities provided by the client (editor or tool)
     */
    SClientCapabilities _Capabilities;

    /**
     * The initial trace setting. If omitted trace is disabled ('off').
     */
    TOptional<ETraceLevel> _Trace;

    /**
     * The workspace folders configured in the client when the server starts.
     * This property is only available if the client supports workspace folders.
     * It can be `null` if the client supports workspace folders but none are
     * configured.
     *
     * Since 3.6.0
     */
    TOptional<TArray<SWorkspaceFolder>> _WorkspaceFolders;
};

using SInitializedParams = SNoParams;
using SShutdownParams = SNoParams;
using SExitParams = SNoParams;

/**
 * The watched files notification is sent from the client to the server
 * when the client detects changes to files watched by the language client.
 */
struct SDidChangeWatchedFilesParams
{
    /**
     * The actual file events.
     */
    TArray<SFileEvent> _Changes;
};

/**
 * The workspace/didChangeWorkspaceFolders notification is sent from the client
 * to the server to inform the server about workspace folder configuration changes.
 */
struct SDidChangeWorkspaceFoldersParams
{
    /**
     * The actual workspace folder change event.
     */
    SWorkspaceFoldersChangeEvent _Event;
};

/**
 * The parameters of a Workspace Symbol Request.
 */
struct SWorkspaceSymbolParams
{
    /**
     * A non-empty query string
     */
    CUTF8String _Query;
};

/**
 * Sent from the client to the server to trigger command execution on the server.
 */
struct SExecuteCommandParams
{
    /**
     * The identifier of the actual command handler.
     */
    CUTF8String _Command;

    /**
     * Arguments that the command should be invoked with.
     */
    //arguments?: any[];
};

/**
 * The document open notification is sent from the client to the server to signal newly opened text documents.
 */
struct SDidOpenTextDocumentParams
{
    /**
     * The document that was opened.
     */
    STextDocumentItem _TextDocument;
};

/**
 * The document change notification is sent from the client to the server to signal changes to a text document.
 */
struct SDidChangeTextDocumentParams
{
    /**
     * The document that did change. The version number points
     * to the version after all provided content changes have
     * been applied.
     */
    SVersionedTextDocumentIdentifier _TextDocument;

    /**
     * The actual content changes. The content changes describe single state changes
     * to the document. So if there are two content changes c1 and c2 for a document
     * in state S then c1 move the document to S' and c2 to S''.
     */
    TArray<STextDocumentContentChangeEvent> _ContentChanges;
};

/**
 * The document close notification is sent from the client to the server when the document got closed in the client.
 */
struct SDidCloseTextDocumentParams
{
    /**
     * The document that was closed.
     */
    STextDocumentIdentifier _TextDocument;
};

/**
 * A parameter literal used in requests to pass a text document and a position inside that document.
 */
struct STextDocumentPositionParams
{
    /**
     * The text document.
     */
    STextDocumentIdentifier _TextDocument;

    /**
     * The position inside the text document.
     */
    SPosition _Position;
};

struct SCompletionParams : STextDocumentPositionParams
{
    /**
     * The completion context. This is only available if the client specifies
     * to send this using the client capability
     * `completion.contextSupport === true`
     */
    TOptional<SCompletionContext> _CompletionContext;
};

/**
  * The document highlight request is sent from the client to the server to resolve a document highlights for a given text document position.
  * For programming languages this usually highlights all references to the symbol scoped to this file.
  */
struct SDocumentSymbolParams
{
    /**
     * The text document.
     */
    STextDocumentIdentifier _TextDocument;
};

/**
 * Params for the CodeActionRequest
 */
struct SCodeActionParams
{
    /**
     * The document in which the command was invoked.
     */
    STextDocumentIdentifier _TextDocument;

    /**
     * The range for which the command was invoked.
     */
    SRange _Range;

    /**
     * Context carrying additional information.
     */
    SCodeActionContext _Context;
};

/**
 * The document formatting request is sent from the client to the server to format a whole document.
 */
struct SDocumentFormattingParams
{
    /**
     * The document to format.
     */
    STextDocumentIdentifier _TextDocument;

    /**
     * The format options.
     */
    SFormattingOptions _Options;
};

/**
 * The document range formatting request is sent from the client to the server to format a given range in a document.
 */
struct SDocumentRangeFormattingParams
{
    /**
     * The document to format.
     */
    STextDocumentIdentifier _TextDocument;

    /**
     * The range to format
     */
    SRange _Range;

    /**
     * The format options
     */
    SFormattingOptions _Options;
};

/**
 * The document on type formatting request is sent from the client to the server to format parts of the document during typing.
 */
struct SDocumentOnTypeFormattingParams
{
    /**
     * The document to format.
     */
    STextDocumentIdentifier _TextDocument;

    /**
     * The position at which this request was sent.
     */
    SPosition _Position;

    /**
     * The character that has been typed.
     */
    CUTF8String _Ch;

    /**
     * The format options.
     */
    SFormattingOptions _Options;
};

/**
 * The rename request is sent from the client to the server to perform a workspace-wide rename of a symbol.
 */
struct SRenameParams
{
    /**
     * The document to rename.
     */
    STextDocumentIdentifier _TextDocument;

    /**
     * The position at which this request was sent.
     */
    SPosition _Position;

    /**
     * The new name of the symbol. If the given name is not valid the
     * request must return a [ResponseError](#ResponseError) with an
     * appropriate message set.
     */
    CUTF8String _NewName;
};

enum class EProgressTokenTag {Integer, String};
struct SProgressToken
{
    EProgressTokenTag _Tag = EProgressTokenTag::Integer;
    union {
        CUTF8String _String;
        int32_t _Integer = 0;
    };
    SProgressToken() {};
    SProgressToken(const uLang::LSP::SProgressToken& Other) {
        _Tag = Other._Tag;
        if (_Tag == EProgressTokenTag::Integer)
        {
            _Integer = Other._Integer;
        }
        else if (_Tag == EProgressTokenTag::String)
        {
            _String = Other._String;
        }
    };
    ~SProgressToken() {};
};

struct SWorkDoneProgressParams {
    /**
     * An optional token that a server can use to report work done progress.
     */
    TOptional<SProgressToken> _WorkDoneToken;
};

struct SPartialResultParams {
    /**
     * An optional token that a server can use to report partial results (e.g.
     * streaming) to the client.
     */
    TOptional<SProgressToken> _PartialResultToken;
};

/**
 * Parameters of the document diagnostic request.
 */
struct SDocumentDiagnosticParams : SWorkDoneProgressParams, SPartialResultParams
{
        /**
         * The text document.
         */
        STextDocumentIdentifier _TextDocument;

        /**
         * The additional identifier provided during registration.
         */
        TOptional<CUTF8String> _Identifier;

        /**
         * The result id of a previous response if provided.
         */
        TOptional<CUTF8String> _PreviousResultId;
};

/**
 * A previous result id in a workspace pull request.
 */
struct SPreviousResultId {
    /**
     * The URI for which the client knows a
     * result id.
     */
    CDocumentUri _Uri;

    /**
     * The value of the previous result id.
     */
    CUTF8String _Value;
};

/**
 * Parameters of the workspace diagnostic request.
 */
struct SWorkspaceDiagnosticParams : SWorkDoneProgressParams, SPartialResultParams {
    /**
     * The additional identifier provided during registration.
     */
    TOptional<CUTF8String> _Identifier;

    /**
     * The currently known diagnostic reports with their
     * previous result ids.
     */
    TArray<SPreviousResultId> _PreviousResultIds;
};

//====================================================================================
// Response structs
//====================================================================================

using SRegistrationResult = SNoParams;

//====================================================================================
// Server API
//====================================================================================

/**
 * Interface for server to send outgoing JSON requests
 */
class ISender
{
public:

    /**
     * Send a notification from server to client
     */
    virtual bool SendNotification(const char* MethodName, const CUTF8String& ParamsJSON) = 0;

    /**
     * Send a request from server to client and queue up response handler
     */
    virtual bool SendRequest(const char* MethodName, const CUTF8String& ParamsJSON) = 0;

    /**
     * Send the response to a client request whose handler returned no response
     * @param RequestIdJSON The request's id, as passed to its handler
     * @param ResultJSON The `"result"` or `"error"` member of the response
     */
    virtual bool SendResponse(const CUTF8String& RequestIdJSON, const CUTF8String& ResultJSON) = 0;

};

/**
 * Interface for server implementation
 */
class IServerImpl
{
public:
    virtual ~IServerImpl() = default;

    /**
     * Connect server with implementation
     */
    virtual void Configure(ISender* Sender) = 0;

    //------------------------------------------------------------------------------------
    // Handlers for requests from client to server
    //------------------------------------------------------------------------------------

    /**
     * The initialize request is sent as the first request from the client to the server.
     */
    virtual TOptional<CUTF8String> OnInitialize(const SInitializeParams& Params) = 0;
 
   /**
     * The initialized notification is sent from the client to the server after the client received
     * the result of the initialize request but before the client is sending any other request or notification to the server.
     * The server can use the initialized notification for example to dynamically register capabilities.
     * The initialized notification may only be sent once.
     */
    virtual TOptional<CUTF8String> OnInitialized(const SInitializedParams& Params) = 0;

    /**
     * The shutdown request is sent from the client to the server.
     * It asks the server to shut down, but to not exit (otherwise the response might not be delivered correctly to the client).
     * There is a separate exit notification that asks the server to exit.
     */
    virtual TOptional<CUTF8String> OnShutdown(const SShutdownParams& Params) = 0;

    /**
     * A notification to ask the server to exit its process.
     * The server should exit with success code 0 if the shutdown request has been received before; otherwise with error code 1.
     */
    virtual TOptional<CUTF8String> OnExit(const SExitParams& Params) = 0;

    /**
     * The watched files notification is sent from the client to the server
     * when the client detects changes to files watched by the language client.
     */
    virtual TOptional<CUTF8String> OnDidChangeWatchedFiles(const SDidChangeWatchedFilesParams& Params) = 0;

    /**
     * The workspace/didChangeWorkspaceFolders notification is sent from the client
     * to the server to inform the server about workspace folder configuration changes.
     */
    virtual TOptional<CUTF8String> OnDidChangeWorkspaceFolders(const SDidChangeWorkspaceFoldersParams& Params) = 0;

    /**
     * The workspace symbol request is sent from the client to the server to list project-wide symbols matching the query string.
     */
    virtual TOptional<CUTF8String> OnWorkspaceSymbol(const SWorkspaceSymbolParams& Params) = 0;

    /**
     * The workspace/executeCommand request is sent from the client to the server to trigger command execution on the server.
     * In most cases the server creates a WorkspaceEdit structure and applies the changes to the workspace
     * using the request workspace/applyEdit which is sent from the server to the client.
     */
    virtual TOptional<CUTF8String> OnExecuteCommand(const SExecuteCommandParams& Params) = 0;

    /**
     * The document open notification is sent from the client to the server to signal newly opened text documents.
     * The document’s truth is now managed by the client and the server must not try to read the document’s truth using the document’s Uri.
     * Open in this sense means it is managed by the client.
     */
    virtual TOptional<CUTF8String> OnDidOpenTextDocument(const SDidOpenTextDocumentParams& Params) = 0;

    /**
     * The document change notification is sent from the client to the server to signal changes to a text document.
     */
    virtual TOptional<CUTF8String> OnDidChangeTextDocument(const SDidChangeTextDocumentParams& Params) = 0;

    /**
     * The document close notification is sent from the client to the server when the document got closed in the client.
     * The document’s truth now exists where the document’s Uri points to (e.g. if the document’s Uri is a file Uri the truth now exists on disk).
     */
    virtual TOptional<CUTF8String> OnDidCloseTextDocument(const SDidCloseTextDocumentParams& Params) = 0;

    /**
     * The Completion request is sent from the client to the server to compute completion items at a given cursor position.
     * Completion items are presented in the IntelliSense user interface.
     */
    virtual TOptional<CUTF8String> OnCompletion(const SCompletionParams& Params) = 0;

    /**
     * The hover request is sent from the client to the server to request hover information at a given text document position.
     */
    virtual TOptional<CUTF8String> OnHover(const STextDocumentPositionParams& Params) = 0;

    /**
     * The signature help request is sent from the client to the server to request signature information at a given cursor position.
     */
    virtual TOptional<CUTF8String> OnSignatureHelp(const STextDocumentPositionParams& Params) = 0;

    /**
     * The go to definition request is sent from the client to the server to resolve the definition location of a symbol at a given text document position.
     */
    virtual TOptional<CUTF8String> OnGoToDefinition(const STextDocumentPositionParams& Params) = 0;

    /**
     * The document highlight request is sent from the client to the server to resolve a document highlights for a given text document position.
     * For programming languages this usually highlights all references to the symbol scoped to this file.
     */
    virtual TOptional<CUTF8String> OnDocumentHighlight(const STextDocumentPositionParams& Params) = 0;

    /**
     * The document symbol request is sent from the client to the server to retrieve a list of symbols found in a given text document.
     */
    virtual TOptional<CUTF8String> OnDocumentSymbol(const SDocumentSymbolParams& Params) = 0;

    /**
     * The code action request is sent from the client to the server to compute commands for a given text document and range.
     * These commands are typically code fixes to either fix problems or to beautify/refactor code.
     */
    virtual TOptional<CUTF8String> OnCodeAction(const SCodeActionParams& Params) = 0;

    /**
     * The document formatting request is sent from the client to the server to format a whole document.
     */
    virtual TOptional<CUTF8String> OnDocumentFormatting(const SDocumentFormattingParams& Params) = 0;

    /**
     * The document range formatting request is sent from the client to the server to format a given range in a document.
     */
    virtual TOptional<CUTF8String> OnDocumentRangeFormatting(const SDocumentRangeFormattingParams& Params) = 0;

    /**
     * The document on type formatting request is sent from the client to the server to format parts of the document during typing.
     */
    virtual TOptional<CUTF8String> OnDocumentOnTypeFormatting(const SDocumentOnTypeFormattingParams& Params) = 0;

    /**
     * The rename request is sent from the client to the server to perform a workspace-wide rename of a symbol.
     */
    virtual TOptional<CUTF8String> OnRename(const SRenameParams& Params) = 0;

    /**
     * The text document diagnostic request is sent from the client to the server to ask the server to compute the diagnostics for a given document.
     * If this returns no response, the server sends it later with `ISender::SendResponse` and `RequestIdJSON`.
     */
    virtual TOptional<CUTF8String> OnDocumentDiagnostic(const CUTF8String& RequestIdJSON, const SDocumentDiagnosticParams& Params) = 0;

    /**
     * The workspace diagnostic request is sent from the client to the server to ask the server to compute 
     * workspace wide diagnostics which previously were pushed from the server to the client.
     * If this returns no response, the server sends it later with `ISender::SendResponse` and `RequestIdJSON`.
     */
    virtual TOptional<CUTF8String> OnWorkspaceDiagnostic(const CUTF8String& RequestIdJSON, const SWorkspaceDiagnosticParams& Params) = 0;

    //------------------------------------------------------------------------------------
    // Handlers for responses to requests from server to client
    //------------------------------------------------------------------------------------

    /**
     * The client/registerCapability request is sent from the server to the client to register for a new capability on the client side.
     */
    virtual EResult OnRegistrationResult(const SRegistrationResult& Result) = 0;

};

/**
 * Interface for server to receive incoming JSON messages
 */
class IReceiver
{
public:

    /**
     * Process a JSON-RPC message coming in from the client
     * Returns the response message JSON and/or result code
     */
    virtual TOptional<CUTF8String> OnReceiveMessage(const CUTF8StringView& MessageJSON) const = 0;

};

/**
 * Message transport protocol interface
 */
class ITransport
{
public:

    /**
     * Connect server with transport
     */
    virtual void Configure(const IReceiver* Receiver) = 0;

    /**
     * Send a JSON-RPC message to the client
     */
    virtual bool SendMessage(const CUTF8String& MessageJSON) const = 0;

};

/**
 * Main server hub
 */
class CServer : public IReceiver, public ISender
{
public:
    CServer(IServerImpl* Impl, ITransport* Transport)
        : _Impl(Impl)
        , _Transport(Transport)
        , _CurrentRequestId(0)
    {
        Impl->Configure(this);
        Transport->Configure(this);
        _RequestsInFlight.Reserve(32);
    }

    virtual ~CServer()  = default;

private:

    /**
     * Process a message coming in from the client
     * Returns the response message JSON and/or result code
     */
    UE_API virtual TOptional<CUTF8String> OnReceiveMessage(const CUTF8StringView& MessageJSON) const override;

    /**
     * Send a notification from server to client.
     */
    UE_API virtual bool SendNotification(const char* MethodName, const CUTF8String& ParamsJSON) override;

    /**
     * Send a request from server to client and queue up response handler.
     */
    UE_API virtual bool SendRequest(const char* MethodName, const CUTF8String& ParamsJSON) override;

    /**
     * Send the response to a client request whose handler returned no response.
     */
    UE_API virtual bool SendResponse(const CUTF8String& RequestIdJSON, const CUTF8String& ResultJSON) override;

    IServerImpl* _Impl;
    ITransport*  _Transport;

    struct SRequestInFlight
    {
        int32_t     _Id;
        const char* _MethodName;
    };
    mutable TArray<SRequestInFlight> _RequestsInFlight;
    mutable int32_t _CurrentRequestId; // Current id for server->client requests

    /// Responsible for synchronization when multiple requests to send notifications/requests are made from different threads.
    std::mutex _ServerMutex;
};

} // namespace LSP
} // namespace uLang

#undef UE_API
