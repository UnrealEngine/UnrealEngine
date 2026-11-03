// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Modules/ModuleInterface.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "WFCoreRecord.h"
#include "WFCoreTypes.h"
#include "WFQueryTermTypes.h"

class SWidget;
class SWindow;

namespace UE::WidgetFinder
{
	/**
	 * The stored record plus a weak handle to the still-live widget. That handle is const because the finder
	 * observes read-only, so a caller acting on the widget does the const_cast.
	 */
	struct FQueryHit
	{
		FWidgetId StableId;
		FRecordPtr Record;
		TWeakPtr<const SWidget> Widget;
	};

	/** Inputs to RunQuery. A struct so the API can gain options without changing the signature. */
	struct FQueryInput
	{
		/** Query string in the Widget Finder grammar. */
		FString Query;

		/** Max matches to return, and the page size when paired with Offset. Unset returns every match. */
		TOptional<int32> Limit;

		/** Matches to skip before the returned page. Unset or non-positive starts at the first. */
		TOptional<int32> Offset;
	};

	/** Results of RunQuery: the matched page, the pagination totals, and the failure reason. */
	struct FQueryOutput
	{
		/** Each match with a weak handle to its live widget: the Offset/Limit page. Empty on failure. */
		TArray<FQueryHit> Hits;

		/** Total matches before paging, so a pagination UI has something to count against. */
		int32 TotalMatchCount = 0;

		/** True when matches remain past the returned page, the tail having been dropped by Limit. */
		bool bTruncated = false;

		/** Why the query failed. Set only when RunQuery returns false. */
		FText ErrorMessage;
	};

	/**
	 * The query output captured the instant the observer resolved, plus how it resolved. Inherits, so a
	 * caller reads Hits/TotalMatchCount exactly as it would from RunQuery. A non-empty inherited
	 * ErrorMessage means the observer failed: it could not be registered, or the service stopped under it.
	 */
	struct FObserverOutput : public FQueryOutput
	{
		/** Id of the observer that resolved, or INDEX_NONE when it failed before being queued. */
		int32 ObserverId = INDEX_NONE;

		/** True when the count condition became satisfied; false on timeout, cancellation or failed registration. */
		bool bConditionMet = false;

		/** True when the observer's timeout elapsed before its condition was met. */
		bool bTimedOut = false;
	};

	/** Notifies a caller that a query observer resolved: condition met, timed out, cancelled, or failed to register. */
	DECLARE_DELEGATE_OneParam(FOnQueryObserverResolved, const FObserverOutput& /*Output*/);

	/**
	 * Inputs to RegisterQueryObserver. The condition is evaluated on the raw pre-paging match count, so
	 * ResultLimit/ResultOffset page only the Hits handed back on resolution.
	 */
	struct FObserverInput
	{
		/** Query string in the Widget Finder grammar, the same one RunQuery takes. */
		FString Query;

		/** How to compare the live match count against Threshold. */
		EWidgetFinderQueryComparisonOperator Comparison = EWidgetFinderQueryComparisonOperator::GreaterOrEqual;

		/** The count the comparison tests against; GreaterOrEqual 1 waits for a first match to appear. */
		int32 Threshold = 1;

		/** Timeout in seconds. Unset waits indefinitely, 0 times out at once unless already satisfied. */
		TOptional<double> TimeoutSeconds;

		/** Keep observing, re-arming on every false to true edge, instead of removing on the first. */
		bool bMulti = false;

		/** Max hits to return on resolution. Unset returns every hit, 0 none. */
		TOptional<int32> ResultLimit;

		/** Hits to skip on resolution. Pages the returned list only, never the condition. */
		int32 ResultOffset = 0;

		/** Notified on resolution with the captured output. Also fires immediately if registration fails. */
		FOnQueryObserverResolved OnResolved;
	};

	/** Inputs to HighlightQuery. No result cap: every match is outlined. */
	struct FHighlightInput
	{
		/** Query string in the Widget Finder grammar. An empty query clears the highlight. */
		FString Query;
	};

