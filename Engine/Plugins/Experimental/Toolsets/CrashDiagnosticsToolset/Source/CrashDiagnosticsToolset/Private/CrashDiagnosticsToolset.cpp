// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CrashDiagnosticsToolset.h"
#include "CrashKnownIssuesProvider.h"
#include "TedsQueryNode.h"
#include "Columns/TedsCrashColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Kismet/KismetSystemLibrary.h"


namespace UE::Editor::CrashDiagnostics::Toolset
{
	FString FormatCrashTimeLocalAndUtc(const FDateTime& UtcTime)
	{
		return FString::Printf(TEXT("%s (UTC: %s)"),
			*FText::AsDateTime(UtcTime).ToString(),
			*FText::AsDateTime(UtcTime, EDateTimeStyle::Default, EDateTimeStyle::Default, FText::GetInvariantTimeZone()).ToString());
	}

	/**
	 * Builds an FEditorCrashSummary from a TEDS row.
	 * The Crash ID, Time of Crash, and Crash Type columns are always populated by the crash producer, so a row missing
	 * any of them (or with an empty Crash ID) is malformed.
	 */
	TOptional<FEditorCrashSummary> BuildCrashSummary(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle Row)
	{
		const FEditorCrashGUIDColumn* GUIDColumn = DataStorage.GetColumn<FEditorCrashGUIDColumn>(Row);
		const FEditorCrashTimeColumn* TimeColumn = DataStorage.GetColumn<FEditorCrashTimeColumn>(Row);
		const FEditorCrashTypeColumn* TypeColumn = DataStorage.GetColumn<FEditorCrashTypeColumn>(Row);
		const FEditorCrashErrorMessageColumn* ErrorMessageColumn = DataStorage.GetColumn<FEditorCrashErrorMessageColumn>(Row);

		if (!GUIDColumn || GUIDColumn->CrashGUID.IsEmpty() || !TimeColumn || !TypeColumn)
		{
			UKismetSystemLibrary::RaiseScriptError(
				TEXT("CrashDiagnostics: crash row is malformed (missing a required column) and was ignored."));
			return {};
		}

		FEditorCrashSummary Summary;
		Summary.CrashGUID = GUIDColumn->CrashGUID;
		Summary.TimeOfCrash = FormatCrashTimeLocalAndUtc(TimeColumn->TimeOfCrash);
		Summary.CrashType = TypeColumn->CrashType;
		if (ErrorMessageColumn)
		{
			Summary.ErrorMessage = ErrorMessageColumn->ErrorMessage;
		}
		return Summary;
	}

	/**
	 * Builds an FEditorCrashDetails by extending the crash's FEditorCrashSummary with the engine version,
	 * call stack, user activity, source context, log path, and known issues.
	 */
	TOptional<FEditorCrashDetails> BuildCrashDetails(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle Row)
	{
		TOptional<FEditorCrashSummary> Summary = BuildCrashSummary(DataStorage, Row);
		if (!Summary)
		{
			return {};
		}

		FEditorCrashDetails Details(MoveTemp(*Summary));
		if (const FEditorCrashEngineVersionColumn* Col = DataStorage.GetColumn<FEditorCrashEngineVersionColumn>(Row))
		{
			Details.EngineVersion = Col->EngineVersion;
		}
		if (const FEditorCrashCallStackColumn* Col = DataStorage.GetColumn<FEditorCrashCallStackColumn>(Row))
		{
			Details.CallStack = Col->CallStack;
		}
		if (const FEditorCrashUserActivityHintColumn* Col = DataStorage.GetColumn<FEditorCrashUserActivityHintColumn>(Row))
		{
			Details.UserActivityHint = Col->UserActivityHint;
		}
		if (const FEditorCrashSourceContextColumn* Col = DataStorage.GetColumn<FEditorCrashSourceContextColumn>(Row))
		{
			Details.SourceContext = Col->SourceContext;
		}
		if (const FEditorCrashFileReportsColumn* Col = DataStorage.GetColumn<FEditorCrashFileReportsColumn>(Row))
		{
			Details.CrashLogPath = Col->LogFilePath;
		}
		if (const FEditorCrashKnownIssuesColumn* Col = DataStorage.GetColumn<FEditorCrashKnownIssuesColumn>(Row))
		{
			Details.KnownIssues = Col->Issues.FilterByPredicate(&ICrashKnownIssuesProvider::IsTrustedIssue);
		}
		return Details;
	}
}

TArray<FEditorCrashSummary> UCrashDiagnosticsToolset::GetRecentCrashes(int32 NumberToRetrieve)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::CrashDiagnostics;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("CrashDiagnostics: the editor data storage feature is unavailable, so recent crashes cannot be queried."));
		return {};
	}
	TSharedRef<QueryStack::FQueryNode> QueryNode = MakeShared<QueryStack::FQueryNode>(*DataStorage,
		Select()
		.ReadOnly<
			FEditorCrashGUIDColumn,
			FEditorCrashTimeColumn
		>()
		.Where()
			.None<FEditorCrashIsEnsureTag>()  // Ensures are excluded - this tool is for crashes only
		.Compile());

	// Paired with tick count so identical timestamps still survive into the result, unlike a TMap key.
	TArray<TPair<int64, RowHandle>> CrashEntries;
	DataStorage->RunQuery(QueryNode->GetQuery(), CreateDirectQueryCallbackBinding(
		[&CrashEntries](IDirectQueryContext&, RowHandle Row, const FEditorCrashGUIDColumn&, const FEditorCrashTimeColumn& CrashTimeColumn)
		{
			CrashEntries.Emplace(CrashTimeColumn.TimeOfCrash.GetTicks(), Row);
		}));

	CrashEntries.StableSort([](const TPair<int64, RowHandle>& A, const TPair<int64, RowHandle>& B)
		{
			return A.Key > B.Key;
		});

	// A non-positive NumberToRetrieve means no limit, so keep every crash in that case.
	const int32 MaxToReturn = NumberToRetrieve > 0 ? NumberToRetrieve : CrashEntries.Num();

	TArray<FEditorCrashSummary> Summaries;
	Summaries.Reserve(FMath::Min(MaxToReturn, CrashEntries.Num()));
	for (const TPair<int64, RowHandle>& Entry : CrashEntries)
	{
		if (Summaries.Num() >= MaxToReturn)
		{
			break;
		}
		if (TOptional<FEditorCrashSummary> Summary = Toolset::BuildCrashSummary(*DataStorage, Entry.Value))
		{
			Summaries.Add(MoveTemp(Summary.GetValue()));
		}
	}
	return Summaries;
}

TOptional<FEditorCrashDetails> UCrashDiagnosticsToolset::GetCrashDetails(const FString& CrashGUID)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::CrashDiagnostics;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("CrashDiagnostics: the editor data storage feature is unavailable, so crash details cannot be looked up."));
		return {};
	}

	const RowHandle Row = DataStorage->LookupMappedRow(MappingDomain, FMapKey(CrashGUID));
	if (Row == InvalidRowHandle || !DataStorage->IsRowAssigned(Row))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("CrashDiagnostics: no crash found with GUID '%s'."), *CrashGUID));
		return {};
	}

	return Toolset::BuildCrashDetails(*DataStorage, Row);
}
