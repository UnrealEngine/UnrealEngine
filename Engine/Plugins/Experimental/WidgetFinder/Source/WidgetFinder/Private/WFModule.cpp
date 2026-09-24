// Copyright Epic Games, Inc. All Rights Reserved.

#include "WFModule.h"
#include "CoreGlobals.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Internationalization.h"
#include "IWFCoreStore.h"
#include "Modules/ModuleManager.h"
#include "Query/WFQuery.h"
#include "Query/WFQueryParamRules.h"
#include "Query/WFQueryTermRegistry.h"
#include "Service/WFQueryService.h"
#include "Templates/SharedPointer.h"
#include "Types/ISlateMetaData.h"
#include "UObject/NameTypes.h"
#include "WFCoreBackendRegistry.h"
#include "WFLog.h"
#include "WFTags.h"
#include "Widgets/Documentation/SWFDocumentation.h"
#include "Widgets/SWFPanel.h"
#include "Widgets/SWindow.h"

#define LOCTEXT_NAMESPACE "WFModule"

DEFINE_LOG_CATEGORY(LogWidgetFinder);

namespace UE::WidgetFinder
{
	namespace Private::Module
	{
		/**
		 * Returned by every store-reading entry point while the service is stopped. Names all three ways to
		 * start it, since the caller could be at the console, an agent, or the panel.
		 */
		static const FText& GetServiceStoppedError()
		{
			static const FText ServiceStoppedError = LOCTEXT("ServiceStopped",
				"The Widget Finder service is stopped, so nothing is stored. Start it with the WidgetFinder.Start console command, the StartService tool, or the panel's Start button.");
			return ServiceStoppedError;
		}

		/** So a console Start or Stop reports its outcome rather than going silent. */
		static void LogServiceStatus()
		{
			FServiceStatus Status;
			FWidgetFinderModule::Get().GetServiceStatus(Status);

			if (!Status.bRunning)
			{
				UE_LOGF(LogWidgetFinder, Display, "Widget Finder service stopped; the store is empty.");
				return;
			}

			UE_LOGF(LogWidgetFinder, Display, "Widget Finder service running on backend '%ls' with %d widget(s).",
				*Status.BackendId.ToString(), Status.WidgetCount);
		}

		static FAutoConsoleCommand OpenPanelCommand(
			TEXT("WidgetFinder.Open"),
			TEXT("Open the Widget Finder browser over the live Slate widget tree."),
			FConsoleCommandDelegate::CreateLambda([]
			{
				FWidgetFinderModule::Get().OpenPanel();
			}));

		static FAutoConsoleCommand StartServiceCommand(
			TEXT("WidgetFinder.Start"),
			TEXT("Start the Widget Finder service: mirror the live Slate widget tree into the store (off by default). Re-scans from scratch, then keeps up incrementally."),
			FConsoleCommandDelegate::CreateLambda([]
			{
				FWidgetFinderModule::Get().StartService();
				LogServiceStatus();
			}));

		static FAutoConsoleCommand StopServiceCommand(
			TEXT("WidgetFinder.Stop"),
			TEXT("Stop the Widget Finder service: stop mirroring and empty the store. Queries fail until it is started again."),
			FConsoleCommandDelegate::CreateLambda([]
			{
				FWidgetFinderModule::Get().StopService();
				LogServiceStatus();
			}));
	}

	class FWidgetFinderModule::FImpl
	{
	public:
		/** Creates the shared service on first use, it then lives for the module's session. */
		Private::FQueryService& EnsureQueryService()
		{
			if (!QueryService.IsValid())
			{
				// Inert at creation: nothing is scanned and no backend opened until StartService, costs nothing.
				QueryService = MakeShared<Private::FQueryService>();
			}
			return *QueryService;
		}

		/** Shared only so panels can hold it weakly: an open dock tab outlives ShutdownModule. */
		TSharedPtr<Private::FQueryService> QueryService;
	};

	FWidgetFinderModule::FWidgetFinderModule()
		: Impl(MakeUnique<FImpl>())
	{
	}

	// Out-of-line so the service is destroyed here, where its type is complete.
	FWidgetFinderModule::~FWidgetFinderModule() = default;

