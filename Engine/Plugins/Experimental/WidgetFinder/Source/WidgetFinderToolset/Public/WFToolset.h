// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolsetDefinition.h"
#include "UObject/ObjectMacros.h"
#include "WFToolsetTypes.h"
#include "WFToolsetWaitAsyncResult.h"
#include "WFToolset.generated.h"

/**
 * Agent toolset that locates live Slate widgets via the Widget Finder query grammar. Registered on module startup.
 * The service is OFF by default, call StartService first: until then nothing is mirrored and the query tools fail saying so.
 * This toolset only finds widgets. Interaction belongs to the SlateInspectorToolset: each query result carries a `Ref`
 * minted into that toolset's shared ref cache, so an agent locates here and acts there.
 *
 * Prefer using this toolset to locate widgets over SlateInspectorToolset Snapshot/Observe/Screenshot tools (fallback).
 */
UCLASS(BlueprintType, Hidden, MinimalAPI)
class UWidgetFinderToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Retrieve the complete query grammar, so a Query can be built without guessing. Call this first when
	 * unsure of the syntax, the response's Description carries the signature-token legend. Service does not need to be started.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetFinderToolset")
	static WIDGETFINDERTOOLSET_API FWidgetFinderQuerySyntaxResponse GetQuerySyntax();

	/**
	 * Begin mirroring the live Slate widget tree into the store, so Query/Highlight/WaitForQuery can work.
	 * The service is OFF by default, so call this once before locating widgets and leave it running for the session.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetFinderToolset")
	static WIDGETFINDERTOOLSET_API FWidgetFinderServiceResponse StartService();

	/**
	 * Stop mirroring and empty the store, ending the scanning cost. Any pending WaitForQuery
	 * fails immediately instead of waiting out its timeout, and the query tools fail until StartService.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetFinderToolset")
	static WIDGETFINDERTOOLSET_API FWidgetFinderServiceResponse StopService();

	/** Read the service state without changing it, to check it is up or that a start stored something. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetFinderToolset")
	static WIDGETFINDERTOOLSET_API FWidgetFinderServiceResponse GetServiceStatus();

	/**
	 * Locate live Slate widgets using query syntax (to learn it: call GetQuerySyntax).
	 * Requires a running service, and fails if none.
	 *
	 * Check bSuccess/ErrorMessage before reading Results, since a syntax error returns no matches, and
	 * TotalMatchCount/bResultTruncated to tell an under-constrained query from an exact one.
	 * Results include a `Ref` for SlateInspectorToolset to act on the widget.
	 *
	 * First use Query/WaitForQuery before SlateInspectorToolset Snapshot/Observe/Screenshot tools (fallback).
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetFinderToolset")
	static WIDGETFINDERTOOLSET_API FWidgetFinderQueryResponse Query(const FWidgetFinderQueryRequest& Request);

	/**
	 * Outline every match in the live UI with the Widget Reflector's debug border, to see what a query
	 * selects while testing it. Requires a running service. Replaces any highlight already showing and
	 * persists until ClearHighlight or an empty query. Detached matches count in TotalMatchCount but only
	 * draw once their tab or window is surfaced.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetFinderToolset")
	static WIDGETFINDERTOOLSET_API FWidgetFinderHighlightResponse Highlight(const FWidgetFinderHighlightRequest& Request);

	/** Remove any highlight overlay drawn by Highlight. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "WidgetFinderToolset")
	static WIDGETFINDERTOOLSET_API void ClearHighlight();

	/**
	 * Wait, without polling, until a query's raw match count satisfies Comparison/Threshold, then return the
	 * matching widgets. Prefer this over repeatedly calling Query to observe UI a prior action will change.
	 *
	 * Completes exactly once: on the condition with bConditionMet, or on TimeoutSeconds with bTimedOut, which
	 * is still a successful call. An unparseable query or a stopped service fails the call outright, as does
	 * stopping the service while the wait is pending.
	 *
	 * First use Query/WaitForQuery before SlateInspectorToolset Snapshot/Observe/Screenshot tools (fallback).
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "WidgetFinderToolset")
	static WIDGETFINDERTOOLSET_API UWidgetFinderWaitAsyncResult* WaitForQuery(const FWidgetFinderWaitRequest& Request);
};
