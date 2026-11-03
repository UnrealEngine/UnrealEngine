// Copyright Epic Games, Inc. All Rights Reserved.

#include "WFToolset.h"
#include "Misc/AssertionMacros.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "WFCoreRecord.h"
#include "WFModule.h"
#include "WHRefCache.h"
#include "Widgets/SWidget.h"

namespace UE::WidgetFinderToolset::Private
{
	/** Shared, so start/stop/status all report the state identically. */
	FWidgetFinderServiceResponse MakeServiceResponse()
	{
		using namespace UE::WidgetFinder;

		FServiceStatus Status;
		FWidgetFinderModule::Get().GetServiceStatus(Status);

		FWidgetFinderServiceResponse Response;
		Response.bRunning = Status.bRunning;
		Response.Backend = Status.BackendId.IsNone() ? FString() : Status.BackendId.ToString();
		Response.WidgetCount = Status.WidgetCount;
		return Response;
	}

	/**
	 * Mints a WidgetHelper ref per live match, skipping records whose widget has since gone, so every row
	 * has a usable Ref. Shared by Query and the WaitForQuery completion.
	 */
	void BuildResultsFromOutput(const UE::WidgetFinder::FQueryOutput& Output, TArray<FWidgetFinderQueryMatch>& OutResults)
	{
		using namespace UE::WidgetFinder;

		UE::WidgetHelper::FWidgetRefCache& RefCache = UE::WidgetHelper::FWidgetRefCache::Get();
		static const FName QueryRefPrefix("q");

		OutResults.Reserve(OutResults.Num() + Output.Hits.Num());
		for (const FQueryHit& Hit : Output.Hits)
		{
			if (!Hit.Record.IsValid())
			{
				continue;
			}

			const TSharedPtr<const SWidget> Widget = Hit.Widget.Pin();
			if (!Widget.IsValid())
			{
				continue;
			}

			// The store observes read-only but the action tools mutate, so const is cast away at this
			// locate/act boundary. GetOrAssignRef dedups by widget, so the action tools see one ref per widget.
			const TSharedRef<SWidget> WidgetRef = ConstCastSharedRef<SWidget>(Widget.ToSharedRef());
			const FRecord& Record = *Hit.Record;

			FWidgetFinderQueryMatch& Result = OutResults.AddDefaulted_GetRef();
			Result.Ref = RefCache.GetOrAssignRef(WidgetRef, QueryRefPrefix);
			Result.Type = Record.Type;
			Result.Name = Record.Name;
			Result.Path = Record.Path;
			// The one place the id becomes text: the response is BlueprintType, which has no uint64, and hex
			// reads back against logs and the panel where a bit-cast int64 would show up negative.
			Result.StableId = Record.StableId.ToString();
			Result.bVisible = Record.bVisible;
			Result.bDetached = Record.bDetached;
			Result.X = Record.PosX;
			Result.Y = Record.PosY;
			// Absolute, not local, so it shares X/Y's space and the four are one on-screen rect.
			Result.Width = Record.AbsSizeX;
			Result.Height = Record.AbsSizeY;
		}
	}
}

FWidgetFinderServiceResponse UWidgetFinderToolset::StartService()
{
	using namespace UE::WidgetFinder;
	using namespace UE::WidgetFinderToolset::Private;

	FWidgetFinderModule::Get().StartService();

	// After starting, so the caller sees the chosen backend and primed count, and can tell a start that found
	// no working backend from one that stored rows.
	return MakeServiceResponse();
}

FWidgetFinderServiceResponse UWidgetFinderToolset::StopService()
{
	using namespace UE::WidgetFinder;
	using namespace UE::WidgetFinderToolset::Private;

	FWidgetFinderModule::Get().StopService();
	return MakeServiceResponse();
}

FWidgetFinderServiceResponse UWidgetFinderToolset::GetServiceStatus()
{
	using namespace UE::WidgetFinderToolset::Private;

	return MakeServiceResponse();
}

FWidgetFinderQueryResponse UWidgetFinderToolset::Query(const FWidgetFinderQueryRequest& Request)
{
	using namespace UE::WidgetFinder;
	using namespace UE::WidgetFinderToolset::Private;

	FWidgetFinderQueryResponse Response;

	FQueryInput Input;
	Input.Query = Request.Query;
	// The service pages: a negative Limit means no cap, a non-positive Offset starts at the first match.
	if (Request.Limit >= 0)
	{
		Input.Limit = Request.Limit;
	}
	if (Request.Offset > 0)
	{
		Input.Offset = Request.Offset;
	}

	FQueryOutput Output;
	Response.bSuccess = FWidgetFinderModule::Get().RunQuery(Input, Output);
	if (!Response.bSuccess)
	{
		Response.ErrorMessage = Output.ErrorMessage;
		return Response;
	}

	// The service already applied Offset/Limit, so Hits is this page and the total is the pre-paging one.
	Response.TotalMatchCount = Output.TotalMatchCount;
	Response.bResultTruncated = Output.bTruncated;

	BuildResultsFromOutput(Output, Response.Results);
	return Response;
}

