// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CrashDiagnosticsToolset.h"
#include "CrashDiagnosticsToolsetTestColumns.h"
#include "CrashKnownIssuesProvider.h"
#include "TedsQueryNode.h"
#include "Columns/TedsCrashColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Features/IModularFeatures.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Editor::CrashDiagnostics::Toolset::Tests
{
	/** Returns every row that carries FEditorCrashGUIDColumn. */
	static TArray<UE::Editor::DataStorage::RowHandle> CollectAllCrashRows(
		UE::Editor::DataStorage::ICoreProvider& DataStorage)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Queries;

		TArray<RowHandle> Rows;
		TSharedRef<QueryStack::FQueryNode> QueryNode = MakeShared<QueryStack::FQueryNode>(DataStorage,
			Select()
			.ReadOnly<FEditorCrashGUIDColumn>()
			.Compile());

		DataStorage.RunQuery(QueryNode->GetQuery(), CreateDirectQueryCallbackBinding(
			[&Rows](IDirectQueryContext&, RowHandle Row, const FEditorCrashGUIDColumn&)
			{
				Rows.Add(Row);
			}));
		return Rows;
	}

	/**
	 * Adds FEditorCrashIsEnsureTag to every crash row that does not already have it.
	 * Records the prior state in FCrashDiagnosticsToolsetTestMaskColumn so unmasking can restore it.
	 * Calling this twice is safe; rows already carrying the mask column are skipped.
	 */
	void MaskExistingRealCrashes()
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::CrashDiagnostics;

		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage)
		{
			return;
		}

		for (const RowHandle Row : CollectAllCrashRows(*DataStorage))
		{
			if (DataStorage->HasColumns<FCrashDiagnosticsToolsetTestMaskColumn>(Row)
				|| DataStorage->HasColumns<FCrashDiagnosticsToolsetTestCreatedTag>(Row))
			{
				continue;
			}
			// GetRecentCrashes filters by ensure, so we use this to mask existing rows
			const bool bWasEnsure = DataStorage->HasColumns<FEditorCrashIsEnsureTag>(Row);
			DataStorage->AddColumn<FCrashDiagnosticsToolsetTestMaskColumn>(Row, { .bAddedEnsureTag = !bWasEnsure });
			if (!bWasEnsure)
			{
				DataStorage->AddColumn<FEditorCrashIsEnsureTag>(Row);
			}
		}
	}

	/**
	 * Adds a fake crash row that mirrors what FCrashDiagnosticsModule::AddCrashesToDataStorage would produce.
	 * The row is tagged with FCrashDiagnosticsToolsetTestCreatedTag so UnmaskExistingRealCrashes deletes it on teardown.
	 * The crash time is passed explicitly rather than read from Details, so callers can control it per test.
	 * Returns the crash GUID, or an empty string if the data storage feature is unavailable.
	 */
	FString AddFakeCrash(
		const FEditorCrashDetails& Details,
		bool bIsEnsure,
		FDateTime TimeOfCrash = FDateTime::UtcNow())
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::CrashDiagnostics;

		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage)
		{
			return FString();
		}

		const TableHandle CrashTable = DataStorage->FindTable(DataTableName);
		if (CrashTable == InvalidTableHandle)
		{
			return FString();
		}

		const RowHandle Row = DataStorage->AddRow(CrashTable);

		DataStorage->AddColumn<FCrashDiagnosticsToolsetTestCreatedTag>(Row);
		DataStorage->AddColumn<FEditorCrashGUIDColumn>(Row, { .CrashGUID = Details.CrashGUID });
		DataStorage->AddColumn<FEditorCrashTimeColumn>(Row, {
			.TimeOfCrash = TimeOfCrash,
			.TimeOfCrashString = FText::AsDateTime(TimeOfCrash)
		});
		DataStorage->AddColumn<FEditorCrashTypeColumn>(Row, { .CrashType = Details.CrashType });
		DataStorage->AddColumn<FEditorCrashEngineVersionColumn>(Row, { .EngineVersion = Details.EngineVersion });
		DataStorage->AddColumn<FEditorCrashUserActivityHintColumn>(Row, { .UserActivityHint = Details.UserActivityHint });
		DataStorage->AddColumn<FEditorCrashFileReportsColumn>(Row, { .LogFilePath = Details.CrashLogPath });

		if (!Details.ErrorMessage.IsEmpty())
		{
			DataStorage->AddColumn<FEditorCrashErrorMessageColumn>(Row, { .ErrorMessage = Details.ErrorMessage });
		}
		if (!Details.CallStack.IsEmpty())
		{
			DataStorage->AddColumn<FEditorCrashCallStackColumn>(Row, { .CallStack = Details.CallStack });
		}
		if (!Details.SourceContext.IsEmpty())
		{
			DataStorage->AddColumn<FEditorCrashSourceContextColumn>(Row, { .SourceContext = Details.SourceContext });
		}
		if (!Details.KnownIssues.IsEmpty())
		{
			DataStorage->AddColumn<FEditorCrashKnownIssuesColumn>(Row, { .Issues = Details.KnownIssues });
		}
		if (bIsEnsure)
		{
			DataStorage->AddColumn<FEditorCrashIsEnsureTag>(Row);
		}

		DataStorage->MapRow(MappingDomain, FMapKey(Details.CrashGUID), Row);
		return Details.CrashGUID;
	}

	/**
	 * Convenience overload for tests that do not care about the per-field crash data.
	 * Fills FEditorCrashDetails with stub values and a fresh GUID, then delegates to the primary AddFakeCrash.
	 * Returns the auto-generated crash GUID.
	 */
	FString AddFakeCrash(bool bIsEnsure, FDateTime TimeOfCrash = FDateTime::UtcNow(), FString LogFilePath = TEXT(""))
	{
		FEditorCrashDetails Details;
		Details.CrashGUID = FGuid::NewGuid().ToString();
		Details.ErrorMessage = TEXT("Fake error message");
		Details.CallStack = TEXT("Fake call stack");
		Details.CrashType = TEXT("Crash");
		Details.CrashLogPath = MoveTemp(LogFilePath);
		return AddFakeCrash(Details, bIsEnsure, TimeOfCrash);
	}

	/**
	 * Reverses MaskExistingRealCrashes. Deletes crash rows tagged with FCrashDiagnosticsToolsetTestCreatedTag (rows added by tests).
	 * Removes FEditorCrashIsEnsureTag from rows where this code added it, then removes the mask column itself.
	 *
	 * Calling this on clean state is a no-op. No tagged rows exist to delete and no mask columns exist to remove.
	 */
	void UnmaskExistingRealCrashes()
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::CrashDiagnostics;

		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage)
		{
			return;
		}

		const TArray<RowHandle> AllRows = CollectAllCrashRows(*DataStorage);
		for (const RowHandle Row : AllRows)
		{
			const FCrashDiagnosticsToolsetTestMaskColumn* MaskCol =
				DataStorage->GetColumn<FCrashDiagnosticsToolsetTestMaskColumn>(Row);
			if (DataStorage->HasColumns<FCrashDiagnosticsToolsetTestCreatedTag>(Row))
			{
				DataStorage->RemoveRow(Row);
			}
			else if (MaskCol)
			{
				if (MaskCol->bAddedEnsureTag)
				{
					DataStorage->RemoveColumn<FEditorCrashIsEnsureTag>(Row);
				}
				DataStorage->RemoveColumn<FCrashDiagnosticsToolsetTestMaskColumn>(Row);
			}
		}
	}

	/** Known issues provider which finds no issue and trusts only the URLs on example.com */
	class FTestKnownIssuesProvider final : public UE::Editor::CrashDiagnostics::ICrashKnownIssuesProvider
	{
	public:
		virtual void QueryKnownIssues(const UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle CrashRow, FOnQueryComplete OnComplete) override
		{
			OnComplete(TArray<FEditorCrashKnownIssue>());
		}

		virtual FName GetProviderName() const override
		{
			static const FName ProviderName("TestKnownIssuesProvider");
			return ProviderName;
		}

		virtual bool IsTrustedURL(const FString& URL) const override
		{
			return URL.StartsWith(TEXT("https://example.com/"));
		}
	};
}

