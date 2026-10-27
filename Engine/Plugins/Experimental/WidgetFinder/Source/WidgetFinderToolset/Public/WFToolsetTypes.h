// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "WFQueryTermTypes.h"
#include "WFToolsetTypes.generated.h"

/** One widget located by a Widget Finder query. */
USTRUCT(BlueprintType)
struct FWidgetFinderQueryMatch
{
	GENERATED_BODY()

	/** Pass to the SlateInspectorToolset action tools (Click, Type, ...) to act on this widget, eg: "q_12". */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FName Ref;

	/** Concrete Slate type (eg: SButton). */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Type;

	/** Friendly name from reflection metadata, or the type when unnamed. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Name;

	/** Canonical selector path identifying the widget, and a valid query on its own. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Path;

	/**
	 * Structural, frame-stable identity in the store, as sixteen hex digits. Correlates a match with the
	 * panel and the logs; to act on the widget, pass Ref to the SlateInspector tools instead.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString StableId;

	/** Currently visible in the live UI. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bVisible = false;

	/**
	 * Not attached to a visible top-level window (inactive dock tab, dismissed popup). The action tools
	 * need the widget in the live tree, so surface its tab or window before acting on it.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bDetached = false;

	/** Absolute desktop-space top-left of the widget's last cached geometry. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	float X = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	float Y = 0.0f;

	/**
	 * Absolute (DPI-scaled) size, in X/Y's space, so the four together are one on-screen rect centred on
	 * (X + Width/2, Y + Height/2). Not what the grammar matches on, which is the local unscaled size.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	float Width = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	float Height = 0.0f;
};

/** Inputs to Query. A struct so the tool can gain options without changing its signature. */
USTRUCT(BlueprintType)
struct FWidgetFinderQueryRequest
{
	GENERATED_BODY()

	/**
	 * Widget Finder query. Call GetQuerySyntax for the grammar: it is generated from the parser's own term
	 * registry, so it cannot drift from what this accepts.
	 */
	UPROPERTY(BlueprintReadWrite, Category = "WidgetFinderToolset")
	FString Query;

	/** Maximum matches to return in this page; -1 for no limit. */
	UPROPERTY(BlueprintReadWrite, Category = "WidgetFinderToolset")
	int32 Limit = 50;

	/** Matches to skip before this page. Paginate by advancing in steps of Limit, up to TotalMatchCount. */
	UPROPERTY(BlueprintReadWrite, Category = "WidgetFinderToolset")
	int32 Offset = 0;
};

/**
 * Inputs to WaitForQuery. The inherited Query/Limit/Offset page the matches handed back on resolution,
 * exactly as in Query; the fields below decide what resolves the wait.
 */
USTRUCT(BlueprintType)
struct FWidgetFinderWaitRequest : public FWidgetFinderQueryRequest
{
	GENERATED_BODY()

	/**
	 * Tested against the RAW live match count, never the Limit/Offset page (eg: GreaterOrEqual 1 waits for a
	 * widget to appear, Equal 0 for it to disappear).
	 */
	UPROPERTY(BlueprintReadWrite, Category = "WidgetFinderToolset")
	EWidgetFinderQueryComparisonOperator Comparison = EWidgetFinderQueryComparisonOperator::GreaterOrEqual;

	/** The count the comparison tests against. */
	UPROPERTY(BlueprintReadWrite, Category = "WidgetFinderToolset")
	int32 Threshold = 1;

	/** Resolve as a timeout after this many seconds. Negative waits indefinitely; 0 checks once. */
	UPROPERTY(BlueprintReadWrite, Category = "WidgetFinderToolset")
	double TimeoutSeconds = 10.0;
};

/** Whether the call ran, why it failed, and how much it matched, so an agent can self-correct. */
USTRUCT(BlueprintType)
struct FWidgetFinderResponseBase
{
	GENERATED_BODY()

	/** False when the call could not run at all (eg: a syntax error); see ErrorMessage. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bSuccess = true;

	/** Why the call failed, when bSuccess is false; empty on success. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FText ErrorMessage;

	/** Total matches before paging, so an under-constrained query is distinguishable from an exact one. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	int32 TotalMatchCount = 0;
};

/** Outcome of a Query call: the located widgets, plus the base's success and match counts. */
USTRUCT(BlueprintType)
struct FWidgetFinderQueryResponse : public FWidgetFinderResponseBase
{
	GENERATED_BODY()

