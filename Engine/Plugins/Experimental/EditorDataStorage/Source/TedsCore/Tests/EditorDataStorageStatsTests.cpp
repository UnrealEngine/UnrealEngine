// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include <atomic>

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "DataStorage/Features.h"
#include "Debug/TedsStatsFactory.h"
#include "Elements/Columns/StatColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/PlatformTLS.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "Tests/EnsureScope.h"
#include "TickableEditorObject.h"

#define LOCTEXT_NAMESPACE "EditorDataStorageStatsTests"

namespace UE::Editor::DataStorage::Tests
{
	BEGIN_DEFINE_SPEC(EditorDataStorageStatsFixture, "Editor.DataStorage.Stats",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		ICoreProvider* TedsInterface = nullptr;
		TArray<FName> AddedGroups;
		TArray<RowHandle> AddedRows;
		const FName Group = FName("StatsTestGroup");
		const FName MissingGroup = FName("StatsTestMissingGroup");

		// Drives the query callback tests. The callback acts once, however many rows match.
		TableHandle CallbackTable = InvalidTableHandle;
		bool bCallbackRan = false;
		RowHandle CallbackRow = InvalidRowHandle;

		RowHandle AddGroup(const FName& GroupName)
		{
			AddedGroups.AddUnique(GroupName);
			const RowHandle Root =
				TedsInterface->FindOrAddStatGroup(GroupName, LOCTEXT("TestGroup", "A group added by the statistics tests."));
			// Checked here so a comparison against the root can't pass because both sides are invalid.
			TestTrue(TEXT("The group's root should be a statistic row"), IsStat(Root));
			return Root;
		}

		RowHandle Track(RowHandle Row)
		{
			AddedRows.Add(Row);
			return Row;
		}

		FName GetStatName(RowHandle Stat) const
		{
			const FStatNameColumn* NameColumn = TedsInterface->GetColumn<FStatNameColumn>(Stat);
			return NameColumn ? NameColumn->Name : NAME_None;
		}

		RowHandle GetStatParent(RowHandle Stat) const
		{
			return TedsInterface->GetParentRow(TedsInterface->GetStatHierarchy(), Stat);
		}

		bool IsStat(RowHandle Row) const
		{
			return TedsInterface->IsRowAssigned(Row) && TedsInterface->IsInTable(Row, UTedsStatsFactory::StatsTableName);
		}

		/** Registers a processor that calls Callback once, ticks the data storage so its changes are flushed, then removes it. */
		void RunInQueryCallback(TFunction<void(IQueryContext&)> Callback)
		{
			using namespace Queries;

			bCallbackRan = false;
			const QueryHandle Processor = TedsInterface->RegisterQuery(
				Select(
					TEXT("Statistics test: run once"),
					FProcessor(EQueryTickPhase::DuringPhysics, TedsInterface->GetQueryTickGroupName(EQueryTickGroups::Update))
						.SetExecutionMode(EExecutionMode::GameThread),
					[this, &Callback](IQueryContext& Context, const RowHandle*)
					{
						if (!bCallbackRan)
						{
							bCallbackRan = true;
							Callback(Context);
						}
					})
				.Where()
					.All<FTestTagColumnD>()
				.Compile());
			FTickableEditorObject::TickObjects(-1.f);
			TedsInterface->UnregisterQuery(Processor);
		}
	END_DEFINE_SPEC(EditorDataStorageStatsFixture)

	void EditorDataStorageStatsFixture::Define()
	{
		BeforeEach([this]()
		{
			TedsInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (TestNotNull(TEXT("Test requires a valid TEDS interface"), TedsInterface))
			{
				const FName TableName("StatsTestCallbackTable");
				CallbackTable = TedsInterface->FindTable(TableName);
				if (CallbackTable == InvalidTableHandle)
				{
					CallbackTable = TedsInterface->RegisterTable({ FTestTagColumnD::StaticStruct() }, TableName);
				}
				CallbackRow = TedsInterface->AddRow(CallbackTable);
			}
		});

		AfterEach([this]()
		{
			if (TedsInterface)
			{
				for (const FName& GroupName : AddedGroups)
				{
					TedsInterface->RemoveStatGroup(GroupName);
				}

				for (const RowHandle Row : AddedRows)
				{
					if (TedsInterface->IsRowAvailable(Row))
					{
						TedsInterface->RemoveRow(Row);
					}
				}

				if (TedsInterface->IsRowAvailable(CallbackRow))
				{
					TedsInterface->RemoveRow(CallbackRow);
				}
			}
			AddedGroups.Empty();
			AddedRows.Empty();
			CallbackRow = InvalidRowHandle;
		});

		Describe("Groups", [this]()
		{
			It("returns the same root when a group is added twice", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				TestTrue(TEXT("The root should be a statistic row"), IsStat(Root));
				TestEqual(TEXT("The root should carry the group's name"), GetStatName(Root), Group);
				TestTrue(TEXT("Adding the group again should return the same root"), AddGroup(Group) == Root);
				TestTrue(TEXT("FindStatGroup should find the root"), TedsInterface->FindStatGroup(Group) == Root);
			});

			It("doesn't find a group that hasn't been added", [this]()
			{
				TestTrue(TEXT("FindStatGroup should return an invalid row"),
					TedsInterface->FindStatGroup(MissingGroup) == InvalidRowHandle);
			});

			It("removes the root and the statistics below it, after which the group can be added anew", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});
				const RowHandle Detail = TedsInterface->AddStat(Stat, FName("Detail"), FText::GetEmpty(), FStatCountColumn{});
				TestTrue(TEXT("The statistic should be added"), IsStat(Stat));
				TestTrue(TEXT("The detail should be added"), IsStat(Detail));

				TedsInterface->RemoveStatGroup(Group);
				TestFalse(TEXT("The root should be removed"), TedsInterface->IsRowAvailable(Root));
				TestFalse(TEXT("The statistic should be removed"), TedsInterface->IsRowAvailable(Stat));
				TestFalse(TEXT("The detail should be removed"), TedsInterface->IsRowAvailable(Detail));

				const RowHandle NewRoot = AddGroup(Group);
				TestTrue(TEXT("Adding the group again should give a statistic row"), IsStat(NewRoot));
				TestTrue(TEXT("Adding the group again should give a new root"), NewRoot != Root);
			});

