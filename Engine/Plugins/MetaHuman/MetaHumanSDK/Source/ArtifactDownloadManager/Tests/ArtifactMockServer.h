// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProcess.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"

class FJsonObject;

/** One request the mock server saw, from its request log. */
struct FArtifactMockRequest
{
	int32 Sequence = 0;

	/** When the server logged it: Python time.time(), wall clock seconds since the Unix epoch. */
	double Time = 0.0;

	FString Method;
	FString Path;

	/** item, download-info, agreement, agreement-check, agreement-accept, storage or unknown. */
	FString Call;

	/** Item or agreement id, or the link id for storage. */
	FString Id;

	/** Query parameters in order. Repeated ones are kept. */
	TArray<TPair<FString, FString>> Query;

	/** Empty when the request had no such header. */
	FString Authorization;
	FString Range;

	/** Every request header, as sent. */
	TArray<TPair<FString, FString>> Headers;

	FString Body;

	/** Status sent. 0 when the connection was dropped before a reply. */
	int32 Status = 0;

	/** Index of the fault rule used, or INDEX_NONE. */
	int32 FaultIndex = INDEX_NONE;

	/** True when the reply was cut short. */
	bool bDropped = false;

	/** Sent back as x-epic-correlation-id. */
	FString RequestId;

	/** True if the request had the header. Names match in any case. */
	bool HasHeader(const FStringView Name) const;

	/** True if the query has the parameter, even with an empty value. */
	bool HasQuery(const FStringView Name) const;

	/** First value of a query parameter. Empty if missing. */
	FString GetQueryValue(const FStringView Name) const;

	/** Every value of a query parameter, in order. */
	TArray<FString> GetQueryValues(const FStringView Name) const;
};

/** Runs MockServer/artifact_mock_server.py for tests. Calls are synchronous. Config: see its docstring. */
class FArtifactMockServer
{
public:
	FArtifactMockServer() = default;
	~FArtifactMockServer();

	FArtifactMockServer(const FArtifactMockServer&) = delete;
	FArtifactMockServer& operator=(const FArtifactMockServer&) = delete;

	/** Starts the server and waits until it listens. False with a log line on failure. */
	bool Start();

	/** Stops the server and deletes its folder. */
	void Stop();

	bool IsRunning() const;

	/** http://127.0.0.1:<port>, plain http. Empty when not running. */
	FString GetBaseUrl() const;

	/** Base URL of the content service: <base url>/api/ue/content/. Empty when not running. */
	FString GetServiceUrl() const;

	/** Replaces the whole config and waits until the server uses it. Fault counters start again. */
	bool SetConfig(const TSharedRef<FJsonObject>& Config);

	/** Same as SetConfig, from JSON text. */
	bool SetConfigJson(const FString& ConfigJson);

	/** Requests seen since Start or the last ClearRequests, oldest first. */
	bool GetRequests(TArray<FArtifactMockRequest>& OutRequests) const;

	/** Requests of one call, such as download-info. */
	bool GetRequests(const FStringView Call, TArray<FArtifactMockRequest>& OutRequests) const;

	/** Forgets the requests seen so far. */
	void ClearRequests();

	/** Folder with the config, the request log and server.log. */
	const FString& GetFolder() const
	{
		return Folder;
	}

private:
	/** Reads the complete lines of the request log. */
	bool ReadRequestLines(TArray<FString>& OutLines) const;

	/** server.log, for failure messages. */
	FString ReadServerLog() const;

	FString Folder;
	mutable FProcHandle Process;
	int32 Port = 0;
	int32 ConfigSequence = 0;
	int32 RequestLinesToSkip = 0;
};

#endif // WITH_DEV_AUTOMATION_TESTS