	/** Results of HighlightQuery: how many widgets were highlighted, and the failure reason. */
	struct FHighlightOutput
	{
		/** Widgets matched and highlighted. 0 when the query is empty or nothing matched. */
		int32 MatchCount = 0;

		/** Why the query failed. Set only when HighlightQuery returns false. */
		FText ErrorMessage;
	};

	/** What the finder's service is currently doing. See FWidgetFinderModule::GetServiceStatus. */
	struct FServiceStatus
	{
		/** True between a StartService and a StopService; false means nothing is scanned or stored. */
		bool bRunning = false;

		/** Backend backing the store. NAME_None when stopped, or when no backend could be opened. */
		FName BackendId;

		/** That backend's display name, or empty when there is none. */
		FText BackendDisplayName;

		/** Widget rows currently stored. 0 while stopped, since stopping empties the store. */
		int32 WidgetCount = 0;
	};

	/** One parameter of a query term, flattened for GetQuerySyntax. */
	struct FQuerySyntaxParam
	{
		FString Name;

		/** What the parameter accepts: a String, Bool or Int literal, a Query sub-query, or a Path selector. */
		EWidgetFinderQueryParamType Type = EWidgetFinderQueryParamType::String;

		FString Description;
		bool bOptional = false;
		bool bVariadic = false;

		/** The `*` match-any token is allowed here; false forces a concrete value. */
		bool bAllowMatchAny = true;

		/** A `*` inside the value is allowed (Sav*, *Button); false means exact tokens only, as `checked` is. */
		bool bAllowPartialMatch = false;

		/** The constraint on the value, in words. Empty when the type is the only limit. */
		FString Rule;
	};

	/** One query term, flattened for GetQuerySyntax. */
	struct FQuerySyntaxTerm
	{
		FString Name;
		TArray<FString> Aliases;
		FString Description;

		/** Synthesized usage form. The output's Description carries the token legend. */
		FString Signature;

		TArray<FQuerySyntaxParam> Params;

		/** Fields an aggregate ORs its value across. Empty for every other term. */
		TArray<FString> Members;

		/** True when a param is itself a sub-query or selector path. */
		bool bTakesSubQuery = false;
	};

	/** One category of terms, with its own human description. */
	struct FQuerySyntaxCategory
	{
		EWidgetFinderQueryTermCategory Category = EWidgetFinderQueryTermCategory::Value;
		FString Description;
		TArray<FQuerySyntaxTerm> Terms;
	};

	/** The whole grammar: every term by category, plus an overview and the signature-token legend. */
	struct FQuerySyntaxOutput
	{
		FString Description;
		TArray<FQuerySyntaxCategory> Categories;
	};

	/** Surfaces a host's existing panel (an editor dock tab) instead of opening a standalone window. */
	DECLARE_DELEGATE(FOnSurfaceWidgetFinderPanel);

	/**
	 * Runtime module. Owns the shared query service the browser panel, developer C++ and the agent toolset
	 * all query through, and exposes the browser through the `WidgetFinder.Open` console command.
	 *
	 * The service is off by default and mirrors nothing until StartService, so a session that never asks for
	 * the store pays nothing. While stopped, everything reading the store fails with a message naming the
	 * ways to start it rather than starting it silently.
	 *
	 * The panel is Slate-only, so it also works under -game and in a packaged Development build. A host that
	 * surfaces it another way registers that with SetPanelSurfaceHandler, which is how the editor module
	 * points the console command at its Window > Developer Tools > Debug tab.
	 */
	class FWidgetFinderModule : public IModuleInterface
	{
	public:
		FWidgetFinderModule();
		virtual ~FWidgetFinderModule() override;

		//~ IModuleInterface
		virtual void ShutdownModule() override;

		/** The loaded module instance. */
		static WIDGETFINDER_API FWidgetFinderModule& Get();

		/** Create the browser panel, for a host to place in a dock tab or a window. */
		WIDGETFINDER_API TSharedRef<SWidget> CreatePanel();

