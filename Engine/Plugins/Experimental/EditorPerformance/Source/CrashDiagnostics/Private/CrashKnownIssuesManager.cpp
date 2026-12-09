// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CrashKnownIssuesManager.h"

#include "CrashDiagnosticsLog.h"
#include "CrashDiagnosticsModule.h"
#include "CrashKnownIssuesProvider.h"
#include "EditorPerformanceNames.h"
#include "JsonObjectConverter.h"
#include "PublicIssueGatewayProvider.h"
#include "TedsEditorCrashDataStorageFactory.h"
#include "Algo/AnyOf.h"
#include "Columns/TedsCrashColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Features/IModularFeatures.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/NamePermissionList.h"
#include "Misc/Paths.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "CrashKnownIssues"

namespace UE::Editor::CrashDiagnostics::Private
{
	/** Name of the file in each crash folder which holds the known issues found by each provider */
	static constexpr const TCHAR* KnownIssuesFileName = TEXT("KnownIssues.json");

	/**
	 * Show the notification for the result of a known issues query.
	 * NewTrustedIssues must hold only the trusted issues found by the query, or no value if the query failed.
	 */
	static void ShowKnownIssuesNotification(ECrashKnownIssuesQueryTrigger QueryTrigger, const TOptional<TArray<FEditorCrashKnownIssue>>& NewTrustedIssues)
	{
		// The notification can point to Editor Diagnostics > Crashes, so it shows only where the tab permission list allows the Editor Diagnostics tab
		if (!FGlobalTabmanager::Get()->GetTabPermissionList()->PassesFilter(UE::Editor::EditorPerformance::EditorDiagnosticsTabName))
		{
			return;
		}

		const bool bFound = NewTrustedIssues.IsSet() && !NewTrustedIssues->IsEmpty();

		// For a Startup query, only a found issue shows a notification
		if (QueryTrigger == ECrashKnownIssuesQueryTrigger::Startup && !bFound)
		{
			return;
		}

		FNotificationInfo Info(FText::GetEmpty());
		if (!NewTrustedIssues.IsSet())
		{
			Info.Text = LOCTEXT("KnownIssueQueryFailedNotification", "Known Issue Search Failed");
		}
		else if (!bFound)
		{
			Info.Text = LOCTEXT("KnownIssueNotFoundNotification", "No Known Issue Found");
		}
		else
		{
			const TArray<FEditorCrashKnownIssue>& TrustedIssues = NewTrustedIssues.GetValue();
			Info.Text = QueryTrigger == ECrashKnownIssuesQueryTrigger::Startup
				? LOCTEXT("KnownIssueFoundAfterCrashNotification", "Unreal Editor Crashed")
				: LOCTEXT("KnownIssueFoundNotification", "Known Issue Found");
			Info.HyperlinkText = FText::Format(LOCTEXT("KnownIssueLinkText", "{0} {1}"),
				TrustedIssues[0].TypeDisplayName,
				FText::FromString(TrustedIssues[0].Title));
			Info.Hyperlink = FSimpleDelegate::CreateLambda([Issue = TrustedIssues[0]]()
			{
				FCrashKnownIssuesManager::LaunchTrustedIssueURL(Issue);
			});
			const FText LinkSubText = TrustedIssues.Num() > 1
				? LOCTEXT("KnownIssuesSubText", "See the link below for details. More links are in Editor Diagnostics > Crashes.")
				: LOCTEXT("KnownIssueSubText", "See the link below for details.");
			Info.SubText = QueryTrigger == ECrashKnownIssuesQueryTrigger::Startup
				? FText::Format(LOCTEXT("KnownIssueAfterCrashSubText", "The crash of your last session is a known issue. {0}"), LinkSubText)
				: LinkSubText;
			Info.ExpireDuration = 15.0f;
		}

		// The button needs the notification, which exists only after AddNotification
		const TSharedRef<TWeakPtr<SNotificationItem>> Notification = MakeShared<TWeakPtr<SNotificationItem>>();
		Info.ButtonDetails.Add(FNotificationButtonInfo(
			LOCTEXT("KnownIssueDismissButton", "Dismiss"),
			/*ToolTip=*/ FText(),
			FSimpleDelegate::CreateLambda([Notification]()
			{
				if (const TSharedPtr<SNotificationItem> PinnedNotification = Notification->Pin())
				{
					PinnedNotification->SetExpireDuration(0.0f);
					PinnedNotification->SetFadeOutDuration(0.5f);
					PinnedNotification->ExpireAndFadeout();
				}
			}),
			SNotificationItem::CS_None));
		*Notification = FSlateNotificationManager::Get().AddNotification(Info);
	}

