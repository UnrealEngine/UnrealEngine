// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/PlatformProcess.h"

/** One line of the mock server's request log. */
struct FArtifactMockRequest
{
	int32 Sequence = 0;

	/** item, download-info, agreement, agreement-check, agreement-accept, storage or unknown. */
	FString Call;

	/** Item or agreement id, or the link id for storage. */
	FString Id;

	/** Status sent. 0 when the connection was dropped before a reply. */
	int32 Status = 0;

	/** True when the request had a bearer token. */
	bool bToken = false;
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

	/** Replaces the whole config and waits until the server uses it. Fault counters start again. */
	bool SetConfigJson(const FString& ConfigJson);

	/** Requests seen since Start or the last ClearRequests, oldest first. */
	bool GetRequests(TArray<FArtifactMockRequest>& OutRequests) const;

	/** Requests of one call, such as download-info. */
	bool GetRequests(const FStringView Call, TArray<FArtifactMockRequest>& OutRequests) const;

	/** Forgets the requests seen so far. */
	void ClearRequests();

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