	FWidgetFinderModule& FWidgetFinderModule::Get()
	{
		static const FLazyName ModuleName = "WidgetFinder";
		return FModuleManager::LoadModuleChecked<FWidgetFinderModule>(ModuleName);
	}

	void FWidgetFinderModule::StartService()
	{
		// Nothing left to observe once shutdown began, and a start's Slate and ticker subscriptions would
		// only have to be unwound again during teardown.
		if (IsEngineExitRequested())
		{
			UE_LOGF(LogWidgetFinder, Warning, "Not starting the Widget Finder service: engine exit has been requested.");
			return;
		}

		Impl->EnsureQueryService().Start();
	}

	void FWidgetFinderModule::StopService()
	{
		// Creating a service here, only to stop it, would be pointless.
		if (Impl->QueryService.IsValid())
		{
			Impl->QueryService->Stop();
		}
	}

	bool FWidgetFinderModule::IsServiceRunning() const
	{
		return Impl->QueryService.IsValid() && Impl->QueryService->IsRunning();
	}

	void FWidgetFinderModule::GetServiceStatus(FServiceStatus& Output) const
	{
		Output = FServiceStatus();
		if (!IsServiceRunning())
		{
			return;
		}

		Output.bRunning = true;
		Output.BackendId = Impl->QueryService->GetActiveBackendId();
		Output.BackendDisplayName = FBackendRegistry::Get().GetDisplayName(Output.BackendId);
		if (const IStore* Store = Impl->QueryService->GetStore())
		{
			Output.WidgetCount = Store->GetWidgetCount();
		}
	}

	bool FWidgetFinderModule::RunQuery(const FQueryInput& Input, FQueryOutput& Output)
	{
		Output.Hits.Reset();
		Output.TotalMatchCount = 0;
		Output.bTruncated = false;
		Output.ErrorMessage = FText::GetEmpty();

		// A query never starts the service implicitly, it says how to start it.
		if (!IsServiceRunning())
		{
			Output.ErrorMessage = Private::Module::GetServiceStoppedError();
			return false;
		}

		Private::FQueryService& Service = Impl->EnsureQueryService();

		if (Service.GetStore() == nullptr)
		{
			Output.ErrorMessage = LOCTEXT("QueryStoreUnavailable", "No store is open, so the query could not run.");
			return false;
		}

		// The service pages and reports the pre-paging total, so the caller can paginate.
		Private::FQueryExec Exec;
		Exec.Limit = Input.Limit;
		Exec.Offset = Input.Offset;

		Private::FQueryResult Result;
		if (!Service.RunQuery(Input.Query, Exec, Result))
		{
			// A parse error yields no matches, so surface the reason: a broken query and one that
			// legitimately matched nothing look alike otherwise.
			Output.ErrorMessage = Result.Error.IsEmpty()
				? LOCTEXT("QuerySyntaxError", "Query syntax error: the query could not be parsed.")
				: Result.Error;
			return false;
		}

		// Records into hits, each with a live-widget handle. Shared with the observer registry.
		Service.BuildQueryOutput(Result, Output);
		return true;
	}

	bool FWidgetFinderModule::HighlightQuery(const FHighlightInput& Input, FHighlightOutput& Output)
	{
		Output.MatchCount = 0;
		Output.ErrorMessage = FText::GetEmpty();

		// An empty query highlights nothing. Clearing rather than falling through to RunQuery matters, an
		// empty string parsing to match-all, which would outline the whole tree. Legal while stopped, so it
		// goes through the guarded ClearHighlight instead of creating a service to clear nothing.
		if (Input.Query.TrimStartAndEnd().IsEmpty())
		{
			ClearHighlight();
			return true;
		}

		// Unpaged: every match is outlined, and MatchCount reports the full total below.
		FQueryInput QueryInput;
		QueryInput.Query = Input.Query;

		FQueryOutput QueryOutput;
		if (!RunQuery(QueryInput, QueryOutput))
		{
			Output.ErrorMessage = QueryOutput.ErrorMessage;
			return false; // a failed query leaves the current highlight untouched
		}

		// The live widgets RunQuery already resolved, skipping any whose widget has since gone. SetHighlight
		// replaces whatever was showing, be it a prior call or the panel selection.
		TArray<TWeakPtr<const SWidget>> Widgets;
		Widgets.Reserve(QueryOutput.Hits.Num());
		for (const FQueryHit& Hit : QueryOutput.Hits)
		{
			if (Hit.Widget.IsValid())
			{
				Widgets.Add(Hit.Widget);
			}
		}

		Impl->EnsureQueryService().SetHighlight(Widgets);
		Output.MatchCount = QueryOutput.TotalMatchCount;
		return true;
	}