	static FEditorCrashKnownIssuesColumn& GetOrAddKnownIssuesColumn(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle Row)
	{
		if (!DataStorage.HasColumns<FEditorCrashKnownIssuesColumn>(Row))
		{
			DataStorage.AddColumn(Row, FEditorCrashKnownIssuesColumn());
		}
		return *DataStorage.GetColumn<FEditorCrashKnownIssuesColumn>(Row);
	}

	/** Add FEditorCrashKnownIssuesFoundTag to the given row if its FEditorCrashKnownIssuesColumn holds a trusted issue, and remove the tag otherwise */
	static void UpdateKnownIssuesFoundTag(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle Row)
	{
		const FEditorCrashKnownIssuesColumn* KnownIssuesColumn = DataStorage.GetColumn<FEditorCrashKnownIssuesColumn>(Row);
		if (KnownIssuesColumn && Algo::AnyOf(KnownIssuesColumn->Issues, &ICrashKnownIssuesProvider::IsTrustedIssue))
		{
			DataStorage.AddColumn<FEditorCrashKnownIssuesFoundTag>(Row);
		}
		else
		{
			DataStorage.RemoveColumn<FEditorCrashKnownIssuesFoundTag>(Row);
		}
	}

	/** Sort the given issues by the priority of their provider, higher first, then by provider name, and keep the order of the issues of each provider */
	static void SortKnownIssues(TArray<FEditorCrashKnownIssue>& Issues)
	{
		Issues.StableSort([](const FEditorCrashKnownIssue& A, const FEditorCrashKnownIssue& B)
		{
			const ICrashKnownIssuesProvider* ProviderA = ICrashKnownIssuesProvider::FindProvider(A.ProviderName);
			const ICrashKnownIssuesProvider* ProviderB = ICrashKnownIssuesProvider::FindProvider(B.ProviderName);
			// The issues of an unregistered provider are hidden, so they go last
			const int32 PriorityA = ProviderA ? ProviderA->GetPriority() : MIN_int32;
			const int32 PriorityB = ProviderB ? ProviderB->GetPriority() : MIN_int32;
			if (PriorityA != PriorityB)
			{
				return PriorityA > PriorityB;
			}
			// The name IDs compared by FName::FastLess change between editor launches, so we compare the name text
			return A.ProviderName.LexicalLess(B.ProviderName);
		});
	}

	static void SaveKnownIssues(const FString& KnownIssuesFilePath, const FEditorCrashKnownIssuesColumn& KnownIssuesColumn)
	{
		FString KnownIssuesContent;
		if (FJsonObjectConverter::UStructToFormattedJsonObjectString<TCHAR, TPrettyJsonPrintPolicy>(
			FEditorCrashKnownIssuesColumn::StaticStruct(),
			&KnownIssuesColumn,
			KnownIssuesContent,
			/*CheckFlags=*/ 0,
			/*SkipFlags=*/ CPF_Transient,
			/*Indent=*/ 0,
			/*ExportCb=*/ nullptr,
			EJsonObjectConversionFlags::WriteTextAsComplexString | EJsonObjectConversionFlags::SkipStandardizeCase))
		{
			// The file is small, so it is written on the game thread
			if (!FFileHelper::SaveStringToFile(KnownIssuesContent, *KnownIssuesFilePath))
			{
				UE_LOGF(LogCrashDiagnostics, Warning, "Failed to save the known issues of a crash to %ls", *KnownIssuesFilePath);
			}
		}
	}
}


