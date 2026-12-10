// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS
#include "DataStorage/CommonTypes.h"
#include "DataStorage/Features.h"
#include "DataStorage/Queries/Conditions.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryCapabilities.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/AutomationTest.h"

namespace UE::Editor::DataStorage::Queries::Tests
{
	BEGIN_DEFINE_SPEC(QueryIntegrationTestFixture, "Editor.DataStorage.QueryIntegration",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		ICoreProvider* TedsInterface = nullptr;

		// Unique names prevent collisions with other test fixtures in the same session.
		const FName TableAName = "TestTable_QueryIntegration_A";
		const FName TableBName = "TestTable_QueryIntegration_B";

		// A branching hierarchy used to exercise the four ETableScope cases, including
		// sibling/cousin exclusion. Shape:
		//   ScopeRoot
		//   ├── ScopeParent
		//   │   ├── ScopeTarget      (the table the scope tests anchor on)
		//   │   │   └── ScopeChild
		//   │   └── ScopeSibling     (cousin of ScopeTarget, via ScopeParent)
		//   └── ScopeUncle           (cousin branch, via ScopeRoot)
		const FName ScopeRootName = "TestTable_QueryIntegration_ScopeRoot";
		const FName ScopeParentName = "TestTable_QueryIntegration_ScopeParent";
		const FName ScopeTargetName = "TestTable_QueryIntegration_ScopeTarget";
		const FName ScopeChildName = "TestTable_QueryIntegration_ScopeChild";
		const FName ScopeSiblingName = "TestTable_QueryIntegration_ScopeSibling";
		const FName ScopeUncleName = "TestTable_QueryIntegration_ScopeUncle";
		// Tables and archetypes are never destroyed, so tests that need a genuinely new one suffix their names with
		// this counter to stay meaningful when the spec runs more than once. Static so it survives the fixture being
		// torn down and recreated.
		static inline int32 UniqueNameCounter = 0;

		TableHandle TableA = InvalidTableHandle;
		TableHandle TableB = InvalidTableHandle;

		TableHandle ScopeRoot = InvalidTableHandle;
		TableHandle ScopeParent = InvalidTableHandle;
		TableHandle ScopeTarget = InvalidTableHandle;
		TableHandle ScopeChild = InvalidTableHandle;
		TableHandle ScopeSibling = InvalidTableHandle;
		TableHandle ScopeUncle = InvalidTableHandle;

		TArray<RowHandle> Rows;
		TArray<QueryHandle> RegisteredQueries;

		// RegisterTable is not idempotent; FindTable first to avoid re-registering.
		template<TColumnType... ColumnTypes>
		TableHandle FindOrRegisterTable(const FName& Name)
		{
			TableHandle Handle = TedsInterface->FindTable(Name);
			if (Handle == InvalidTableHandle)
			{
				Handle = TedsInterface->RegisterTable<ColumnTypes...>(Name);
			}
			return Handle;
		}

		// Registers a derivative table whose source is set to SourceTable in the table manager.
		template<TColumnType... ColumnTypes>
		TableHandle FindOrRegisterDerivativeTable(const FName& Name, TableHandle SourceTable)
		{
			TableHandle Handle = TedsInterface->FindTable(Name);
			if (Handle == InvalidTableHandle)
			{
				Handle = TedsInterface->RegisterTable<ColumnTypes...>(
					Name, FTableRegistrationOptions{ .SourceTable = SourceTable });
			}
			return Handle;
		}

		RowHandle AddTrackedRow(TableHandle Table)
		{
			RowHandle Row = TedsInterface->AddRow(Table);
			Rows.Add(Row);
			return Row;
		}

		QueryHandle RegisterTrackedQuery(FQueryDescription&& Query)
		{
			QueryHandle Handle = TedsInterface->RegisterQuery(MoveTemp(Query));
			if (Handle != InvalidQueryHandle)
			{
				RegisteredQueries.Add(Handle);
			}
			return Handle;
		}

		TSet<RowHandle> RunAndCollect(QueryHandle Handle)
		{
			TSet<RowHandle> Result;
			TedsInterface->RunQuery(Handle, ERunQueryFlags::Default,
				[&Result](TQueryContext<CurrentBatchInfo> Context)
				{
					Context.ForEachRow([&Result](RowHandle Row)
					{
						Result.Add(Row);
					});
				});
			return Result;
		}

		struct FScopeHierarchyRows
		{
			RowHandle Root;
			RowHandle Parent;
			RowHandle Target;
			RowHandle Child;
			RowHandle Sibling;
			RowHandle Uncle;
		};

		// Adds one tracked row to every table in the scope-test hierarchy.
		FScopeHierarchyRows AddScopeHierarchyRows()
		{
			FScopeHierarchyRows Row;
			Row.Root = AddTrackedRow(ScopeRoot);
			Row.Parent = AddTrackedRow(ScopeParent);
			Row.Target = AddTrackedRow(ScopeTarget);
			Row.Child = AddTrackedRow(ScopeChild);
			Row.Sibling = AddTrackedRow(ScopeSibling);
			Row.Uncle = AddTrackedRow(ScopeUncle);
			return Row;
		}

	END_DEFINE_SPEC(QueryIntegrationTestFixture)

	void QueryIntegrationTestFixture::Define()
	{
		BeforeEach([this]()
		{
			TedsInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			TestTrue("TEDS interface must be available", TedsInterface != nullptr);

			// TableA has columns A and B; TableB has columns A and C. Both share A so
			// tests can verify From() selects by table, not merely by column presence.
			TableA = FindOrRegisterTable<FTestColumnA, FTestColumnB>(TableAName);
			TableB = FindOrRegisterTable<FTestColumnA, FTestColumnC>(TableBName);

			// Register the scope-test hierarchy top-down (a source table must exist before its
			// derivatives). Columns are irrelevant to scope matching (which is by table tag), so
			// every table carries FTestColumnA. ScopeChild additionally carries FTestColumnB, which
			// lets a Where() column filter be tested against a scoped, multi-table result set.
			ScopeRoot = FindOrRegisterTable<FTestColumnA>(ScopeRootName);
			ScopeParent = FindOrRegisterDerivativeTable<FTestColumnA>(ScopeParentName, ScopeRoot);
			ScopeUncle = FindOrRegisterDerivativeTable<FTestColumnA>(ScopeUncleName, ScopeRoot);
			ScopeTarget = FindOrRegisterDerivativeTable<FTestColumnA>(ScopeTargetName, ScopeParent);
			ScopeSibling = FindOrRegisterDerivativeTable<FTestColumnA>(ScopeSiblingName, ScopeParent);
			ScopeChild = FindOrRegisterDerivativeTable<FTestColumnA, FTestColumnB>(ScopeChildName, ScopeTarget);
		});

		AfterEach([this]()
		{
			for (RowHandle Row : Rows)
			{
				TedsInterface->RemoveRow(Row);
			}
			Rows.Empty();

			for (QueryHandle Handle : RegisteredQueries)
			{
				TedsInterface->UnregisterQuery(Handle);
			}
			RegisteredQueries.Empty();

			TedsInterface = nullptr;
		});

		Describe("From", [this]
		{
			It("SingleFrom_FiltersToNamedTable",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// A single From() clause must restrict results to rows in that table only.
				RowHandle RowA = AddTrackedRow(TableA);
				RowHandle RowB = AddTrackedRow(TableB);

				FQueryDescription Query = Select().From(TableAName).Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Row in the named table is returned", Result.Contains(RowA));
				TestFalse("Row in a different table is excluded", Result.Contains(RowB));
			});

			It("MultipleFrom_ORSemantics",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Multiple From() clauses are OR'd: rows from any named table match.
				RowHandle RowA = AddTrackedRow(TableA);
				RowHandle RowB = AddTrackedRow(TableB);

				FQueryDescription Query = Select()
					.From(TableAName)
					.From(TableBName)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Row from first named table is returned", Result.Contains(RowA));
				TestTrue("Row from second named table is returned", Result.Contains(RowB));
			});

			It("SelfOnly_MatchesTargetTableOnly",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Spec: SelfOnly matches only the named table itself — no ancestors, no
				// descendants, and no sibling/cousin branches.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeTargetName, FQueryDescription::ETableScope::SelfOnly)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Target row is returned", Result.Contains(Row.Target));
				TestFalse("Parent (ancestor) row is excluded", Result.Contains(Row.Parent));
				TestFalse("Root (ancestor) row is excluded", Result.Contains(Row.Root));
				TestFalse("Child (descendant) row is excluded", Result.Contains(Row.Child));
				TestFalse("Sibling row is excluded", Result.Contains(Row.Sibling));
				TestFalse("Uncle row is excluded", Result.Contains(Row.Uncle));
			});

			It("IncludeSources_MatchesTargetAndAncestorsOnly",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Spec: IncludeSources matches the target plus every table it derives from
				// (its ancestor spine), and excludes descendants and sibling/cousin branches.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeTargetName, FQueryDescription::ETableScope::IncludeSources)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Target row is returned", Result.Contains(Row.Target));
				TestTrue("Parent (ancestor) row is returned", Result.Contains(Row.Parent));
				TestTrue("Root (ancestor) row is returned", Result.Contains(Row.Root));
				TestFalse("Child (descendant) row is excluded", Result.Contains(Row.Child));
				TestFalse("Sibling (cousin via parent) row is excluded", Result.Contains(Row.Sibling));
				TestFalse("Uncle (cousin via root) row is excluded", Result.Contains(Row.Uncle));
			});