	void FWidgetFinderModule::ClearHighlight()
	{
		// A stopped or never-created service holds no highlighter, and clearing is a no-op, not an error.
		if (Impl->QueryService.IsValid())
		{
			Impl->QueryService->ClearHighlight();
		}
	}

	int32 FWidgetFinderModule::RegisterQueryObserver(const FObserverInput& Input)
	{
		// As in RunQuery, a wait never starts the service. Resolved through the delegate below, so the caller
		// learns why on the channel it already listens on.
		if (!IsServiceRunning())
		{
			FObserverOutput Output;
			Output.ErrorMessage = Private::Module::GetServiceStoppedError();
			Input.OnResolved.ExecuteIfBound(Output);
			return INDEX_NONE;
		}

		Private::FQueryService& Service = Impl->EnsureQueryService();

		// A registration that cannot proceed resolves the delegate at once with an error, rather than
		// returning a bare failure, so the caller learns why on the channel it already listens on.
		const auto ResolveWithError = [&Input](FText ErrorText)
		{
			FObserverOutput Output;
			Output.ErrorMessage = MoveTemp(ErrorText);
			Input.OnResolved.ExecuteIfBound(Output);
		};

		if (Service.GetStore() == nullptr)
		{
			ResolveWithError(LOCTEXT("ObserverStoreUnavailable", "No store is open, so the observer could not be registered."));
			return INDEX_NONE;
		}

		TValueOrError<Private::FQueryNodePtr, FText> Parsed = Private::Query::Parse(Input.Query);
		if (Parsed.HasError())
		{
			ResolveWithError(Parsed.StealError());
			return INDEX_NONE;
		}

		return Service.RegisterObserver(Parsed.StealValue(), Input);
	}

	void FWidgetFinderModule::UnregisterQueryObserver(int32 ObserverId)
	{
		if (Impl->QueryService.IsValid())
		{
			Impl->QueryService->UnregisterObserver(ObserverId);
		}
	}

	void FWidgetFinderModule::GetQuerySyntax(FQuerySyntaxOutput& Output) const
	{
		Output = FQuerySyntaxOutput();

		// A static catalog read, so no store or live tree is needed.
		const Private::FQueryTermCatalog& Catalog = Private::Query::GetRegisteredTerms();
		Output.Description = Catalog.Description.ToString();

		// Enum order, not TMap iteration order, for a stable and learnable layout.
		static const EWidgetFinderQueryTermCategory CategoryOrder[] = {
			EWidgetFinderQueryTermCategory::Value,
			EWidgetFinderQueryTermCategory::Meta,
			EWidgetFinderQueryTermCategory::Aggregate,
			EWidgetFinderQueryTermCategory::Combinator,
			EWidgetFinderQueryTermCategory::Relationship,
			EWidgetFinderQueryTermCategory::Selector,
		};

		for (const EWidgetFinderQueryTermCategory CategoryKind : CategoryOrder)
		{
			const Private::FQueryTermCategory& Category = Catalog.Categories.FindChecked(CategoryKind);

			FQuerySyntaxCategory& OutCategory = Output.Categories.AddDefaulted_GetRef();
			OutCategory.Category = CategoryKind;
			OutCategory.Description = Category.Description.ToString();
			OutCategory.Terms.Reserve(Category.Terms.Num());

			for (const TUniquePtr<Private::FQueryCallableTerm>& TermPtr : Category.Terms)
			{
				const Private::FQueryCallableTerm& Term = *TermPtr;

				FQuerySyntaxTerm& OutTerm = OutCategory.Terms.AddDefaulted_GetRef();
				OutTerm.Name = Term.Name.ToString();
				OutTerm.Description = Term.Description.ToString();
				OutTerm.Signature = Term.Signature;

				OutTerm.Aliases.Reserve(Term.Aliases.Num());
				for (const FName& Alias : Term.Aliases)
				{
					OutTerm.Aliases.Add(Alias.ToString());
				}

				OutTerm.Params.Reserve(Term.Params.Num());
				for (const Private::FQueryParam& Param : Term.Params)
				{
					FQuerySyntaxParam& OutParam = OutTerm.Params.AddDefaulted_GetRef();
					OutParam.Name = Param.Name.ToString();
					OutParam.Type = Param.Type;
					OutParam.Description = Param.Description.ToString();
					OutParam.bOptional = Param.bOptional;
					OutParam.bVariadic = Param.bVariadic;
					OutParam.bAllowMatchAny = Param.bAllowMatchAny;
					OutParam.bAllowPartialMatch = Param.bAllowPartialMatch;
					if (const Private::FQueryParamRule* Rule = Private::FQueryParamRuleRegistry::Get().FindRule(Param.Rule))
					{
						OutParam.Rule = Rule->GetDocText().ToString();
					}

					OutTerm.bTakesSubQuery = OutTerm.bTakesSubQuery
						|| Param.Type == EWidgetFinderQueryParamType::Query
						|| Param.Type == EWidgetFinderQueryParamType::Path;
				}

				// The base pointer downcasts safely by Category, mirroring the parser.
				if (CategoryKind == EWidgetFinderQueryTermCategory::Aggregate)
				{
					const Private::FQueryAggregateTerm& Aggregate = static_cast<const Private::FQueryAggregateTerm&>(Term);
					OutTerm.Members.Reserve(Aggregate.Members.Num());
					for (const FName& Member : Aggregate.Members)
					{
						OutTerm.Members.Add(Member.ToString());
					}
				}
			}
		}
	}