namespace UE::Editor::CrashDiagnostics
{

/** State of one known issues query, shared by the callbacks of every provider */
struct FCrashKnownIssuesManager::FKnownIssuesQuery
{
	FString CrashGUID;
	FString KnownIssuesFilePath;
	ECrashKnownIssuesQueryTrigger QueryTrigger;
	/** Number of providers which have not returned their result yet */
	int32 PendingProviderCount = 0;
	/** Result of each provider by provider name, or no value if the query of the provider failed */
	TMap<FName, TOptional<TArray<FEditorCrashKnownIssue>>> ProviderResults;
};

ICrashKnownIssuesProvider* ICrashKnownIssuesProvider::FindProvider(FName ProviderName)
{
	for (ICrashKnownIssuesProvider* Provider : IModularFeatures::Get().GetModularFeatureImplementations<ICrashKnownIssuesProvider>(GetModularFeatureName()))
	{
		if (Provider->GetProviderName() == ProviderName)
		{
			return Provider;
		}
	}
	return nullptr;
}

bool ICrashKnownIssuesProvider::IsTrustedIssue(const FEditorCrashKnownIssue& Issue)
{
	const ICrashKnownIssuesProvider* Provider = FindProvider(Issue.ProviderName);
	return Provider && Provider->IsTrustedURL(Issue.URL);
}

FCrashKnownIssuesManager::FCrashKnownIssuesManager()
	: PublicIssueGatewayProvider(MakeUnique<FPublicIssueGatewayProvider>())
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	ModularFeatures.RegisterModularFeature(ICrashKnownIssuesProvider::GetModularFeatureName(), PublicIssueGatewayProvider.Get());
	ModularFeatures.OnModularFeatureRegistered().AddRaw(this, &FCrashKnownIssuesManager::OnModularFeatureChanged);
	ModularFeatures.OnModularFeatureUnregistered().AddRaw(this, &FCrashKnownIssuesManager::OnModularFeatureChanged);
}

FCrashKnownIssuesManager::~FCrashKnownIssuesManager()
{
	IModularFeatures& ModularFeatures = IModularFeatures::Get();
	ModularFeatures.OnModularFeatureRegistered().RemoveAll(this);
	ModularFeatures.OnModularFeatureUnregistered().RemoveAll(this);
	ModularFeatures.UnregisterModularFeature(ICrashKnownIssuesProvider::GetModularFeatureName(), PublicIssueGatewayProvider.Get());
}

bool FCrashKnownIssuesManager::IsKnownIssuesFile(const FString& FilePath)
{
	return FPaths::GetCleanFilename(FilePath) == Private::KnownIssuesFileName;
}

void FCrashKnownIssuesManager::LaunchTrustedIssueURL(const FEditorCrashKnownIssue& Issue)
{
	if (ICrashKnownIssuesProvider::IsTrustedIssue(Issue))
	{
		FPlatformProcess::LaunchURL(*Issue.URL, nullptr, nullptr);
	}
}

void FCrashKnownIssuesManager::LoadSavedKnownIssues(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow)
{
	const FEditorCrashFileReportsColumn* FileReportsColumn = DataStorage.GetColumn<FEditorCrashFileReportsColumn>(CrashRow);
	if (!FileReportsColumn)
	{
		return;
	}

	// The file is small and exists only after a query for the crash, so it is read on the game thread
	const FString KnownIssuesFilePath = FileReportsColumn->GetCrashReportFolder() / Private::KnownIssuesFileName;
	FString KnownIssuesContent;
	FEditorCrashKnownIssuesColumn SavedKnownIssues;
	if (FFileHelper::LoadFileToString(KnownIssuesContent, *KnownIssuesFilePath)
		&& FJsonObjectConverter::JsonObjectStringToUStruct(KnownIssuesContent, &SavedKnownIssues))
	{
		// The provider priorities can change after the save
		Private::SortKnownIssues(SavedKnownIssues.Issues);
		Private::GetOrAddKnownIssuesColumn(DataStorage, CrashRow).Issues = MoveTemp(SavedKnownIssues.Issues);
		Private::UpdateKnownIssuesFoundTag(DataStorage, CrashRow);
	}
}