			It("IncludeDerivatives_MatchesTargetAndDescendantsOnly",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Spec: IncludeDerivatives matches the target plus every table derived from it
				// (all descendants), and excludes ancestors and sibling/cousin branches.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeTargetName, FQueryDescription::ETableScope::IncludeDerivatives)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Target row is returned", Result.Contains(Row.Target));
				TestTrue("Child (descendant) row is returned", Result.Contains(Row.Child));
				TestFalse("Parent (ancestor) row is excluded", Result.Contains(Row.Parent));
				TestFalse("Root (ancestor) row is excluded", Result.Contains(Row.Root));
				TestFalse("Sibling row is excluded", Result.Contains(Row.Sibling));
				TestFalse("Uncle row is excluded", Result.Contains(Row.Uncle));
			});

			It("IncludeDerivatives_FromAncestorSpansAllBranches",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Spec: IncludeDerivatives from a higher table matches every descendant across all
				// branches beneath it, but not that table's own ancestors or cousins.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeParentName, FQueryDescription::ETableScope::IncludeDerivatives)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Parent (self) row is returned", Result.Contains(Row.Parent));
				TestTrue("Target (descendant) row is returned", Result.Contains(Row.Target));
				TestTrue("Child (deeper descendant) row is returned", Result.Contains(Row.Child));
				TestTrue("Sibling (descendant on the other branch) row is returned", Result.Contains(Row.Sibling));
				TestFalse("Root (ancestor) row is excluded", Result.Contains(Row.Root));
				TestFalse("Uncle (cousin via root) row is excluded", Result.Contains(Row.Uncle));
			});

			It("IncludeLineage_MatchesFullLineageExcludingCousins",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Spec: IncludeLineage matches the full vertical line through the
				// target — all ancestors and all descendants — while still excluding sibling and
				// cousin branches off the ancestors.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeTargetName, FQueryDescription::ETableScope::IncludeLineage)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Root (ancestor) row is returned", Result.Contains(Row.Root));
				TestTrue("Parent (ancestor) row is returned", Result.Contains(Row.Parent));
				TestTrue("Target row is returned", Result.Contains(Row.Target));
				TestTrue("Child (descendant) row is returned", Result.Contains(Row.Child));
				TestFalse("Sibling (cousin via parent) row is excluded", Result.Contains(Row.Sibling));
				TestFalse("Uncle (cousin via root) row is excluded", Result.Contains(Row.Uncle));
			});

			It("IncludeLineage_FromRoot_MatchesEntireTree",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// A root table has no sources, so the upward walk contributes nothing and IncludeLineage
				// degenerates to IncludeDerivatives: the whole tree matches, cousins included.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeRootName, FQueryDescription::ETableScope::IncludeLineage)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Root (self) row is returned", Result.Contains(Row.Root));
				TestTrue("Parent row is returned", Result.Contains(Row.Parent));
				TestTrue("Uncle row is returned", Result.Contains(Row.Uncle));
				TestTrue("Target row is returned", Result.Contains(Row.Target));
				TestTrue("Sibling row is returned", Result.Contains(Row.Sibling));
				TestTrue("Child (deepest descendant) row is returned", Result.Contains(Row.Child));
			});

			It("IncludeDerivatives_FromRoot_MatchesEntireTree",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Implementation: a table's DerivativeTag is inherited by every descendant through
				// composition copy at registration, so IncludeDerivatives from the root must reach
				// even the deepest node (ScopeChild, three levels down).
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeRootName, FQueryDescription::ETableScope::IncludeDerivatives)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Root (self) row is returned", Result.Contains(Row.Root));
				TestTrue("Parent row is returned", Result.Contains(Row.Parent));
				TestTrue("Uncle row is returned", Result.Contains(Row.Uncle));
				TestTrue("Target row is returned", Result.Contains(Row.Target));
				TestTrue("Sibling row is returned", Result.Contains(Row.Sibling));
				TestTrue("Child (deepest descendant) row is returned", Result.Contains(Row.Child));
			});

			It("IncludeDerivatives_DerivativeRegisteredAfterQuery_IsMatched",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Implementation: derivatives inherit their source's DerivativeTag through composition copy, so a table
				// registered after the query was built still satisfies the query's requirement. Resolving derivatives by
				// walking the Derivatives list at registration time would miss it, which is what this distinguishes.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeTargetName, FQueryDescription::ETableScope::IncludeDerivatives)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> BeforeResult = RunAndCollect(Handle);
				TestTrue("Target row is returned before the late table exists", BeforeResult.Contains(Row.Target));
				TestTrue("Child row is returned before the late table exists", BeforeResult.Contains(Row.Child));

				// Only registered now, after the query was built and run.
				const FName ScopeLateName = FName(*FString::Printf(TEXT("TestTable_QueryIntegration_ScopeLate_%d"), ++UniqueNameCounter));
				TableHandle ScopeLate = FindOrRegisterDerivativeTable<FTestColumnA>(ScopeLateName, ScopeTarget);
				RowHandle LateRow = AddTrackedRow(ScopeLate);

				TSet<RowHandle> AfterResult = RunAndCollect(Handle);
				TestTrue("Target row is still returned", AfterResult.Contains(Row.Target));
				TestTrue("Child row is still returned", AfterResult.Contains(Row.Child));
				TestTrue("Row in the late-registered derivative is returned", AfterResult.Contains(LateRow));
			});

			It("Variant_RowWithAddedColumn_StillMatchesTableScope",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Implementation: adding a column moves the row into an archetype TEDS didn't create, which
				// OnNewArchetype registers as a variant carrying the source table's id and derivative tags. The row
				// must therefore stay in scope for both its own table and its source. A dynamic column with a unique
				// identifier is used so the archetype is new on every run and OnNewArchetype is actually exercised.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				const FName VariantIdentifier = FName(*FString::Printf(TEXT("QueryIntegration_Variant_%d"), ++UniqueNameCounter));
				TedsInterface->AddColumn<FTestColumnDynamic>(Row.Target, VariantIdentifier);

				// The variant must also be recorded on its source. Queries only depend on the row's tags, so a lost
				// Variants entry would leave the assertions below passing.
				const TableHandle VariantTable = TedsInterface->FindTable(Row.Target);
				TestNotEqual("Row moved to a newly registered variant table", VariantTable, ScopeTarget);
				TestTrue("Variant is recorded on its source table",
					TedsInterface->GetTableInfo(ScopeTarget).Variants.Contains(VariantTable));

				FQueryDescription SelfQuery = Select()
					.From(ScopeTargetName, FQueryDescription::ETableScope::SelfOnly)
					.Compile();
				TSet<RowHandle> SelfResult = RunAndCollect(RegisterTrackedQuery(MoveTemp(SelfQuery)));
				TestTrue("Variant row still matches SelfOnly on its own table", SelfResult.Contains(Row.Target));

				FQueryDescription DerivativesQuery = Select()
					.From(ScopeParentName, FQueryDescription::ETableScope::IncludeDerivatives)
					.Compile();
				TSet<RowHandle> DerivativesResult = RunAndCollect(RegisterTrackedQuery(MoveTemp(DerivativesQuery)));
				TestTrue("Variant row still matches IncludeDerivatives on its source", DerivativesResult.Contains(Row.Target));
			});

			It("MultipleFrom_MixedScopes_AppliedIndependently",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Implementation: SetupFromTables processes each From entry with its own scope and
				// ORs every resulting tag together. A SelfOnly entry and an IncludeDerivatives entry
				// in the same query must union their independently-scoped sets.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeUncleName, FQueryDescription::ETableScope::SelfOnly)
					.From(ScopeTargetName, FQueryDescription::ETableScope::IncludeDerivatives)
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Uncle row is returned (SelfOnly entry)", Result.Contains(Row.Uncle));
				TestTrue("Target row is returned (IncludeDerivatives entry)", Result.Contains(Row.Target));
				TestTrue("Child row is returned (IncludeDerivatives entry)", Result.Contains(Row.Child));
				TestFalse("Root row is excluded", Result.Contains(Row.Root));
				TestFalse("Parent row is excluded", Result.Contains(Row.Parent));
				TestFalse("Sibling row is excluded", Result.Contains(Row.Sibling));
			});

			It("IncludeSources_WithFConditionsWhere_ExpandsViaBooleanPath",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Implementation: when the query carries FConditions (a Where(TColumn...) clause),
				// SetupFromTables ORs the scope tags into a TableCondition and ANDs that onto the
				// existing conditions — a different code path than the SimpleAny injection used
				// when there is no Where. Every scope table has FTestColumnA, so the Where does not
				// filter anything here; this isolates the boolean-path scope expansion and would
				// catch a regression that dropped tags (e.g. kept only the last, or AND'd them).
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeTargetName, FQueryDescription::ETableScope::IncludeSources)
					.Where(TColumn<FTestColumnA>())
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Target row is returned", Result.Contains(Row.Target));
				TestTrue("Parent (ancestor) row is returned", Result.Contains(Row.Parent));
				TestTrue("Root (ancestor) row is returned", Result.Contains(Row.Root));
				TestFalse("Child (descendant) row is excluded", Result.Contains(Row.Child));
				TestFalse("Sibling row is excluded", Result.Contains(Row.Sibling));
				TestFalse("Uncle row is excluded", Result.Contains(Row.Uncle));
			});

			It("IncludeDerivatives_WithFConditionsWhere_FiltersScopedSet",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Implementation: the scope-expanded table set is AND'd with the Where clause.
				// Only ScopeChild carries FTestColumnB, so filtering ScopeParent's IncludeDerivatives
				// set (Parent, Target, Sibling, Child) by FTestColumnB must leave only Child.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				FQueryDescription Query = Select()
					.From(ScopeParentName, FQueryDescription::ETableScope::IncludeDerivatives)
					.Where(TColumn<FTestColumnB>())
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Child row (in scope and has column B) is returned", Result.Contains(Row.Child));
				TestFalse("Parent row (in scope, lacks B) is excluded", Result.Contains(Row.Parent));
				TestFalse("Target row (in scope, lacks B) is excluded", Result.Contains(Row.Target));
				TestFalse("Sibling row (in scope, lacks B) is excluded", Result.Contains(Row.Sibling));
				TestFalse("Root row (out of scope) is excluded", Result.Contains(Row.Root));
				TestFalse("Uncle row (out of scope) is excluded", Result.Contains(Row.Uncle));
			});

			It("From_UnknownTable_QueryNotRegistered",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Implementation: SetupFromTables returns false for an unknown table name, which
				// aborts RegisterQuery and must yield InvalidQueryHandle rather than a stale handle
				// or a crash. The rejection is logged at Error level, so mark it expected.
				AddExpectedError(TEXT("could not be found and the query will not be registered"),
					EAutomationExpectedErrorFlags::Contains, 1);

				FQueryDescription Query = Select()
					.From(FName("TestTable_QueryIntegration_DoesNotExist"))
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TestTrue("Query referencing an unknown table is not registered",
					Handle == InvalidQueryHandle);
			});

			It("FromPlusLegacyWhere_BothApply",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// From() and Where().All<>() are AND'd at registration time via
				// SetupFromTables injecting SimpleAny conditions alongside existing ones.
				RowHandle RowA = AddTrackedRow(TableA); // TableA has FTestColumnB
				RowHandle RowB = AddTrackedRow(TableB); // TableB does not have FTestColumnB

				FQueryDescription Query = Select()
					.From(TableAName)
					.Where()
						.All<FTestColumnB>()
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Row satisfying both From and Where is returned", Result.Contains(RowA));
				TestFalse("Row excluded by From is not returned", Result.Contains(RowB));
			});

			It("FromPlusFConditionsWhere_BothApply",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// From() and Where(FConditions) are AND'd via the FConditions merge path
				// in SetupFromTables, distinct from the SimpleAny injection used for
				// legacy Where().
				RowHandle RowA = AddTrackedRow(TableA); // TableA has FTestColumnB
				RowHandle RowB = AddTrackedRow(TableB); // TableB does not have FTestColumnB

				FQueryDescription Query = Select()
					.From(TableAName)
					.Where(TColumn<FTestColumnB>())
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("Row satisfying both From and FConditions is returned",
					Result.Contains(RowA));
				TestFalse("Row excluded by From is not returned", Result.Contains(RowB));
			});

			It("NoFrom_BackwardCompat",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// Omitting From() must not change existing query behavior: all rows
				// matching the column condition across any table are returned.
				RowHandle RowA = AddTrackedRow(TableA);
				RowHandle RowB = AddTrackedRow(TableB);

				// Both TableA and TableB contain FTestColumnA.
				FQueryDescription Query = Select()
					.Where()
						.All<FTestColumnA>()
					.Compile();
				QueryHandle Handle = RegisterTrackedQuery(MoveTemp(Query));

				TSet<RowHandle> Result = RunAndCollect(Handle);
				TestTrue("TableA row is returned without a From filter", Result.Contains(RowA));
				TestTrue("TableB row is returned without a From filter", Result.Contains(RowB));
			});
		});

		Describe("TableInfo", [this]
		{
			It("GetTableInfo_ByName_SuccessfullyRetrieved_ByHandle",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				FTableInfoView InfoByHandle = TedsInterface->GetTableInfo(TableA);
				FTableInfoView InfoByName = TedsInterface->GetTableInfo(TableAName);
				TestNotEqual("Info retrieved by handle must be valid", InfoByHandle.Type, ETableType::Invalid);
				TestNotEqual("Info retrieved by name must be valid", InfoByName.Type, ETableType::Invalid);
				
				// Check the most identifying variables.
				TestEqual("Info retrieved by name must match info retrieved by handle (name)", 
					InfoByName.Name, InfoByHandle.Name);
				TestEqual("Info retrieved by name must match info retrieved by handle (id tag)", 
					InfoByName.IdTag, InfoByHandle.IdTag);
				TestEqual("Info retrieved by name must match info retrieved by handle (derived tag)", 
					InfoByName.DerivativeTag, InfoByHandle.DerivativeTag);
			});

			It("GetTableInfo_ByName_UnknownTable_ReturnsInvalid",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// An unknown table name must produce an invalid view, not a crash.
				FTableInfoView Info = TedsInterface->GetTableInfo(FName("NonExistentTable_QueryIntegration"));
				TestEqual("Info retrieved for unknown table must be invalid.", Info.Type, ETableType::Invalid);
			});

			It("IsInTable_ByHandle_RowInTable_ReturnsTrue",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// A row added to TableA must report true for IsInTable with TableA's handle.
				RowHandle Row = AddTrackedRow(TableA);
				TestTrue("Row in table must return true", TedsInterface->IsInTable(Row, TableA));
			});

			It("IsInTable_ByHandle_RowInDifferentTable_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// A row from TableB must not match TableA's handle.
				RowHandle Row = AddTrackedRow(TableB);
				TestFalse("Row in a different table must return false", TedsInterface->IsInTable(Row, TableA));
			});

			It("IsInTable_ByHandle_InvalidHandle_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// An invalid table handle must not crash and must return false.
				RowHandle Row = AddTrackedRow(TableA);
				TestFalse("Invalid table handle must return false", TedsInterface->IsInTable(Row, InvalidTableHandle));
			});

			It("IsInTable_ByHandle_InvalidRowHandle_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// An invalid row handle must not crash and must return false.
				TestFalse("Invalid row handle must return false", TedsInterface->IsInTable(InvalidRowHandle, TableA));
			});

			It("IsInTable_RowInNamedTable_ReturnsTrue",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// A row added to TableA must report true for IsInTable with TableA's name.
				RowHandle Row = AddTrackedRow(TableA);
				TestTrue("Row in named table must return true", TedsInterface->IsInTable(Row, TableAName));
			});

			It("IsInTable_RowInDifferentTable_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// A row from TableB must not match TableA's name.
				RowHandle Row = AddTrackedRow(TableB);
				TestFalse("Row in a different table must return false", TedsInterface->IsInTable(Row, TableAName));
			});

			It("IsInTable_UnknownTableName_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// An unknown table name must not crash and must return false.
				RowHandle Row = AddTrackedRow(TableA);
				TestFalse("Unknown table name must return false", TedsInterface->IsInTable(Row, FName("NonExistentTable_QueryIntegration")));
			});

			It("IsInTable_InvalidRowHandle_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// An invalid row handle must not crash and must return false.
				TestFalse("Invalid row handle must return false", TedsInterface->IsInTable(InvalidRowHandle, TableAName));
			});

			It("IsDerivedFromTable_ByHandle_MatchesTableAndDerivatives",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// IsDerivedFromTable matches the table itself (self included), its variants, and any table
				// derived from it. Anchored on ScopeParent: itself, its derivatives (Target, Child), and the
				// sibling branch (also derived from ScopeParent) match; the source (Root) and the unrelated
				// Uncle branch do not.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				TestTrue("Row in the table itself matches (self included)",
					TedsInterface->IsDerivedFromTable(Row.Parent, ScopeParent));
				TestTrue("Row in a direct derivative matches",
					TedsInterface->IsDerivedFromTable(Row.Target, ScopeParent));
				TestTrue("Row in a deeper derivative matches",
					TedsInterface->IsDerivedFromTable(Row.Child, ScopeParent));
				TestTrue("Row in a sibling derivative matches",
					TedsInterface->IsDerivedFromTable(Row.Sibling, ScopeParent));
				TestFalse("Row in a source (ancestor) table does not match",
					TedsInterface->IsDerivedFromTable(Row.Root, ScopeParent));
				TestFalse("Row in an unrelated branch does not match",
					TedsInterface->IsDerivedFromTable(Row.Uncle, ScopeParent));
			});

			It("IsDerivedFromTable_ContrastsWithIsInTable",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// A derivative row is NOT "in" the source table (IsInTable is exact) but IS derived from it.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				TestFalse("IsInTable is exact: a derivative row is not in the source table",
					TedsInterface->IsInTable(Row.Child, ScopeParent));
				TestTrue("IsDerivedFromTable matches the derivative row",
					TedsInterface->IsDerivedFromTable(Row.Child, ScopeParent));
			});

			It("IsDerivedFromTable_ByName_MatchesTableAndDerivatives",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// The FName overload behaves the same as the handle overload.
				FScopeHierarchyRows Row = AddScopeHierarchyRows();

				TestTrue("Derivative row matches by source table name",
					TedsInterface->IsDerivedFromTable(Row.Child, ScopeParentName));
				TestFalse("Unrelated-branch row does not match by name",
					TedsInterface->IsDerivedFromTable(Row.Uncle, ScopeParentName));
			});

			It("IsDerivedFromTable_ByHandle_InvalidHandle_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// An invalid table handle must not crash and must return false.
				RowHandle Row = AddTrackedRow(TableA);
				TestFalse("Invalid table handle must return false", TedsInterface->IsDerivedFromTable(Row, InvalidTableHandle));
			});

			It("IsDerivedFromTable_ByHandle_InvalidRowHandle_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// An invalid row handle must not crash and must return false.
				TestFalse("Invalid row handle must return false", TedsInterface->IsDerivedFromTable(InvalidRowHandle, TableA));
			});

			It("IsDerivedFromTable_UnknownTableName_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// An unknown table name must not crash and must return false.
				RowHandle Row = AddTrackedRow(TableA);
				TestFalse("Unknown table name must return false",
					TedsInterface->IsDerivedFromTable(Row, FName("NonExistentTable_QueryIntegration")));
			});

			It("IsDerivedFromTable_InvalidRowHandle_ReturnsFalse",
				EAsyncExecution::TaskGraphMainTick, [this]()
			{
				// An invalid row handle must not crash and must return false.
				TestFalse("Invalid row handle must return false", TedsInterface->IsDerivedFromTable(InvalidRowHandle, TableAName));
			});
		});
	}
} // namespace UE::Editor::DataStorage::Queries::Tests

#endif // WITH_TESTS
