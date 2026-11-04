// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 additions to the MCP server (not in UE6):
//   the instance registry and -ModelContextProtocolPort=auto; the bearer token and read-only mode.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HttpResultCallback.h"
#include "Misc/Optional.h"
#include "ModelContextProtocolUE59Access.h"
#include "Templates/SharedPointer.h"

struct FHttpServerRequest;
struct IModelContextProtocolTool;
class FJsonObject;
class FJsonValue;

namespace UE::ModelContextProtocol::UE59
{
	// ---- ports and the instance registry ----

	/** True when the command line says -ModelContextProtocolPort=auto. */
	bool IsAutoPortMode();

	/** The port for "-ModelContextProtocolPort=auto": the first free port (on the listener's bind address) from a base
	 *  derived from the project path, in 8200-8499 (clear of the 5.9 lane ports 8101-8116). Unset unless auto mode. */
	TOptional<uint32> GetAutoPort();

	/** In auto mode, after Port failed to bind: picks the next free candidate and returns it (unset when none is left). */
	TOptional<uint32> NextAutoPort(uint32 FailedPort);

	/** Pins the listener on Port to loopback before it is created, whatever [HTTPServer.Listeners] says (a project's
	 *  DefaultBindAddress=any for Remote Control must not expose MCP). -ModelContextProtocolAllowRemote or
	 *  [ModelContextProtocol.UE59] bAllowNonLoopback=True keeps the ini's address (and Auto mode then requires the token). */
	void PinListenerBindAddress(uint32 Port);

	/** Writes the instance record (PLAN.md 2.10): %LOCALAPPDATA%/UnrealEngine/Instances/<pid>.json (or, in agent mode, the
	 *  MCP fields of Core's file) and <Project>/Saved/ModelContextProtocol/instance.json. Also fixes this server's token
	 *  decision. Called when the server starts listening. The first server of the process to start owns the record and
	 *  the decision until it stops; another server in the same process (an automation test's) leaves both alone. */
	void WriteInstanceRecord(uint32 Port, const FString& UrlPath);

	/** Removes the instance record (only what this process wrote) when the server on Port owns it. Called when the server
	 *  stops. */
	void RemoveInstanceRecord(uint32 Port);

	/** Folder of the machine-wide instance records. */
	FString GetInstancesDirectory();

	// ---- authentication and read-only mode ----

	enum class ETokenMode : uint8 { Off, Auto, Required };

	/** -ModelContextProtocolToken=off|auto|required, else [ModelContextProtocol.UE59] TokenMode in Engine ini, else Auto.
	 *  An unknown value logs an error and counts as Required (fail closed). */
	MODELCONTEXTPROTOCOL_API ETokenMode GetTokenMode();

	/** The token rule. Off: never. Required: always. Auto (the default): only when the server listens beyond loopback
	 *  (BindAddress is not localhost, 127.x or ::1) or extra allowed origins are configured. On loopback Auto matches UE6,
	 *  which has no token: any local process, and any browser page served from a loopback origin, can call the tools.
	 *  TokenMode=required closes that. */
	MODELCONTEXTPROTOCOL_API bool DecideTokenRequired(ETokenMode Mode, const FString& BindAddress, int32 NumAdditionalAllowedOrigins);

	/** Parses a token mode value (off, auto or required, any case; empty is Auto; anything else is Required). */
	MODELCONTEXTPROTOCOL_API ETokenMode ParseTokenMode(const FString& Value);

	/** Whether requests must carry "Authorization: Bearer <token>": DecideTokenRequired for the token mode, the bind
	 *  address of Port and the configured extra origins. Decided once when the server starts. */
	bool IsTokenRequired(uint32 Port);

	/** The decision IsTokenRequired fixed for the running server (false when no server runs). */
	bool IsCurrentServerTokenRequired();

	/** Called when AdditionalAllowedOrigins is edited in the settings: a running server that needs no token (Auto on
	 *  loopback) requires it from then on when the list now has entries, and rewrites its instance record. */
	void OnAdditionalAllowedOriginsEdited();

	/** The token: 32 bytes from the platform's secure random source, hex-encoded, shared by the editors of one project
	 *  through a file only the user can read (created exclusively, then re-read). */
	FString GetOrCreateToken();

	/** Path of the token file (%LOCALAPPDATA%/UnrealEngine/ModelContextProtocol/tokens/<project key>.token). */
	FString GetTokenFilePath();

	/** Returns false and answers 401 when the request lacks the token while one is required. */
	bool AuthorizeRequest(uint32 Port, const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete);

	/** -ModelContextProtocolReadOnly (and, by default, cooked games without -ModelContextProtocolAllowWrite): only tools
	 *  whose annotations say readOnlyHint=true may run. */
	bool IsReadOnlyMode();

	/** In read-only mode, removes the entries of a toolset schema's "tools" array whose annotations.accessMode is not "read". */
	void RemoveNonReadOnlyTools(TArray<TSharedPtr<FJsonValue>>& Tools);

	/** In read-only mode, the refusal text for a tool that is not read-only; unset when the call may run. */
	TOptional<FString> GetReadOnlyRefusal(const FString& ToolName, const TSharedPtr<FJsonObject>& Annotations);

	/** The same check for a resolved tool object (call_tool itself passes: it checks the tool it forwards to). */
	TOptional<FString> GetReadOnlyRefusal(const IModelContextProtocolTool& Tool);

	/** 32 bytes from the platform's secure random source, hex-encoded (64 characters). Empty if the source failed. */
	FString MakeSecureRandomHex(int32 NumBytes = 32);
}
