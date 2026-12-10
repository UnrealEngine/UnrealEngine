// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FJsonValue;
class IMcpConnection;

namespace UE::Tasks
{
	class FCancellationToken;
}

/**
 * The progress notifications of a tools/call request whose params carry _meta.progressToken (MCP 2025-06-18): while the
 * call runs, its client gets notifications/progress with how far the call got and what it does. Claude Code shows the
 * message under the running tool, with the percentage of the total when there is one, and every notification starts its
 * idle timeout over: it gives up on a call to a stdio server after 30 minutes with neither a response nor progress.
 *
 * The long parts of a call report, from any thread: trace_open's analysis passes (the bytes read of the trace file, from
 * the analysis thread), the memory queries (the allocations scanned) and trace_export_stream (the bytes written).
 * FMcpServer makes one for each request with a progress token, the current one of the main thread while the tool runs
 * (FMcpProgressScope), and closes it before the response.
 */
class FMcpProgress : public TSharedFromThis<FMcpProgress>
{
public:
	/** How long a call runs before its first notification, and the least time between two. */
	static constexpr double IntervalSeconds = 1.0;

	/** InCancellationToken: the request's, or null; read only until Close. */
	FMcpProgress(const TSharedRef<IMcpConnection>& InConnection, const TSharedRef<FJsonValue>& InToken,
		const UE::Tasks::FCancellationToken* InCancellationToken);

	/**
	 * Thread-safe. Sends Progress, of Total when Total > 0, with the message MakeMessage returns, unless the request was
	 * closed or cancelled, IntervalSeconds have not passed since the start or the last notification, or Progress is not
	 * above the last one sent: MCP requires it to grow with every notification. The callers report often, so a report
	 * dropped for the interval is soon followed by a newer one.
	 */
	void Report(double Progress, double Total, TFunctionRef<FString()> MakeMessage);

	/**
	 * Thread-safe. Once it returns, no notification is sent; the server calls it before the response. It lets go of the
	 * token and the connection: the stream of a loaded trace's analysis keeps its progress for as long as the trace stays
	 * loaded.
	 */
	void Close();

private:
	/** Until Close. Weak: the client's connection goes when the client does. */
	TWeakPtr<IMcpConnection> Connection;
	/** Until Close. */
	TSharedPtr<FJsonValue> Token;
	/** Until Close. */
	const UE::Tasks::FCancellationToken* CancellationToken;

	FCriticalSection Lock;
	/** The start, until the first notification. */
	double LastSentSeconds = 0.0;
	double LastSentProgress = 0.0;
	bool bSentAny = false;
	bool bClosed = false;
};

/**
 * Makes a request's progress the current one of the thread that handles the request, as UE::Tasks::FCancellationTokenScope
 * does for its cancellation token, so that the code that runs long reports without being passed it. Scopes nest.
 */
class FMcpProgressScope
{
public:
	/** Progress may be null: the request has no progress token. */
	explicit FMcpProgressScope(FMcpProgress* Progress);
	~FMcpProgressScope();

	FMcpProgressScope(const FMcpProgressScope&) = delete;
	FMcpProgressScope& operator=(const FMcpProgressScope&) = delete;

	/** This thread's current progress; null when it handles no request, or one without a progress token. */
	static TSharedPtr<FMcpProgress> GetCurrent();

	/** Reports to this thread's current progress, if there is one (FMcpProgress::Report). */
	static void Report(double Progress, double Total, TFunctionRef<FString()> MakeMessage);

private:
	FMcpProgress* const Previous;
};

/** A size for a progress message, such as "4 KB", "412 MB" or "9.6 GB". */
FString FormatProgressBytes(uint64 Bytes);