BEGIN_DEFINE_SPEC(
	FCrashDiagnosticsToolsetSpec,
	TEXT("AIAssistant.Toolsets.CrashDiagnosticsToolset"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FCrashDiagnosticsToolsetSpec)

void FCrashDiagnosticsToolsetSpec::Define()
{
	using namespace UE::Editor::CrashDiagnostics::Toolset::Tests;
	using namespace UE::Editor::DataStorage;

	Describe(TEXT("GetRecentCrashes"), [this]()
	{
		BeforeEach([this]()
		{
			UnmaskExistingRealCrashes(); // Defensive unmask
			MaskExistingRealCrashes();
		});

		AfterEach([this]()
		{
			UnmaskExistingRealCrashes();
		});

		It(TEXT("returns an empty array when no crashes exist"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));
			const TArray<FEditorCrashSummary> Crashes = UCrashDiagnosticsToolset::GetRecentCrashes();
			TestEqual(TEXT("No crashes"), Crashes.Num(), 0);
		});

		It(TEXT("excludes ensure-tagged crashes"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			AddFakeCrash(/*bIsEnsure=*/ true);
			AddFakeCrash(/*bIsEnsure=*/ true);
			const FString NonEnsureGUID = AddFakeCrash(/*bIsEnsure=*/ false);

			const TArray<FEditorCrashSummary> Crashes = UCrashDiagnosticsToolset::GetRecentCrashes();
			TestEqual(TEXT("Number of crashes"), Crashes.Num(), 1);
			if (Crashes.Num() == 1)
			{
				TestEqual(TEXT("Non-ensure crash returned"), Crashes[0].CrashGUID, NonEnsureGUID);
			}
		});

		It(TEXT("returns crashes sorted most-recent-first"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			const FDateTime Now = FDateTime::UtcNow();
			// Insert out of order so we exercise the sort, not insertion order.
			const FString GuidOldest = AddFakeCrash(/*bIsEnsure=*/ false, Now - FTimespan::FromHours(2));
			const FString GuidNewest = AddFakeCrash(/*bIsEnsure=*/ false, Now);
			const FString GuidMiddle = AddFakeCrash(/*bIsEnsure=*/ false, Now - FTimespan::FromHours(1));

			const TArray<FEditorCrashSummary> Crashes = UCrashDiagnosticsToolset::GetRecentCrashes();
			TestEqual(TEXT("Number of crashes"), Crashes.Num(), 3);
			if (Crashes.Num() == 3)
			{
				TestEqual(TEXT("Newest first"), Crashes[0].CrashGUID, GuidNewest);
				TestEqual(TEXT("Middle second"), Crashes[1].CrashGUID, GuidMiddle);
				TestEqual(TEXT("Oldest last"), Crashes[2].CrashGUID, GuidOldest);
			}
		});

		It(TEXT("respects the NumberToRetrieve limit and returns the most recent"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			const FDateTime Now = FDateTime::UtcNow();
			const FString GuidOldest = AddFakeCrash(/*bIsEnsure=*/ false, Now - FTimespan::FromHours(2));
			const FString GuidNewest = AddFakeCrash(/*bIsEnsure=*/ false, Now);
			const FString GuidMiddle = AddFakeCrash(/*bIsEnsure=*/ false, Now - FTimespan::FromHours(1));

			// Limit is applied after the sort, so the two newest crashes should be returned.
			const TArray<FEditorCrashSummary> Crashes = UCrashDiagnosticsToolset::GetRecentCrashes(/*NumberToRetrieve=*/ 2);
			TestEqual(TEXT("Number of crashes"), Crashes.Num(), 2);
			if (Crashes.Num() == 2)
			{
				TestEqual(TEXT("Newest first"), Crashes[0].CrashGUID, GuidNewest);
				TestEqual(TEXT("Middle second"), Crashes[1].CrashGUID, GuidMiddle);
			}
		});

		It(TEXT("returns all crashes when NumberToRetrieve is non-positive"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			AddFakeCrash(/*bIsEnsure=*/ false);
			AddFakeCrash(/*bIsEnsure=*/ false);
			AddFakeCrash(/*bIsEnsure=*/ false);

			const TArray<FEditorCrashSummary> CrashesZero = UCrashDiagnosticsToolset::GetRecentCrashes(/*NumberToRetrieve=*/ 0);
			TestEqual(TEXT("Zero limit returns all"), CrashesZero.Num(), 3);

			const TArray<FEditorCrashSummary> CrashesNegative = UCrashDiagnosticsToolset::GetRecentCrashes(/*NumberToRetrieve=*/ -1);
			TestEqual(TEXT("Negative limit returns all"), CrashesNegative.Num(), 3);
		});

		It(TEXT("populates summary fields from columns"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			FEditorCrashDetails Input;
			Input.CrashGUID = FGuid::NewGuid().ToString();
			Input.ErrorMessage = TEXT("Test error message");
			Input.CallStack = TEXT("Test call stack");
			Input.CrashType = TEXT("Crash");
			Input.UserActivityHint = TEXT("Test activity");
			Input.SourceContext = TEXT("Test source context");
			Input.CrashLogPath = TEXT("C:/test/log.log");
			AddFakeCrash(Input, /*bIsEnsure=*/ false);

			const TArray<FEditorCrashSummary> Crashes = UCrashDiagnosticsToolset::GetRecentCrashes();
			TestEqual(TEXT("Number of crashes"), Crashes.Num(), 1);
			if (Crashes.Num() == 1)
			{
				const FEditorCrashSummary& Out = Crashes[0];
				TestEqual(TEXT("CrashGUID"), Out.CrashGUID, Input.CrashGUID);
				TestEqual(TEXT("ErrorMessage"), Out.ErrorMessage, Input.ErrorMessage);
				TestEqual(TEXT("CrashType"), Out.CrashType, Input.CrashType);
				TestTrue(TEXT("TimeOfCrash populated"), !Out.TimeOfCrash.IsEmpty());
			}
		});
	});

	Describe(TEXT("GetCrashDetails"), [this]()
	{
		BeforeEach([this]()
		{
			UnmaskExistingRealCrashes(); // Defensive unmask
			MaskExistingRealCrashes();
		});

		AfterEach([this]()
		{
			UnmaskExistingRealCrashes();
		});

		It(TEXT("returns empty for blank GUID"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			const TOptional<FEditorCrashDetails> Result = UCrashDiagnosticsToolset::GetCrashDetails(FString());
			TestFalse(TEXT("No crash details for blank GUID"), Result.IsSet());
		});

		It(TEXT("returns empty for unknown GUID"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			const TOptional<FEditorCrashDetails> Result = UCrashDiagnosticsToolset::GetCrashDetails(FGuid::NewGuid().ToString());
			TestFalse(TEXT("No crash details for unknown GUID"), Result.IsSet());
		});

		It(TEXT("returns crash details for valid GUID"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			FEditorCrashDetails Input;
			Input.CrashGUID = FGuid::NewGuid().ToString();
			Input.ErrorMessage = TEXT("Test error message");
			Input.CallStack = TEXT("Test call stack");
			Input.CrashType = TEXT("Crash");
			Input.EngineVersion = TEXT("5.8.0-12345678+++UE5+Main");
			Input.UserActivityHint = TEXT("Test activity");
			Input.SourceContext = TEXT("Test source context");
			Input.CrashLogPath = TEXT("C:/test/log.log");
			AddFakeCrash(Input, /*bIsEnsure=*/ false);

			const TOptional<FEditorCrashDetails> Result = UCrashDiagnosticsToolset::GetCrashDetails(Input.CrashGUID);
			TestTrue(TEXT("Crash details returned"), Result.IsSet());
			if (Result.IsSet())
			{
				const FEditorCrashDetails& Out = Result.GetValue();
				TestEqual(TEXT("CrashGUID"), Out.CrashGUID, Input.CrashGUID);
				TestEqual(TEXT("ErrorMessage"), Out.ErrorMessage, Input.ErrorMessage);
				TestEqual(TEXT("CallStack"), Out.CallStack, Input.CallStack);
				TestEqual(TEXT("CrashType"), Out.CrashType, Input.CrashType);
				TestEqual(TEXT("EngineVersion"), Out.EngineVersion, Input.EngineVersion);
				TestEqual(TEXT("UserActivityHint"), Out.UserActivityHint, Input.UserActivityHint);
				TestEqual(TEXT("SourceContext"), Out.SourceContext, Input.SourceContext);
				TestEqual(TEXT("CrashLogPath"), Out.CrashLogPath, Input.CrashLogPath);
				TestTrue(TEXT("TimeOfCrash populated"), !Out.TimeOfCrash.IsEmpty());
			}
		});

		It(TEXT("returns the trusted known issues of the registered providers"), [this]()
		{
			using UE::Editor::CrashDiagnostics::ICrashKnownIssuesProvider;

			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			FTestKnownIssuesProvider Provider;
			IModularFeatures::Get().RegisterModularFeature(ICrashKnownIssuesProvider::GetModularFeatureName(), &Provider);
			ON_SCOPE_EXIT
			{
				IModularFeatures::Get().UnregisterModularFeature(ICrashKnownIssuesProvider::GetModularFeatureName(), &Provider);
			};

			const FName ProviderName = Provider.GetProviderName();
			const TArray<FEditorCrashKnownIssue> ExpectedIssues = {
				{ .TypeDisplayName = INVTEXT("Test Issue"), .Title = TEXT("TEST-1"), .URL = TEXT("https://example.com/TEST-1"), .ProviderName = ProviderName },
				{ .TypeDisplayName = INVTEXT("Test Issue"), .Title = TEXT("TEST-2"), .URL = TEXT("https://example.com/TEST-2"), .ProviderName = ProviderName },
			};

			FEditorCrashDetails Input;
			Input.CrashGUID = FGuid::NewGuid().ToString();
			Input.CrashType = TEXT("Crash");
			Input.KnownIssues = ExpectedIssues;
			Input.KnownIssues.Add({ .Title = TEXT("TEST-3"), .URL = TEXT("https://example.org/TEST-3"), .ProviderName = ProviderName }); // Untrusted URL
			Input.KnownIssues.Add({ .Title = TEXT("TEST-4"), .URL = TEXT("https://example.com/TEST-4"), .ProviderName = TEXT("UnregisteredProvider") });
			AddFakeCrash(Input, /*bIsEnsure=*/ false);

			const TOptional<FEditorCrashDetails> Result = UCrashDiagnosticsToolset::GetCrashDetails(Input.CrashGUID);
			TestTrue(TEXT("Crash details returned"), Result.IsSet());
			if (Result.IsSet())
			{
				const TArray<FEditorCrashKnownIssue>& Issues = Result->KnownIssues;
				if (TestEqual(TEXT("KnownIssues count"), Issues.Num(), ExpectedIssues.Num()))
				{
					for (int32 Index = 0; Index < Issues.Num(); ++Index)
					{
						TestEqual(TEXT("KnownIssues type"), Issues[Index].TypeDisplayName.ToString(), ExpectedIssues[Index].TypeDisplayName.ToString());
						TestEqual(TEXT("KnownIssues title"), Issues[Index].Title, ExpectedIssues[Index].Title);
						TestEqual(TEXT("KnownIssues URL"), Issues[Index].URL, ExpectedIssues[Index].URL);
					}
				}
			}
		});

		It(TEXT("returns ensure details by GUID"), [this]()
		{
			TestNotNull(TEXT("Data storage available"), GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName));

			const FString EnsureGUID = AddFakeCrash(/*bIsEnsure=*/ true);

			const TOptional<FEditorCrashDetails> Out = UCrashDiagnosticsToolset::GetCrashDetails(EnsureGUID);
			TestTrue(TEXT("Ensure crash returned"), Out.IsSet());
			if (Out.IsSet())
			{
				TestEqual(TEXT("Ensure crash returned by GUID"), Out.GetValue().CrashGUID, EnsureGUID);
			}
		});
	});

}

#endif  // WITH_DEV_AUTOMATION_TESTS