bool FCrashKnownIssuesManager::CanQueryKnownIssues(const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow) const
{
	// The query result is saved in the crash folder from FEditorCrashFileReportsColumn, so we need the column to locate it
	return IModularFeatures::Get().IsModularFeatureAvailable(ICrashKnownIssuesProvider::GetModularFeatureName())
		&& DataStorage.HasColumns<FEditorCrashGUIDColumn, FEditorCrashFileReportsColumn>(CrashRow)
		&& !DataStorage.HasColumns<FEditorCrashKnownIssuesPendingTag>(CrashRow)
		&& !DataStorage.HasColumns<FEditorCrashIsEnsureTag>(CrashRow)
		&& !DataStorage.HasColumns<FEditorCrashIsStallTag>(CrashRow);
}

void FCrashKnownIssuesManager::QueryKnownIssues(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow, ECrashKnownIssuesQueryTrigger QueryTrigger)
{
	if (!CanQueryKnownIssues(DataStorage, CrashRow))
	{
		return;
	}

	const TArray<ICrashKnownIssuesProvider*> Providers = IModularFeatures::Get().GetModularFeatureImplementations<ICrashKnownIssuesProvider>(ICrashKnownIssuesProvider::GetModularFeatureName());
	// A provider can return its result before its QueryKnownIssues returns, so every provider is counted before the first query
	const TSharedRef<FKnownIssuesQuery> Query = MakeShared<FKnownIssuesQuery>(FKnownIssuesQuery {
		.CrashGUID = DataStorage.GetColumn<FEditorCrashGUIDColumn>(CrashRow)->CrashGUID,
		.KnownIssuesFilePath = DataStorage.GetColumn<FEditorCrashFileReportsColumn>(CrashRow)->GetCrashReportFolder() / Private::KnownIssuesFileName,
		.QueryTrigger = QueryTrigger,
		.PendingProviderCount = Providers.Num()
	});

	// The table creates the known issues cell only for a row with FEditorCrashKnownIssuesColumn, so we need the column to show the throbber
	Private::GetOrAddKnownIssuesColumn(DataStorage, CrashRow);
	DataStorage.AddColumn<FEditorCrashKnownIssuesPendingTag>(CrashRow);
	KnownIssuesChanged.Broadcast(CrashRow);

	for (ICrashKnownIssuesProvider* Provider : Providers)
	{
		Provider->QueryKnownIssues(DataStorage, CrashRow,
			[Query, ProviderName = Provider->GetProviderName()](TOptional<TArray<FEditorCrashKnownIssue>>&& NewIssues)
			{
				Query->ProviderResults.Add(ProviderName, MoveTemp(NewIssues));
				--Query->PendingProviderCount;
				if (Query->PendingProviderCount > 0)
				{
					return;
				}
				if (FCrashDiagnosticsModule* Module = FCrashDiagnosticsModule::Get())
				{
					Module->GetKnownIssuesManager().OnQueryComplete(*Query);
				}
			});
	}
}