			It("keeps the statistics of two groups apart", [this]()
			{
				const FName SecondGroup("StatsTestSecondGroup");
				const RowHandle FirstRoot = AddGroup(Group);
				const RowHandle SecondRoot = AddGroup(SecondGroup);
				const RowHandle FirstStat = TedsInterface->AddStat(FirstRoot, FName("Shared"), FText::GetEmpty(), FStatCountColumn{});
				const RowHandle SecondStat = TedsInterface->AddStat(SecondRoot, FName("Shared"), FText::GetEmpty(), FStatCountColumn{});

				TestTrue(TEXT("The first group should find its own statistic"),
					TedsInterface->FindStat(FirstRoot, FName("Shared")) == FirstStat);
				TestTrue(TEXT("The second group should find its own statistic"),
					TedsInterface->FindStat(SecondRoot, FName("Shared")) == SecondStat);
				TArray<RowHandle> Listed;
				TedsInterface->ListStats(FirstRoot, [&Listed](RowHandle Stat)
					{
						Listed.Add(Stat);
					});
				TestEqual(TEXT("Only the first group's statistic should be listed below it"), Listed.Num(), 1);
				TestTrue(TEXT("The first group's statistic should be the one listed"), Listed.Contains(FirstStat));

				TedsInterface->RemoveStatGroup(Group);
				TestFalse(TEXT("Removing the first group should remove its statistic"), TedsInterface->IsRowAvailable(FirstStat));
				TestTrue(TEXT("Removing the first group should leave the second group's root"), IsStat(SecondRoot));
				TestTrue(TEXT("Removing the first group should leave the second group's statistic"), IsStat(SecondStat));
				TestTrue(TEXT("The second group should still be found"), TedsInterface->FindStatGroup(SecondGroup) == SecondRoot);
			});
		});

		Describe("AddStat from the direct API", [this]()
		{
			It("adds a statistic with its name, description and value below a parent", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const FText Description = LOCTEXT("CountDescription", "Counts something.");
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Count"), Description, FStatCountColumn{ .Count = 3 });

				TestTrue(TEXT("The statistic should be a statistic row"), IsStat(Stat));
				TestEqual(TEXT("The statistic should carry its name"), GetStatName(Stat), FName("Count"));
				const FStatDescriptionColumn* DescriptionColumn = TedsInterface->GetColumn<FStatDescriptionColumn>(Stat);
				if (TestNotNull(TEXT("The statistic should carry its description"), DescriptionColumn))
				{
					TestTrue(TEXT("The description should match"), DescriptionColumn->Description.EqualTo(Description));
				}
				const FStatCountColumn* CountColumn = TedsInterface->GetColumn<FStatCountColumn>(Stat);
				if (TestNotNull(TEXT("The statistic should carry its value"), CountColumn))
				{
					TestEqual(TEXT("The value should match"), CountColumn->Count, int64(3));
				}
				TestTrue(TEXT("The statistic should be below its parent"), GetStatParent(Stat) == Root);
			});

			It("leaves out the description column when there's no description", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Count"), FText::GetEmpty(), FStatCountColumn{});
				TestTrue(TEXT("The statistic should be added"), IsStat(Stat));
				TestNull(TEXT("The statistic should have no description column"), TedsInterface->GetColumn<FStatDescriptionColumn>(Stat));
			});

			It("adds a statistic with more than one value column", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Pair"), FText::GetEmpty(),
					FStatCountColumn{ .Count = 2 }, FStatMemoryColumn{ .Bytes = 128 });

				TestTrue(TEXT("The statistic should be added"), IsStat(Stat));
				const FStatCountColumn* CountColumn = TedsInterface->GetColumn<FStatCountColumn>(Stat);
				if (TestNotNull(TEXT("The statistic should carry its count"), CountColumn))
				{
					TestEqual(TEXT("The count should match"), CountColumn->Count, int64(2));
				}
				const FStatMemoryColumn* MemoryColumn = TedsInterface->GetColumn<FStatMemoryColumn>(Stat);
				if (TestNotNull(TEXT("The statistic should carry its memory size"), MemoryColumn))
				{
					TestEqual(TEXT("The memory size should match"), MemoryColumn->Bytes, uint64(128));
				}
			});

			It("adds a statistic below the root of a group found by name", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Group, FName("Count"), FText::GetEmpty(), FStatCountColumn{});
				TestTrue(TEXT("The statistic should be below the group's root"), GetStatParent(Stat) == Root);
			});

			It("attaches a statistic to its group once the group is added", [this]()
			{
				const RowHandle Stat = Track(TedsInterface->AddStat(MissingGroup, FName("Count"), FText::GetEmpty(), FStatCountColumn{}));
				TestTrue(TEXT("The statistic should have no parent yet"), GetStatParent(Stat) == InvalidRowHandle);

				const RowHandle Root = AddGroup(MissingGroup);
				FTickableEditorObject::TickObjects(-1.f);
				TestTrue(TEXT("The statistic should be below the group's root"), GetStatParent(Stat) == Root);
			});

			It("returns a scope that adds its columns together with the name", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				{
					Queries::FBuilderScope Scope = TedsInterface->AddStat(Root, FName("Memory"), FText::GetEmpty());
					TedsInterface->ChangeColumns(Scope).AddData(FStatMemoryColumn{ .Bytes = 64 }).Commit();
				}

				const RowHandle Stat = TedsInterface->FindStat(Root, FName("Memory"));
				TestTrue(TEXT("The statistic should be found below its parent"), IsStat(Stat));
				const FStatMemoryColumn* MemoryColumn = TedsInterface->GetColumn<FStatMemoryColumn>(Stat);
				if (TestNotNull(TEXT("The statistic should carry the column added through the scope"), MemoryColumn))
				{
					TestEqual(TEXT("The value should match"), MemoryColumn->Bytes, uint64(64));
				}
			});

			It("adds a statistic in a reserved row", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Reserved = Track(TedsInterface->ReserveRow());
				{
					Queries::FBuilderScope Scope = TedsInterface->AddStat(Reserved, Root, FName("Count"), FText::GetEmpty());
					TedsInterface->ChangeColumns(Scope).AddData(FStatCountColumn{ .Count = 7 }).Commit();
				}

				TestTrue(TEXT("The reserved row should hold the statistic"), IsStat(Reserved));
				TestTrue(TEXT("The statistic should be below its parent"), GetStatParent(Reserved) == Root);
				const FStatCountColumn* CountColumn = TedsInterface->GetColumn<FStatCountColumn>(Reserved);
				if (TestNotNull(TEXT("The statistic should carry its value"), CountColumn))
				{
					TestEqual(TEXT("The value should match"), CountColumn->Count, int64(7));
				}
			});

			It("adds a statistic in a reserved row below a group found by name", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Reserved = Track(TedsInterface->ReserveRow());
				{
					Queries::FBuilderScope Scope = TedsInterface->AddStat(Reserved, Group, FName("Count"), FText::GetEmpty());
				}

				TestTrue(TEXT("The reserved row should hold the statistic"), IsStat(Reserved));
				TestTrue(TEXT("The statistic should be below the group's root"), GetStatParent(Reserved) == Root);
			});
		});

		Describe("Lookups", [this]()
		{
			It("finds a statistic by name directly below its parent only", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});
				const RowHandle Detail = TedsInterface->AddStat(Stat, FName("Detail"), FText::GetEmpty(), FStatCountColumn{});

				TestTrue(TEXT("The statistic should be found below the root"), TedsInterface->FindStat(Root, FName("Stat")) == Stat);
				TestTrue(TEXT("The detail should be found below the statistic"), TedsInterface->FindStat(Stat, FName("Detail")) == Detail);
				TestTrue(TEXT("The detail shouldn't be found below the root"),
					TedsInterface->FindStat(Root, FName("Detail")) == InvalidRowHandle);
			});

			It("lists only the statistics directly below a parent", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle First = TedsInterface->AddStat(Root, FName("First"), FText::GetEmpty(), FStatCountColumn{});
				const RowHandle Second = TedsInterface->AddStat(Root, FName("Second"), FText::GetEmpty(), FStatCountColumn{});
				TedsInterface->AddStat(First, FName("Detail"), FText::GetEmpty(), FStatCountColumn{});

				TArray<RowHandle> Listed;
				TedsInterface->ListStats(Root, [&Listed](RowHandle Stat)
					{
						Listed.Add(Stat);
					});
				TestEqual(TEXT("Two statistics should be listed"), Listed.Num(), 2);
				TestTrue(TEXT("The first statistic should be listed"), Listed.Contains(First));
				TestTrue(TEXT("The second statistic should be listed"), Listed.Contains(Second));
			});
		});

		Describe("RemoveStat from the direct API", [this]()
		{
			It("removes the statistic and everything below it", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});
				const RowHandle Detail = TedsInterface->AddStat(Stat, FName("Detail"), FText::GetEmpty(), FStatCountColumn{});
				const RowHandle Sibling = TedsInterface->AddStat(Root, FName("Sibling"), FText::GetEmpty(), FStatCountColumn{});
				TestTrue(TEXT("The statistic should be added"), IsStat(Stat));
				TestTrue(TEXT("The detail should be added"), IsStat(Detail));

				TedsInterface->RemoveStat(Stat);
				TestFalse(TEXT("The statistic should be removed"), TedsInterface->IsRowAvailable(Stat));
				TestFalse(TEXT("The detail should be removed"), TedsInterface->IsRowAvailable(Detail));
				TestTrue(TEXT("The sibling should remain"), IsStat(Sibling));
				TestTrue(TEXT("The root should remain"), IsStat(Root));
			});

			It("adds a statistic again under the same name once the old one is removed", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{ .Count = 1 });
				TedsInterface->RemoveStat(Stat);

				const RowHandle Readded = TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{ .Count = 2 });
				TestTrue(TEXT("The statistic should be added again"), IsStat(Readded));
				TestTrue(TEXT("The statistic should be added in a new row"), Readded != Stat);
				TestTrue(TEXT("The new statistic should be below its parent"), GetStatParent(Readded) == Root);
				TestTrue(TEXT("The name should find the new statistic"), TedsInterface->FindStat(Root, FName("Stat")) == Readded);
			});

			It("removes the root of a group and the statistics below it", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});
				TestTrue(TEXT("The statistic should be added"), IsStat(Stat));

				TedsInterface->RemoveStat(Root);
				TestFalse(TEXT("The root should be removed"), TedsInterface->IsRowAvailable(Root));
				TestFalse(TEXT("The statistic should be removed"), TedsInterface->IsRowAvailable(Stat));
			});
		});

		Describe("ReserveRow", [this]()
		{
			It("returns a row that's available but not assigned to a table", [this]()
			{
				const RowHandle Reserved = Track(TedsInterface->ReserveRow());
				TestTrue(TEXT("The reserved row should be available"), TedsInterface->IsRowAvailable(Reserved));
				TestFalse(TEXT("The reserved row shouldn't be assigned"), TedsInterface->IsRowAssigned(Reserved));
			});
		});

		// An ensure only reports once per call site, so every case resets the latch before catching it. Catching an ensure doesn't stop
		// an attached debugger from breaking on it, so that's turned off as well.
		Describe("Rejected arguments", [this]()
		{
			It("returns an invalid row from the templated AddStat when the parent is invalid", [this]()
			{
				ResetEnsureState();
				FScopedCVar<bool> EnsureBreakDisabled(TEXT("core.EnsureBreakEnabled"), false);
				FEnsureScope EnsureScope;
				const RowHandle Stat = TedsInterface->AddStat(InvalidRowHandle, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});
				TestEqual(TEXT("AddStat should ensure once"), EnsureScope.GetCount(), 1);
				TestTrue(TEXT("AddStat should return an invalid row"), Stat == InvalidRowHandle);
			});

			It("returns an invalid row from the templated AddStat when the group has no name", [this]()
			{
				ResetEnsureState();
				FScopedCVar<bool> EnsureBreakDisabled(TEXT("core.EnsureBreakEnabled"), false);
				FEnsureScope EnsureScope;
				const RowHandle Stat = TedsInterface->AddStat(NAME_None, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});
				TestEqual(TEXT("AddStat should ensure once"), EnsureScope.GetCount(), 1);
				TestTrue(TEXT("AddStat should return an invalid row"), Stat == InvalidRowHandle);
			});

			It("ensures when a statistic with the same name already exists below the parent", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});

				ResetEnsureState();
				FScopedCVar<bool> EnsureBreakDisabled(TEXT("core.EnsureBreakEnabled"), false);
				FEnsureScope EnsureScope;
				TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});
				TestEqual(TEXT("Adding the same name again should ensure once"), EnsureScope.GetCount(), 1);
			});

			It("ensures and keeps the row when RemoveStat is given a row that isn't a statistic", [this]()
			{
				ResetEnsureState();
				FScopedCVar<bool> EnsureBreakDisabled(TEXT("core.EnsureBreakEnabled"), false);
				FEnsureScope EnsureScope;
				TedsInterface->RemoveStat(CallbackRow);
				TestEqual(TEXT("RemoveStat should ensure once"), EnsureScope.GetCount(), 1);
				TestTrue(TEXT("The row should remain"), TedsInterface->IsRowAssigned(CallbackRow));
			});

			It("returns an invalid scope when the reserved row is already assigned", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});

				ResetEnsureState();
				FScopedCVar<bool> EnsureBreakDisabled(TEXT("core.EnsureBreakEnabled"), false);
				FEnsureScope EnsureScope;
				Queries::FBuilderScope Scope = TedsInterface->AddStat(Stat, Root, FName("Again"), FText::GetEmpty());
				TestEqual(TEXT("AddStat should ensure once"), EnsureScope.GetCount(), 1);
				TestFalse(TEXT("AddStat should return an invalid scope"), Scope.IsValid());
			});

			It("returns an invalid scope from a query callback when the parent is invalid", [this]()
			{
				ResetEnsureState();
				FScopedCVar<bool> EnsureBreakDisabled(TEXT("core.EnsureBreakEnabled"), false);
				FEnsureScope EnsureScope;
				bool bScopeValid = true;
				RunInQueryCallback([&bScopeValid](IQueryContext& Context)
					{
						Queries::FBuilderScope Scope = Context.AddStat(InvalidRowHandle, FName("Stat"), FText::GetEmpty());
						bScopeValid = Scope.IsValid();
					});

				if (TestTrue(TEXT("The callback should have run"), bCallbackRan))
				{
					TestEqual(TEXT("AddStat should ensure once"), EnsureScope.GetCount(), 1);
					TestFalse(TEXT("AddStat should return an invalid scope"), bScopeValid);
				}
			});

			It("returns an invalid row from the templated AddStat in a query callback when the parent is invalid", [this]()
			{
				ResetEnsureState();
				FScopedCVar<bool> EnsureBreakDisabled(TEXT("core.EnsureBreakEnabled"), false);
				FEnsureScope EnsureScope;
				RowHandle Stat = InvalidRowHandle;
				RunInQueryCallback([&Stat](IQueryContext& Context)
					{
						Stat = Context.AddStat(InvalidRowHandle, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});
					});

				if (TestTrue(TEXT("The callback should have run"), bCallbackRan))
				{
					TestEqual(TEXT("AddStat should ensure once"), EnsureScope.GetCount(), 1);
					TestTrue(TEXT("AddStat should return an invalid row"), Stat == InvalidRowHandle);
				}
			});
		});

		Describe("Query callbacks", [this]()
		{
			It("adds a statistic in a reserved row once the phase is flushed", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				RowHandle Stat = InvalidRowHandle;
				bool bAssignedInCallback = true;
				RunInQueryCallback([this, &Stat, &bAssignedInCallback, Root](IQueryContext& Context)
					{
						Stat = Context.AddStat(Root, FName("Count"), FText::GetEmpty(), FStatCountColumn{ .Count = 11 });
						bAssignedInCallback = TedsInterface->IsRowAssigned(Stat);
					});

				if (TestTrue(TEXT("The callback should have run"), bCallbackRan))
				{
					Track(Stat);
					TestFalse(TEXT("The statistic shouldn't be added before the phase is flushed"), bAssignedInCallback);
					TestTrue(TEXT("The row should hold the statistic"), IsStat(Stat));
					TestEqual(TEXT("The statistic should carry its name"), GetStatName(Stat), FName("Count"));
					TestTrue(TEXT("The statistic should be below its parent"), GetStatParent(Stat) == Root);
					const FStatCountColumn* CountColumn = TedsInterface->GetColumn<FStatCountColumn>(Stat);
					if (TestNotNull(TEXT("The statistic should carry its value"), CountColumn))
					{
						TestEqual(TEXT("The value should match"), CountColumn->Count, int64(11));
					}
				}
			});

			It("reserves an available row that isn't assigned to a table", [this]()
			{
				RowHandle Reserved = InvalidRowHandle;
				bool bAssignedInCallback = true;
				RunInQueryCallback([this, &Reserved, &bAssignedInCallback](IQueryContext& Context)
					{
						Reserved = Context.ReserveRow();
						bAssignedInCallback = TedsInterface->IsRowAssigned(Reserved);
					});

				if (TestTrue(TEXT("The callback should have run"), bCallbackRan))
				{
					Track(Reserved);
					TestTrue(TEXT("The reserved row should be available"), TedsInterface->IsRowAvailable(Reserved));
					TestFalse(TEXT("The reserved row shouldn't be assigned in the callback"), bAssignedInCallback);
				}
			});

			It("returns a scope that adds its columns once the phase is flushed", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				RunInQueryCallback([Root](IQueryContext& Context)
					{
						Queries::FBuilderScope Scope = Context.AddStat(Root, FName("Scoped"), FText::GetEmpty());
						Context.ChangeColumns(Scope).AddData(FStatMemoryColumn{ .Bytes = 32 }).Commit();
					});

				if (TestTrue(TEXT("The callback should have run"), bCallbackRan))
				{
					const RowHandle Stat = TedsInterface->FindStat(Root, FName("Scoped"));
					TestTrue(TEXT("The statistic should be found below its parent"), IsStat(Stat));
					const FStatMemoryColumn* MemoryColumn = TedsInterface->GetColumn<FStatMemoryColumn>(Stat);
					if (TestNotNull(TEXT("The statistic should carry the column added through the scope"), MemoryColumn))
					{
						TestEqual(TEXT("The value should match"), MemoryColumn->Bytes, uint64(32));
					}
				}
			});

			It("attaches a statistic added to a missing group once the group is added", [this]()
			{
				RowHandle Stat = InvalidRowHandle;
				RunInQueryCallback([&Stat, this](IQueryContext& Context)
					{
						Stat = Context.AddStat(MissingGroup, FName("Count"), FText::GetEmpty(), FStatCountColumn{});
					});

				if (TestTrue(TEXT("The callback should have run"), bCallbackRan))
				{
					Track(Stat);
					TestTrue(TEXT("The row should hold the statistic"), IsStat(Stat));
					TestTrue(TEXT("The statistic should have no parent yet"), GetStatParent(Stat) == InvalidRowHandle);

					const RowHandle Root = AddGroup(MissingGroup);
					FTickableEditorObject::TickObjects(-1.f);
					TestTrue(TEXT("The statistic should be below the group's root"), GetStatParent(Stat) == Root);
				}
			});

			It("finds a group and its hierarchy", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				RowHandle FoundRoot = InvalidRowHandle;
				FHierarchyHandle FoundHierarchy;
				RunInQueryCallback([&FoundRoot, &FoundHierarchy, this](IQueryContext& Context)
					{
						FoundRoot = Context.FindStatGroup(Group);
						FoundHierarchy = Context.GetStatHierarchy();
					});

				if (TestTrue(TEXT("The callback should have run"), bCallbackRan))
				{
					TestTrue(TEXT("The callback should find the group's root"), FoundRoot == Root);
					const FHierarchyHandle RegisteredHierarchy = TedsInterface->FindFactory<UTedsStatsFactory>()->GetStatsHierarchy();
					TestTrue(TEXT("The statistics hierarchy should be registered"),
						TedsInterface->IsValidHierarchyHandle(RegisteredHierarchy));
					TestTrue(TEXT("The callback should find the statistics hierarchy"), FoundHierarchy == RegisteredHierarchy);
				}
			});

			It("removes a statistic and everything below it once the phase is flushed", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Stat = TedsInterface->AddStat(Root, FName("Stat"), FText::GetEmpty(), FStatCountColumn{});
				const RowHandle Detail = TedsInterface->AddStat(Stat, FName("Detail"), FText::GetEmpty(), FStatCountColumn{});
				bool bAvailableInCallback = false;
				RunInQueryCallback([this, &bAvailableInCallback, Stat](IQueryContext& Context)
					{
						Context.RemoveStat(Stat);
						bAvailableInCallback = TedsInterface->IsRowAvailable(Stat);
					});

				if (TestTrue(TEXT("The callback should have run"), bCallbackRan))
				{
					TestTrue(TEXT("The statistic shouldn't be removed before the phase is flushed"), bAvailableInCallback);
					TestFalse(TEXT("The statistic should be removed"), TedsInterface->IsRowAvailable(Stat));
					TestFalse(TEXT("The detail should be removed"), TedsInterface->IsRowAvailable(Detail));
					TestTrue(TEXT("The root should remain"), IsStat(Root));
				}
			});

			It("leaves a statistic without a parent when its parent is removed in the same phase", [this]()
			{
				const RowHandle Root = AddGroup(Group);
				const RowHandle Parent = TedsInterface->AddStat(Root, FName("Parent"), FText::GetEmpty(), FStatCountColumn{});
				AddExpectedMessage(
					TEXT("was added without a parent"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
				RowHandle Stat = InvalidRowHandle;
				RunInQueryCallback([&Stat, Parent](IQueryContext& Context)
					{
						Context.RemoveStat(Parent);
						Stat = Context.AddStat(Parent, FName("Orphan"), FText::GetEmpty(), FStatCountColumn{});
					});

				if (TestTrue(TEXT("The callback should have run"), bCallbackRan))
				{
					Track(Stat);
					TestFalse(TEXT("The parent should be removed"), TedsInterface->IsRowAvailable(Parent));
					TestTrue(TEXT("The row should still hold the statistic"), IsStat(Stat));
					TestTrue(TEXT("The statistic should have no parent"), GetStatParent(Stat) == InvalidRowHandle);
				}
			});

			// Statistics are only added from several threads at once when the chunks actually run on more than one worker, so the
			// test warns when they don't.
			It("adds a statistic per chunk from a processor running on worker threads", [this]()
			{
				using namespace Queries;

				const RowHandle Root = AddGroup(Group);
				const FName TableName("StatsTestThreadedTable");
				TableHandle Table = TedsInterface->FindTable(TableName);
				if (Table == InvalidTableHandle)
				{
					// Small chunks spread the rows over enough chunks to give several threads work.
					Table = TedsInterface->RegisterTable({ FTestTagColumnC::StaticStruct(), FTestTagColumnD::StaticStruct() }, TableName,
						FTableRegistrationOptions{ .MemorySize = 4 * 1024 });
				}
				constexpr int32 RowCount = 2048;
				TedsInterface->BatchAddRow(Table, RowCount, [this](RowHandle Row)
					{
						Track(Row);
					});

				UE::FMutex AddedStatsLock;
				TArray<RowHandle> AddedStats;
				TSet<uint32> ThreadIds;
				// Statistic names have to be unique below a parent, so every chunk gets its own.
				std::atomic<int32> ChunkIndex = 0;
				const QueryHandle Processor = TedsInterface->RegisterQuery(
					Select(
						TEXT("Statistics test: add a statistic per chunk"),
						FProcessor(EQueryTickPhase::DuringPhysics, TedsInterface->GetQueryTickGroupName(EQueryTickGroups::Update))
							.SetExecutionMode(EExecutionMode::ThreadedChunks),
						[Root, &AddedStatsLock, &AddedStats, &ThreadIds, &ChunkIndex](IQueryContext& Context)
						{
							const RowHandle Stat = Context.AddStat(Root, FName("Chunk", ChunkIndex.fetch_add(1)), FText::GetEmpty(),
								FStatCountColumn{ .Count = static_cast<int64>(Context.GetRowCount()) });
							UE::TUniqueLock Lock(AddedStatsLock);
							AddedStats.Add(Stat);
							ThreadIds.Add(FPlatformTLS::GetCurrentThreadId());
						})
					.Where()
						.All<FTestTagColumnC, FTestTagColumnD>()
					.Compile());
				FTickableEditorObject::TickObjects(-1.f);
				TedsInterface->UnregisterQuery(Processor);

				if (ThreadIds.Num() < 2)
				{
					AddWarning(TEXT("Every chunk ran on one thread, so no statistics were added from several threads at once."));
				}

				int64 CountedRows = 0;
				for (const RowHandle Stat : AddedStats)
				{
					Track(Stat);
					TestTrue(TEXT("Every chunk's row should hold a statistic"), IsStat(Stat));
					TestTrue(TEXT("Every chunk's statistic should be below its parent"), GetStatParent(Stat) == Root);
					if (const FStatCountColumn* CountColumn = TedsInterface->GetColumn<FStatCountColumn>(Stat))
					{
						CountedRows += CountColumn->Count;
					}
				}
				TestEqual(TEXT("The chunks' statistics should count every row"), CountedRows, int64(RowCount));

				int32 ListedStats = 0;
				TedsInterface->ListStats(Root, [&ListedStats](RowHandle)
					{
						++ListedStats;
					});
				TestEqual(TEXT("Every chunk's statistic should be listed below the root"), ListedStats, AddedStats.Num());
			});

			It("adds a statistic from an observer delivered outside a phase", [this]()
			{
				using namespace Queries;

				const RowHandle Root = AddGroup(Group);
				const FName TableName("StatsTestObserverTable");
				TableHandle Table = TedsInterface->FindTable(TableName);
				if (Table == InvalidTableHandle)
				{
					Table = TedsInterface->RegisterTable({ FTestTagColumnC::StaticStruct() }, TableName);
				}

				RowHandle Stat = InvalidRowHandle;
				const QueryHandle Observer = TedsInterface->RegisterQuery(
					Select(
						TEXT("Statistics test: add a statistic from an observer"),
						FObserver::OnAdd<FTestTagColumnC>(),
						[&Stat, Root](IQueryContext& Context, RowHandle)
						{
							if (Stat == InvalidRowHandle)
							{
								Stat = Context.AddStat(Root, FName("Observed"), FText::GetEmpty(), FStatCountColumn{ .Count = 5 });
							}
						})
					.Compile());

				// Adding the row through the direct API outside a tick delivers the observer right away.
				Track(TedsInterface->AddRow(Table));
				FTickableEditorObject::TickObjects(-1.f);
				TedsInterface->UnregisterQuery(Observer);

				if (TestNotEqual(TEXT("The observer should have added a statistic"), Stat, InvalidRowHandle))
				{
					Track(Stat);
					TestTrue(TEXT("The row should hold the statistic"), IsStat(Stat));
					TestEqual(TEXT("The statistic should carry its name"), GetStatName(Stat), FName("Observed"));
					TestTrue(TEXT("The statistic should be below its parent"), GetStatParent(Stat) == Root);
					const FStatCountColumn* CountColumn = TedsInterface->GetColumn<FStatCountColumn>(Stat);
					if (TestNotNull(TEXT("The statistic should carry its value"), CountColumn))
					{
						TestEqual(TEXT("The value should match"), CountColumn->Count, int64(5));
					}
				}
			});
		});
	}
} // namespace UE::Editor::DataStorage::Tests

#undef LOCTEXT_NAMESPACE

#endif // WITH_TESTS