	/** True when matches remain past this page, the tail having been dropped by Limit. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bResultTruncated = false;

	/** The located widgets: the Offset/Limit page of the full match set. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	TArray<FWidgetFinderQueryMatch> Results;
};

/** Outcome of a WaitForQuery call: a query response, plus how the wait ended. */
USTRUCT(BlueprintType)
struct FWidgetFinderWaitResponse : public FWidgetFinderQueryResponse
{
	GENERATED_BODY()

	/** True when the count condition became satisfied. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bConditionMet = false;

	/** True when the timeout elapsed first. Still a successful call, not an error. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bTimedOut = false;
};

/** Inputs to Highlight. Only a query: every match is outlined, so there is no result cap. */
USTRUCT(BlueprintType)
struct FWidgetFinderHighlightRequest
{
	GENERATED_BODY()

	/** Widget Finder query, as Query takes (see GetQuerySyntax). Empty clears the highlight. */
	UPROPERTY(BlueprintReadWrite, Category = "WidgetFinderToolset")
	FString Query;
};

/** Outcome of a Highlight call. The base's TotalMatchCount is the number of widgets outlined. */
USTRUCT(BlueprintType)
struct FWidgetFinderHighlightResponse : public FWidgetFinderResponseBase
{
	GENERATED_BODY()
};

/**
 * Service state, returned by StartService/StopService/GetServiceStatus. Start and stop are idempotent and
 * report state rather than success, read bRunning/WidgetCount to see what the call actually left behind
 * (a start refused during engine shutdown reports bRunning false).
 */
USTRUCT(BlueprintType)
struct FWidgetFinderServiceResponse
{
	GENERATED_BODY()

	/** True when the service is mirroring the live widget tree, so queries will work. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bRunning = false;

	/** Storage backend holding the data (eg: TEDS, SQLite). Empty while stopped. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Backend;

	/** Widgets currently stored. 0 while stopped, since stopping empties the store. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	int32 WidgetCount = 0;
};

/** One parameter of a query term returned by GetQuerySyntax. */
USTRUCT(BlueprintType)
struct FWidgetFinderQuerySyntaxParamInfo
{
	GENERATED_BODY()

	/** Parameter name (eg: value, x, step). */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Name;

	/** What the parameter accepts, a literal or a nested node; see EWidgetFinderQueryParamType. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	EWidgetFinderQueryParamType Type = EWidgetFinderQueryParamType::String;

	/** What the parameter means. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Description;

	/** The argument may be omitted, having a default. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bOptional = false;

	/** Accepts one or more, comma-separated. Only ever the last parameter. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bVariadic = false;

	/** The `*` match-any token is allowed here; false forces a concrete value. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bAllowMatchAny = true;

	/** A `*` inside the value is allowed (Sav*, *Button); false means exact tokens only. String parameters only. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bAllowPartialMatch = false;

	/** The constraint in words (eg: value should be 1 or more), which Signature states compactly. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Rule;
};

/** One query term returned by GetQuerySyntax. */
USTRUCT(BlueprintType)
struct FWidgetFinderQuerySyntaxTermInfo
{
	GENERATED_BODY()

	/** Canonical name (eg: type, has, and). */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Name;

	/** Accepted alternative names (eg: contains, descendant for has). */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	TArray<FString> Aliases;

	/** What the term matches. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Description;

	/** Usage form. FWidgetFinderQuerySyntaxResponse::Description carries the token legend. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Signature;

	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	TArray<FWidgetFinderQuerySyntaxParamInfo> Params;

	/** Fields an aggregate ORs its value across. Empty for every other term. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	TArray<FString> Members;

	/** True when a param is itself a sub-query or selector path. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	bool bTakesSubQuery = false;
};

/** One category of query terms returned by GetQuerySyntax. */
USTRUCT(BlueprintType)
struct FWidgetFinderQuerySyntaxCategoryInfo
{
	GENERATED_BODY()

	/** Which category this is; see EWidgetFinderQueryTermCategory. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	EWidgetFinderQueryTermCategory Category = EWidgetFinderQueryTermCategory::Value;

	/** Rules that apply to every term in this category. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Description;

	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	TArray<FWidgetFinderQuerySyntaxTermInfo> Terms;
};

/** The complete query grammar, every term grouped by category. */
USTRUCT(BlueprintType)
struct FWidgetFinderQuerySyntaxResponse
{
	GENERATED_BODY()

	/** Grammar overview plus the legend every per-term Signature is written in. Read this before the terms. */
	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	FString Description;

	UPROPERTY(BlueprintReadOnly, Category = "WidgetFinderToolset")
	TArray<FWidgetFinderQuerySyntaxCategoryInfo> Categories;
};
