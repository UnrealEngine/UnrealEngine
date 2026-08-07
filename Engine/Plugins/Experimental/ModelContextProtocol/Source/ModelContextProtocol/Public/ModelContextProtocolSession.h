// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ModelContextProtocol.h"
#include "ModelContextProtocolCapabilities.h"

#include "HttpResultCallback.h"
#include "Templates/SharedPointer.h"

#include "ModelContextProtocolSession.generated.h"

class FInternetAddr;
class FJsonValue;
struct IModelContextProtocolTool;

UENUM()
enum struct EModelContextProtocolSessionStatus
{
	/** Server and client are handshaking */
	Initializing,
	
	/** Server and client are both initialized */
	Initialized,
};

USTRUCT()
struct FModelContextProtocolClientInfo
{
	GENERATED_BODY()

	UPROPERTY()
	FString Name;

	UPROPERTY()
	FString Title;

	UPROPERTY()
	FString Version;
};

USTRUCT()
struct FModelContextProtocolServerInfo
{
	GENERATED_BODY()

	UPROPERTY()
	FString Name;

	UPROPERTY()
	FString Title;

	UPROPERTY()
	FString Version;
};

USTRUCT()
struct FModelContextProtocolPingResult
{
	GENERATED_BODY()
};

USTRUCT()
struct FModelContextProtocolInitializeParams
{
	GENERATED_BODY()

	UPROPERTY()
	FString ProtocolVersion = UE::ModelContextProtocol::ProtocolVersion;

	UPROPERTY()
	FModelContextProtocolClientCapabilities Capabilities;

	UPROPERTY()
	FModelContextProtocolClientInfo ClientInfo;
};

USTRUCT()
struct FModelContextProtocolInitializeResult
{
	GENERATED_BODY()

	UPROPERTY()
	FString ProtocolVersion = UE::ModelContextProtocol::ProtocolVersion;

	UPROPERTY()
	FModelContextProtocolServerCapabilities Capabilities;

	UPROPERTY()
	FModelContextProtocolServerInfo ServerInfo;

	UPROPERTY()
	TOptional<FString> Instructions;
};

struct FModelContextProtocolToolRequestId
{
	FModelContextProtocolToolRequestId() = default;
	explicit FModelContextProtocolToolRequestId(const TSharedPtr<FJsonValue>& InRequestId) : RequestId(InRequestId) {}

	TSharedPtr<FJsonValue> RequestId;

	bool IsValid() const { return RequestId.IsValid(); }

	MODELCONTEXTPROTOCOL_API bool operator==(const FModelContextProtocolToolRequestId& RHS) const;

	bool operator!=(const FModelContextProtocolToolRequestId& RHS) const
	{
		return !operator==(RHS);
	}

	friend MODELCONTEXTPROTOCOL_API uint32 GetTypeHash(const FModelContextProtocolToolRequestId& InRequestId);
};

struct FModelContextProtocolToolContext
{
	FModelContextProtocolToolContext() = default;

	TSharedPtr<IModelContextProtocolTool> Tool;
	TSharedPtr<FJsonValue> ProgressToken;

	/** Cancellation's fallback write channel: it writes through `EventStreamWrite` when that is set, otherwise
	 * through this, never both, or it double-writes the same parked HTTP request. */
	FHttpResultCallback OnComplete;

	/** Set only for a streaming (progressToken) call, where it aliases `OnComplete`. Carries the progress frames
	 * and, since `CancelActiveRequest` discriminates on `IsSet()`, the cancellation frame. Tests bind both fields
	 * to one callback to count writes across the pair, or leave this unset to exercise the unary branch. */
	FHttpResultCallback EventStreamWrite;

	/** Distinguishes this invocation from an earlier one that used the same id, so `HandleToolResult` cannot
	 * answer a reissued call with a cancelled invocation's late result. */
	uint64 InvocationSerial = 0;

	double LastProgressSeconds = 0.0;
	int32 LastProgressValue = 0;
};

struct FModelContextProtocolSession : TSharedFromThis<FModelContextProtocolSession>
{
	FModelContextProtocolSession() = default;

	FString ID;
	EModelContextProtocolSessionStatus Status = EModelContextProtocolSessionStatus::Initializing;
	FString NegotiatedProtocolVersion = UE::ModelContextProtocol::ProtocolVersion;
	TSharedPtr<FInternetAddr> ClientAddress;
	FModelContextProtocolClientCapabilities ClientCapabilities;

	TMap<FModelContextProtocolToolRequestId, FModelContextProtocolToolContext> ActiveRequests;

	/** Pre-incremented per tools/call, so `InvocationSerial` 0 is never issued. */
	uint64 NextInvocationSerial = 0;

	/** Ids cancelled by the client while their tool may still be running, awaiting its (discarded) late
	 * completion; a reissue of one is rejected, keeping `Tool->CancelAsync(RequestId)` unambiguous at the tool.
	 * Teardown records nothing here, having already unregistered the session. Drained in `HandleToolResult`, so
	 * a tool that never completes a cancelled call holds its id for the rest of the session. Bounded by
	 * `MaxCancelledRequestsPendingCompletionPerSession`; ids cancelled past the cap go untracked and are
	 * reissuable, costing only that ambiguity, never misdelivery, which `InvocationSerial` decides. */
	TSet<FModelContextProtocolToolRequestId> CancelledRequestsPendingCompletion;
};