void FCrashKnownIssuesManager::OnModularFeatureChanged(const FName& Type, IModularFeature* ModularFeature)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (Type != ICrashKnownIssuesProvider::GetModularFeatureName())
	{
		return;
	}

	// The data storage and its factory are gone when a provider unregisters during the editor shutdown
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const UTedsEditorCrashDataStorageFactory* Factory = DataStorage ? DataStorage->FindFactory<UTedsEditorCrashDataStorageFactory>() : nullptr;
	if (!Factory)
	{
		return;
	}

	// Rows must not change while the query which found them runs, so the query only collects them
	TArray<RowHandle> Rows;
	DataStorage->RunQuery(Factory->GetKnownIssuesQueryHandle(), CreateDirectQueryCallbackBinding(
		[&Rows](IDirectQueryContext&, RowHandle Row, const FEditorCrashKnownIssuesColumn&)
		{
			Rows.Add(Row);
		}));

	for (const RowHandle Row : Rows)
	{
		Private::SortKnownIssues(DataStorage->GetColumn<FEditorCrashKnownIssuesColumn>(Row)->Issues);
		Private::UpdateKnownIssuesFoundTag(*DataStorage, Row);
	}
	KnownIssuesProvidersChanged.Broadcast();
}

void FCrashKnownIssuesManager::OnQueryComplete(const FKnownIssuesQuery& Query)
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const RowHandle Row = DataStorage ? DataStorage->LookupMappedRow(MappingDomain, FMapKey(Query.CrashGUID)) : InvalidRowHandle;
	if (!DataStorage || !DataStorage->IsRowAvailable(Row))
	{
		return;
	}

	DataStorage->RemoveColumn<FEditorCrashKnownIssuesPendingTag>(Row);

	FEditorCrashKnownIssuesColumn& KnownIssuesColumn = Private::GetOrAddKnownIssuesColumn(*DataStorage, Row);
	TArray<FEditorCrashKnownIssue> NewTrustedIssues;
	bool bHasSucceededQuery = false;
	bool bHasFailedQuery = false;
	for (const TPair<FName, TOptional<TArray<FEditorCrashKnownIssue>>>& ProviderResult : Query.ProviderResults)
	{
		const FName ProviderName = ProviderResult.Key;

		// The result of a provider which was unregistered during the query is dropped
		if (!ICrashKnownIssuesProvider::FindProvider(ProviderName))
		{
			continue;
		}

		// A failed query keeps the saved issues of its provider
		if (!ProviderResult.Value.IsSet())
		{
			bHasFailedQuery = true;
			continue;
		}

		// The query result is newer than the saved issues of the provider, so it replaces them
		const TArray<FEditorCrashKnownIssue> ProviderTrustedIssues = ProviderResult.Value->FilterByPredicate([ProviderName](const FEditorCrashKnownIssue& Issue)
		{
			return Issue.ProviderName == ProviderName && ICrashKnownIssuesProvider::IsTrustedIssue(Issue);
		});
		KnownIssuesColumn.Issues.RemoveAll([ProviderName](const FEditorCrashKnownIssue& Issue)
		{
			return Issue.ProviderName == ProviderName;
		});
		KnownIssuesColumn.Issues.Append(ProviderTrustedIssues);
		NewTrustedIssues.Append(ProviderTrustedIssues);
		bHasSucceededQuery = true;
	}

	Private::SortKnownIssues(NewTrustedIssues);
	if (bHasSucceededQuery)
	{
		Private::SortKnownIssues(KnownIssuesColumn.Issues);
		Private::SaveKnownIssues(Query.KnownIssuesFilePath, KnownIssuesColumn);
		Private::UpdateKnownIssuesFoundTag(*DataStorage, Row);
	}

	// A failed query can hide an issue, so the notification says that no issue is found only if every query succeeded
	TOptional<TArray<FEditorCrashKnownIssue>> NotifiedIssues;
	if (!NewTrustedIssues.IsEmpty() || !bHasFailedQuery)
	{
		NotifiedIssues = MoveTemp(NewTrustedIssues);
	}
	Private::ShowKnownIssuesNotification(Query.QueryTrigger, NotifiedIssues);
	KnownIssuesChanged.Broadcast(Row);
}

}

#undef LOCTEXT_NAMESPACE