		/**
		 * Routes `WidgetFinder.Open` to a host that already presents the panel, so exactly one exists however
		 * it was opened. Pass an unbound delegate on host shutdown to fall back to the module's own window.
		 */
		WIDGETFINDER_API void SetPanelSurfaceHandler(FOnSurfaceWidgetFinderPanel Handler);

		/** Show the browser: the host's panel when a surface handler is set, else the module's own window. */
		WIDGETFINDER_API void OpenPanel();

		/**
		 * Open the highest-priority storage backend that works and begin mirroring the live Slate tree.
		 * Idempotent, and refused once engine exit has been requested. A start after a stop re-primes from
		 * the whole live tree, as the panel's Refresh does, then keeps up incrementally.
		 */
		WIDGETFINDER_API void StartService();

		/**
		 * Stop mirroring and close the store, emptying it. Idempotent. Pending query observers are cancelled
		 * with a reason so nobody is left waiting, and the highlight is dropped.
		 */
		WIDGETFINDER_API void StopService();

		/** Is the service currently mirroring the live tree? */
		WIDGETFINDER_API bool IsServiceRunning() const;

		/** Fill Output with what the service is doing: running, backend, and stored widget count. */
		WIDGETFINDER_API void GetServiceStatus(FServiceStatus& Output) const;

		/**
		 * Query the live Slate tree (grammar: see FQueryInput), filling Output with each match
		 * and a weak handle to its live widget. The cross-module, agent-facing and C++ developer entry point.
		 *
		 * Returns false when the query could not run at all (service stopped, syntax error, no open store),
		 * leaving Hits empty and ErrorMessage filled.
		 */
		WIDGETFINDER_API bool RunQuery(const FQueryInput& Input, FQueryOutput& Output);

		/**
		 * Outline every match in its owning window with the Widget Reflector's debug border. Replaces any
		 * highlight already showing and persists until cleared, which an empty query also does. Only attached
		 * widgets in a painting window draw, so a detached match counts in MatchCount but stays invisible
		 * until its tab or window is surfaced.
		 *
		 * Returns false when the query could not run, filling ErrorMessage and leaving the highlight alone.
		 */
		WIDGETFINDER_API bool HighlightQuery(const FHighlightInput& Input, FHighlightOutput& Output);

		/** Clear any active highlight overlay. */
		WIDGETFINDER_API void ClearHighlight();

		/**
		 * Register an observer resolving asynchronously, without polling, the moment the query's raw match
		 * count first satisfies Comparison/Threshold, or when TimeoutSeconds elapses. The store is re-checked
		 * after each cache flush and once at registration, so an already-true condition resolves right away.
		 * A single-shot observer then removes itself, a multi observer re-arms on the next edge.
		 *
		 * An unparseable query, or no open store, resolves OnResolved immediately with a filled ErrorMessage
		 * and queues nothing. Returns the observer id, or INDEX_NONE when registration failed.
		 */
		WIDGETFINDER_API int32 RegisterQueryObserver(const FObserverInput& Input);

		/** Remove a query observer by id. No-op if it already resolved or was removed. */
		WIDGETFINDER_API void UnregisterQueryObserver(int32 ObserverId);

		/**
		 * The grammar flattened for discovery. Reads the static term registry, so it needs no store and a
		 * caller learns the grammar from the parser's own registry rather than from docs that can drift.
		 */
		WIDGETFINDER_API void GetQuerySyntax(FQuerySyntaxOutput& Output) const;

	private:
		/** Used to keep the engine service private and outside public header */
		class FImpl;
		TUniquePtr<FImpl> Impl;

		/** Set by a host that presents the panel itself, unbound otherwise. See SetPanelSurfaceHandler. */
		FOnSurfaceWidgetFinderPanel PanelSurfaceHandler;

		/** The window this module opened, so a second OpenPanel focuses it instead of opening another. */
		TWeakPtr<SWindow> PanelWindow;
	};
}