FWidgetFinderHighlightResponse UWidgetFinderToolset::Highlight(const FWidgetFinderHighlightRequest& Request)
{
	using namespace UE::WidgetFinder;

	FWidgetFinderHighlightResponse Response;

	// The module owns the query-then-highlight composition, so no widget handles cross this boundary.
	FHighlightInput Input;
	Input.Query = Request.Query;

	FHighlightOutput Output;
	Response.bSuccess = FWidgetFinderModule::Get().HighlightQuery(Input, Output);
	if (!Response.bSuccess)
	{
		Response.ErrorMessage = Output.ErrorMessage;
		return Response;
	}

	Response.TotalMatchCount = Output.MatchCount;
	return Response;
}

void UWidgetFinderToolset::ClearHighlight()
{
	using namespace UE::WidgetFinder;

	FWidgetFinderModule::Get().ClearHighlight();
}

FWidgetFinderQuerySyntaxResponse UWidgetFinderToolset::GetQuerySyntax()
{
	using namespace UE::WidgetFinder;

	// Pure catalog read, so no store or live tree is needed.
	FQuerySyntaxOutput Output;
	FWidgetFinderModule::Get().GetQuerySyntax(Output);

	FWidgetFinderQuerySyntaxResponse Response;
	Response.Description = Output.Description;

	Response.Categories.Reserve(Output.Categories.Num());
	for (const FQuerySyntaxCategory& Category : Output.Categories)
	{
		FWidgetFinderQuerySyntaxCategoryInfo& OutCategory = Response.Categories.AddDefaulted_GetRef();
		OutCategory.Category = Category.Category;
		OutCategory.Description = Category.Description;

		OutCategory.Terms.Reserve(Category.Terms.Num());
		for (const FQuerySyntaxTerm& Term : Category.Terms)
		{
			FWidgetFinderQuerySyntaxTermInfo& OutTerm = OutCategory.Terms.AddDefaulted_GetRef();
			OutTerm.Name = Term.Name;
			OutTerm.Aliases = Term.Aliases;
			OutTerm.Description = Term.Description;
			OutTerm.Signature = Term.Signature;
			OutTerm.Members = Term.Members;
			OutTerm.bTakesSubQuery = Term.bTakesSubQuery;

			OutTerm.Params.Reserve(Term.Params.Num());
			for (const FQuerySyntaxParam& Param : Term.Params)
			{
				FWidgetFinderQuerySyntaxParamInfo& OutParam = OutTerm.Params.AddDefaulted_GetRef();
				OutParam.Name = Param.Name;
				OutParam.Type = Param.Type;
				OutParam.Description = Param.Description;
				OutParam.bOptional = Param.bOptional;
				OutParam.bVariadic = Param.bVariadic;
				OutParam.bAllowMatchAny = Param.bAllowMatchAny;
				OutParam.bAllowPartialMatch = Param.bAllowPartialMatch;
				OutParam.Rule = Param.Rule;
			}
		}
	}

	return Response;
}

UWidgetFinderWaitAsyncResult* UWidgetFinderToolset::WaitForQuery(const FWidgetFinderWaitRequest& Request)
{
	using namespace UE::WidgetFinder;
	using namespace UE::WidgetFinderToolset::Private;

	UWidgetFinderWaitAsyncResult* Result = NewObject<UWidgetFinderWaitAsyncResult>();

	FObserverInput Input;
	Input.Query = Request.Query;
	Input.Comparison = Request.Comparison;
	Input.Threshold = Request.Threshold;
	Input.bMulti = false; // one MCP call is one promise; multi observers are C++-only
	Input.ResultOffset = Request.Offset > 0 ? Request.Offset : 0;

	// Negative means no cap, as in Query.
	if (Request.Limit >= 0)
	{
		Input.ResultLimit = Request.Limit;
	}

	// Negative waits indefinitely, so leave the deadline unset.
	if (Request.TimeoutSeconds >= 0.0)
	{
		Input.TimeoutSeconds = Request.TimeoutSeconds;
	}

	// Keeps the result alive across a possibly long wait: the observer holds this delegate, and so the strong
	// ref, until it resolves.
	TStrongObjectPtr<UWidgetFinderWaitAsyncResult> StrongResult(Result);
	Input.OnResolved.BindLambda([StrongResult](const FObserverOutput& Output) mutable
	{
		checkf(StrongResult.IsValid(), TEXT("Expected UWidgetFinderWaitAsyncResult to be alive"));

		// A failed registration (bad query, no store) carries an error rather than a result.
		if (!Output.ErrorMessage.IsEmpty())
		{
			StrongResult->SetError(Output.ErrorMessage.ToString());
			StrongResult.Reset();
			return;
		}

		FWidgetFinderWaitResponse Response;
		Response.bSuccess = true;
		Response.bConditionMet = Output.bConditionMet;
		Response.bTimedOut = Output.bTimedOut;
		Response.TotalMatchCount = Output.TotalMatchCount;
		Response.bResultTruncated = Output.bTruncated;
		BuildResultsFromOutput(Output, Response.Results);

		StrongResult->Complete(Response);
		StrongResult.Reset();
	});

	// Registration may resolve synchronously (unparseable query, condition already satisfied), completing the result before this returns.
	const int32 ObserverId = FWidgetFinderModule::Get().RegisterQueryObserver(Input);

	// Make sure to unregister the observer if the async task is canceled otherwise it could leave an observer running forever...
	Result->WatchForCancellation(ObserverId);

	return Result;
}