	TSharedRef<SWidget> FWidgetFinderModule::CreatePanel()
	{
		// The panel is a view over the module-owned engine (the service type stays out of the public interface).
		Impl->EnsureQueryService();
		return SNew(Private::Widgets::SBrowserPanel, Impl->QueryService.ToSharedRef());
	}

	void FWidgetFinderModule::SetPanelSurfaceHandler(FOnSurfaceWidgetFinderPanel Handler)
	{
		PanelSurfaceHandler = MoveTemp(Handler);
	}

	void FWidgetFinderModule::OpenPanel()
	{
		if (!FSlateApplication::IsInitialized())
		{
			UE_LOGF(LogWidgetFinder, Warning, "Cannot open the browser: Slate is not initialized.");
			return;
		}

		// A host already presenting the panel, the editor's dock tab, surfaces its own, so this never adds a
		// rival. The tab manager focuses the existing tab or respawns it.
		if (PanelSurfaceHandler.IsBound())
		{
			PanelSurfaceHandler.Execute();
			return;
		}

		// A standalone window under -game, reusing any already open rather than stacking duplicates.
		if (const TSharedPtr<SWindow> ExistingWindow = PanelWindow.Pin())
		{
			ExistingWindow->BringToFront();
			FSlateApplication::Get().SetKeyboardFocus(ExistingWindow);
			return;
		}

		const TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(LOCTEXT("WindowTitle", "Widget Finder"))
			.ClientSize(FVector2f(1100.0f, 700.0f))
			[
				CreatePanel()
			];

		// The panel tags its own subtree; this covers the window chrome around it, which is ours too.
		Window->AddMetadata(MakeShared<FTagMetaData>(IgnoreWidgetTreeTag));

		PanelWindow = Window;
		FSlateApplication::Get().AddWindow(Window);
	}

	void FWidgetFinderModule::ShutdownModule()
	{
		// While Slate is still up, so the cache stops scanning and the highlighter drops its paint hook
		// before teardown rather than at static-destruction time.
		Impl->QueryService.Reset();

		// A host-owned panel is the host's to tear down; this window is ours.
		if (const TSharedPtr<SWindow> Window = PanelWindow.Pin())
		{
			Window->RequestDestroyWindow();
		}
		PanelWindow.Reset();
		PanelSurfaceHandler.Unbind();

		// Ours too, and its content calls back into this module.
		Private::Widgets::SDocumentation::Close();
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(UE::WidgetFinder::FWidgetFinderModule, WidgetFinder);
