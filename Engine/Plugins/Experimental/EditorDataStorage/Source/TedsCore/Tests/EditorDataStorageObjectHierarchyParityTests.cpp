// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

#if WITH_TESTS

#include "Containers/Ticker.h"
#include "Misc/AutomationTest.h"

/**
 * Parity tests between the Legacy and the Relations hierarchy backends, written for moving EditorObjectHierarchy to Relations.
 * Every scenario runs on two hierarchies registered the same way as EditorObjectHierarchy (bEnableParentChangedColumn = true), one
 * per backend. Each run records a trace of what the Hierarchy API reports, with rows replaced by symbolic names, and the traces of
 * the two backends are compared. Scenarios where the backends are known to differ on purpose check each backend separately and say
 * why.
 */
namespace UE::Editor::DataStorage::Tests::ObjectHierarchyParity
{
	static const FName ParityTableName = TEXT("TestTable_ObjectHierarchyParity");
	static const FName ParityMappingDomain = TEXT("TedsObjectHierarchyParity");

	struct FBackendFixture
	{
		FString BackendName;
		FHierarchyRegistrationParams::EBackend Backend = FHierarchyRegistrationParams::EBackend::Legacy;
		FHierarchyHandle Hierarchy;
		FName HierarchyName;
		const UScriptStruct* ParentChangedColumn = nullptr;
		QueryHandle StampObserver = InvalidQueryHandle;
		QueryHandle ParentLookupQuery = InvalidQueryHandle;
		QueryHandle DeferredSetParentQuery = InvalidQueryHandle;

		TMap<RowHandle, FString> Names;
		TArray<RowHandle> OwnedRows;
		// Rows that got the parent-changed column, in the order the observer saw them, with the frame it happened in.
		TArray<TPair<RowHandle, uint64>> Stamps;
		TArray<FString> Trace;

		FString Name(RowHandle Row) const
		{
			if (Row == InvalidRowHandle)
			{
				return TEXT("-");
			}
			const FString* Found = Names.Find(Row);
			return Found ? *Found : FString(TEXT("?"));
		}
	};

	struct FScenarioRunner
	{
		ICoreProvider* Storage = nullptr;
		TableHandle Table = InvalidTableHandle;
		uint64 NextMapKey = 1;

		RowHandle AddRow(FBackendFixture& Fixture, const TCHAR* Name)
		{
			const RowHandle Row = Storage->AddRow(Table);
			Fixture.Names.Add(Row, Name);
			Fixture.OwnedRows.Add(Row);
			return Row;
		}

		RowHandle ReserveRow(FBackendFixture& Fixture, const TCHAR* Name)
		{
			const RowHandle Row = Storage->ReserveRow();
			Fixture.Names.Add(Row, Name);
			Fixture.OwnedRows.Add(Row);
			return Row;
		}

		void Record(FBackendFixture& Fixture, const FString& Line) const
		{
			Fixture.Trace.Add(Line);
		}

		void RecordParents(FBackendFixture& Fixture, const TCHAR* Label, TConstArrayView<RowHandle> Rows) const
		{
			TArray<FString> Parts;
			for (RowHandle Row : Rows)
			{
				Parts.Add(FString::Printf(TEXT("%s<-%s"), *Fixture.Name(Row), *Fixture.Name(Storage->GetParentRow(Fixture.Hierarchy, Row))));
			}
			Record(Fixture, FString::Printf(TEXT("%s parents: %s"), Label, *FString::Join(Parts, TEXT(" "))));
		}

		void RecordTree(FBackendFixture& Fixture, const TCHAR* Label, RowHandle Root, bool bSortSiblings = false) const
		{
			TArray<FString> PreOrder;
			Storage->WalkDepthFirst(Fixture.Hierarchy, Root, [&PreOrder, &Fixture](const ICoreProvider&, RowHandle Owner, RowHandle Target)
				{
					PreOrder.Add(FString::Printf(TEXT("%s>%s"), *Fixture.Name(Owner), *Fixture.Name(Target)));
				}, ICoreProvider::ETraversalOrder::PreOrder);

			TArray<FString> PostOrder;
			Storage->WalkDepthFirst(Fixture.Hierarchy, Root, [&PostOrder, &Fixture](const ICoreProvider&, RowHandle Owner, RowHandle Target)
				{
					PostOrder.Add(FString::Printf(TEXT("%s>%s"), *Fixture.Name(Owner), *Fixture.Name(Target)));
				}, ICoreProvider::ETraversalOrder::PostOrder);

			TArray<FString> Children;
			Storage->IterateChildren(Fixture.Hierarchy, Root, [&Children, &Fixture](const ICoreProvider&, RowHandle Child)
				{
					Children.Add(Fixture.Name(Child));
					return true;
				});

			if (bSortSiblings)
			{
				// Sibling order after removals is storage-specific (TSet slot reuse vs. swap-remove), so only membership is compared.
				PreOrder.Sort();
				PostOrder.Sort();
				Children.Sort();
			}

			Record(Fixture, FString::Printf(TEXT("%s tree(%s): has-children=%d children=[%s] pre=[%s] post=[%s]"),
				Label, *Fixture.Name(Root), Storage->HasChildren(Fixture.Hierarchy, Root) ? 1 : 0,
				*FString::Join(Children, TEXT(",")), *FString::Join(PreOrder, TEXT(",")), *FString::Join(PostOrder, TEXT(","))));
		}

		void RecordStamps(FBackendFixture& Fixture, const TCHAR* Label)
		{
			TArray<FString> Stamped;
			for (const TPair<RowHandle, uint64>& Stamp : Fixture.Stamps)
			{
				Stamped.AddUnique(Fixture.Name(Stamp.Key));
			}
			Stamped.Sort();
			Record(Fixture, FString::Printf(TEXT("%s stamped=[%s]"), Label, *FString::Join(Stamped, TEXT(","))));
			Fixture.Stamps.Reset();
		}

		/** Parents of rows as seen through a query context, which is how processors and observers read them. */
		void RecordContextParents(FBackendFixture& Fixture, const TCHAR* Label) const
		{
			TArray<FString> Parts;
			Storage->RunQuery(Fixture.ParentLookupQuery, Queries::CreateDirectQueryCallbackBinding(
				[&Parts, &Fixture](IDirectQueryContext& Context, const RowHandle* Rows)
				{
					for (RowHandle Row : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
					{
						if (Fixture.Names.Contains(Row))
						{
							Parts.Add(FString::Printf(TEXT("%s<-%s"), *Fixture.Name(Row), *Fixture.Name(Context.GetParentRow(Row))));
						}
					}
				}));
			Parts.Sort();
			Record(Fixture, FString::Printf(TEXT("%s context-parents: %s"), Label, *FString::Join(Parts, TEXT(" "))));
		}

		/** Sets a parent through a query context, which pushes the deferred FSetParentCommand like processors and observers do. */
		void SetParentThroughContext(FBackendFixture& Fixture, RowHandle Target, RowHandle Parent) const
		{
			bool bIssued = false;
			Storage->RunQuery(Fixture.DeferredSetParentQuery, Queries::CreateDirectQueryCallbackBinding(
				[&bIssued, Target, Parent](IDirectQueryContext& Context, const RowHandle*)
				{
					if (!bIssued)
					{
						bIssued = true;
						Context.SetParentRow(Target, Parent);
					}
				}));
		}

		void Cleanup(FBackendFixture& Fixture) const
		{
			for (RowHandle Row : Fixture.OwnedRows)
			{
				if (Storage->IsRowAvailable(Row))
				{
					Storage->RemoveRow(Row);
				}
			}
			Fixture.OwnedRows.Reset();
			Fixture.Names.Reset();
			Fixture.Stamps.Reset();
			Fixture.Trace.Reset();
		}
	};

	/** A latent scenario: a list of steps, each run in its own frame after waiting the given number of frames. */
	struct FLatentSteps
	{
		struct FStep
		{
			int32 FramesBefore = 1;
			TFunction<void()> Run;
		};
		TArray<FStep> Steps;
		int32 Index = 0;
		int32 FramesLeft = 0;
	};
}

namespace UE::Editor::DataStorage::Tests
{
	using namespace UE::Editor::DataStorage::Tests::ObjectHierarchyParity;

	BEGIN_DEFINE_SPEC(TedsObjectHierarchyParityFixture, "TEDS.Hierarchy.ObjectHierarchy.Parity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		FScenarioRunner Runner;
		TSharedPtr<FBackendFixture> Legacy;
		TSharedPtr<FBackendFixture> Relations;
		void SetupFixture(TSharedPtr<FBackendFixture>& Fixture, FHierarchyRegistrationParams::EBackend Backend, const TCHAR* BackendName)
		{
			using namespace UE::Editor::DataStorage::Queries;

			Fixture = MakeShared<FBackendFixture>();
			Fixture->Backend = Backend;
			Fixture->BackendName = BackendName;
			Fixture->HierarchyName = FName(*FString::Printf(TEXT("TedsObjectHierarchyParity_%s"), BackendName));

			Fixture->Hierarchy = Runner.Storage->FindHierarchyByName(Fixture->HierarchyName);
			if (!Runner.Storage->IsValidHierarchyHandle(Fixture->Hierarchy))
			{
				// Same parameters as UTedsEditorHierarchyFactory uses for EditorObjectHierarchy.
				FHierarchyRegistrationParams Params{ .Name = Fixture->HierarchyName, .bEnableParentChangedColumn = true };
				Params.Backend = Backend;
				Fixture->Hierarchy = Runner.Storage->RegisterHierarchy(Params);
			}
			Fixture->ParentChangedColumn = Runner.Storage->GetParentChangedColumnType(Fixture->Hierarchy);

			FBackendFixture* RawFixture = Fixture.Get();
			Fixture->StampObserver = Runner.Storage->RegisterQuery(
				Select(
					*FString::Printf(TEXT("Parity test: record parent-changed (%s)"), BackendName),
					FObserver(FObserver::EEvent::Add, Fixture->ParentChangedColumn),
					[RawFixture](IQueryContext& Context, const RowHandle* Rows)
					{
						for (RowHandle Row : TConstArrayView<RowHandle>(Rows, Context.GetRowCount()))
						{
							RawFixture->Stamps.Emplace(Row, GFrameCounter);
						}
					})
				.Compile());

			Fixture->ParentLookupQuery = Runner.Storage->RegisterQuery(
				Select()
					.ReadOnly(FTestColumnF::StaticStruct())
				.AccessesHierarchy(Fixture->HierarchyName)
				.Compile());

			Fixture->DeferredSetParentQuery = Runner.Storage->RegisterQuery(
				Select()
					.ReadOnly(FTestColumnF::StaticStruct())
				.AccessesHierarchy(Fixture->HierarchyName)
				.Compile());
		}

		void TeardownFixture(TSharedPtr<FBackendFixture>& Fixture)
		{
			if (Fixture)
			{
				Runner.Cleanup(*Fixture);
				Runner.Storage->UnregisterQuery(Fixture->StampObserver);
				Runner.Storage->UnregisterQuery(Fixture->ParentLookupQuery);
				Runner.Storage->UnregisterQuery(Fixture->DeferredSetParentQuery);
				Fixture.Reset();
			}
		}

		/** Runs Scenario on both backends and checks the traces are identical. */
		void RunOnBothAndCompare(const TCHAR* What, TFunctionRef<void(FBackendFixture&)> Scenario)
		{
			Scenario(*Legacy);
			Scenario(*Relations);
			CompareTraces(What);
		}

		void CompareTraces(const TCHAR* What)
		{
			const FString LegacyTrace = FString::Join(Legacy->Trace, TEXT("\n"));
			const FString RelationsTrace = FString::Join(Relations->Trace, TEXT("\n"));
			AddInfo(FString::Printf(TEXT("[%s] Legacy trace:\n%s"), What, *LegacyTrace));
			AddInfo(FString::Printf(TEXT("[%s] Relations trace:\n%s"), What, *RelationsTrace));
			for (int32 Index = 0; Index < FMath::Max(Legacy->Trace.Num(), Relations->Trace.Num()); ++Index)
			{
				const FString L = Legacy->Trace.IsValidIndex(Index) ? Legacy->Trace[Index] : FString(TEXT("<missing>"));
				const FString R = Relations->Trace.IsValidIndex(Index) ? Relations->Trace[Index] : FString(TEXT("<missing>"));
				TestEqual(FString::Printf(TEXT("[%s] line %d matches between Legacy and Relations"), What, Index), R, L);
			}
		}

		/** Runs the steps one frame (or more) apart on the game thread, then calls Done. */
		void RunLatent(TSharedRef<FLatentSteps> Steps, const FDoneDelegate& Done)
		{
			Steps->Index = 0;
			Steps->FramesLeft = Steps->Steps.IsEmpty() ? 0 : Steps->Steps[0].FramesBefore;
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Steps, Done](float)
				{
					if (Steps->FramesLeft > 0)
					{
						--Steps->FramesLeft;
						return true;
					}
					if (Steps->Steps.IsValidIndex(Steps->Index))
					{
						Steps->Steps[Steps->Index].Run();
						++Steps->Index;
						if (Steps->Steps.IsValidIndex(Steps->Index))
						{
							Steps->FramesLeft = Steps->Steps[Steps->Index].FramesBefore;
							return true;
						}
					}
					Done.Execute();
					return false;
				}), 0.0f);
		}

	END_DEFINE_SPEC(TedsObjectHierarchyParityFixture)

	void TedsObjectHierarchyParityFixture::Define()
	{
		BeforeEach([this]()
		{
			Runner.Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			Runner.Table = Runner.Storage->FindTable(ParityTableName);
			if (Runner.Table == InvalidTableHandle)
			{
				Runner.Table = Runner.Storage->RegisterTable({ FTestColumnF::StaticStruct() }, ParityTableName);
			}
			SetupFixture(Legacy, FHierarchyRegistrationParams::EBackend::Legacy, TEXT("Legacy"));
			SetupFixture(Relations, FHierarchyRegistrationParams::EBackend::Relations, TEXT("Relations"));
		});

		AfterEach([this]()
		{
			TeardownFixture(Legacy);
			TeardownFixture(Relations);
		});

		It("Introspection: Relations returns no tag or data columns, but a parent-changed column", [this]()
		{
			TestNotNull("Legacy child tag", Runner.Storage->GetChildTagType(Legacy->Hierarchy));
			TestNotNull("Legacy parent tag", Runner.Storage->GetParentTagType(Legacy->Hierarchy));
			TestNotNull("Legacy hierarchy data", Runner.Storage->GetHierarchyDataColumnType(Legacy->Hierarchy));
			TestNull("Relations child tag", Runner.Storage->GetChildTagType(Relations->Hierarchy));
			TestNull("Relations parent tag", Runner.Storage->GetParentTagType(Relations->Hierarchy));
			TestNull("Relations hierarchy data", Runner.Storage->GetHierarchyDataColumnType(Relations->Hierarchy));
			TestNotNull("Legacy parent-changed column", Legacy->ParentChangedColumn);
			TestNotNull("Relations parent-changed column", Relations->ParentChangedColumn);
			TestNotNull("Legacy unresolved column", Runner.Storage->GetUnresolvedParentColumnType(Legacy->Hierarchy));
			TestNotNull("Relations unresolved column", Runner.Storage->GetUnresolvedParentColumnType(Relations->Hierarchy));
		});

		It("Set, change and clear parent: GetParentRow, HasChildren, IterateChildren and WalkDepthFirst match", [this]()
		{
			RunOnBothAndCompare(TEXT("topology"), [this](FBackendFixture& F)
			{
				// A
				// - B
				// - C
				//   - D
				//   - E
				// F
				const RowHandle A = Runner.AddRow(F, TEXT("A"));
				const RowHandle B = Runner.AddRow(F, TEXT("B"));
				const RowHandle C = Runner.AddRow(F, TEXT("C"));
				const RowHandle D = Runner.AddRow(F, TEXT("D"));
				const RowHandle E = Runner.AddRow(F, TEXT("E"));
				const RowHandle Fr = Runner.AddRow(F, TEXT("F"));
				Runner.Storage->SetParentRow(F.Hierarchy, B, A);
				Runner.Storage->SetParentRow(F.Hierarchy, C, A);
				Runner.Storage->SetParentRow(F.Hierarchy, D, C);
				Runner.Storage->SetParentRow(F.Hierarchy, E, C);

				const RowHandle All[] = { A, B, C, D, E, Fr };
				Runner.RecordParents(F, TEXT("built"), All);
				Runner.RecordTree(F, TEXT("built"), A);
				Runner.RecordTree(F, TEXT("built"), C);
				Runner.RecordTree(F, TEXT("built"), Fr);
				Runner.RecordTree(F, TEXT("built"), D);

				// Change parent of a subtree.
				Runner.Storage->SetParentRow(F.Hierarchy, C, Fr);
				Runner.RecordParents(F, TEXT("moved C under F"), All);
				Runner.RecordTree(F, TEXT("moved C under F"), A);
				Runner.RecordTree(F, TEXT("moved C under F"), Fr);

				// Same parent again is a no-op.
				Runner.Storage->SetParentRow(F.Hierarchy, C, Fr);
				Runner.RecordTree(F, TEXT("same parent"), Fr);

				// Clear.
				Runner.Storage->SetParentRow(F.Hierarchy, B, InvalidRowHandle);
				Runner.RecordParents(F, TEXT("cleared B"), All);
				Runner.RecordTree(F, TEXT("cleared B"), A);

				// Re-add children to a parent that lost all of them.
				Runner.Storage->SetParentRow(F.Hierarchy, B, A);
				Runner.Storage->SetParentRow(F.Hierarchy, D, A);
				Runner.RecordParents(F, TEXT("re-added"), All);
				Runner.RecordTree(F, TEXT("re-added"), A, /*bSortSiblings*/ true);
				Runner.RecordTree(F, TEXT("re-added"), Fr, true);

				// A parent that isn't a valid row clears the parent, on both backends.
				Runner.Storage->SetParentRow(F.Hierarchy, B, InvalidRowHandle);
				Runner.RecordParents(F, TEXT("parent invalid"), All);

				// Walking from rows that aren't in use reports nothing.
				Runner.RecordTree(F, TEXT("invalid root"), InvalidRowHandle);
			});
		});

		It("Parent destroyed: children are orphaned, grandchildren keep their parent, no cascade", [this]()
		{
			RunOnBothAndCompare(TEXT("parent destroyed"), [this](FBackendFixture& F)
			{
				const RowHandle A = Runner.AddRow(F, TEXT("A"));
				const RowHandle B = Runner.AddRow(F, TEXT("B"));
				const RowHandle C = Runner.AddRow(F, TEXT("C"));
				const RowHandle D = Runner.AddRow(F, TEXT("D"));
				Runner.Storage->SetParentRow(F.Hierarchy, B, A);
				Runner.Storage->SetParentRow(F.Hierarchy, C, A);
				Runner.Storage->SetParentRow(F.Hierarchy, D, C);

				Runner.Storage->RemoveRow(A);
				const RowHandle Survivors[] = { B, C, D };
				Runner.Record(F, FString::Printf(TEXT("assigned B=%d C=%d D=%d"),
					Runner.Storage->IsRowAssigned(B) ? 1 : 0, Runner.Storage->IsRowAssigned(C) ? 1 : 0, Runner.Storage->IsRowAssigned(D) ? 1 : 0));
				Runner.RecordParents(F, TEXT("after removing A"), Survivors);
				Runner.RecordTree(F, TEXT("after removing A"), C);
				Runner.RecordTree(F, TEXT("after removing A"), B);

				// Children of a destroyed parent can be parented again.
				Runner.Storage->SetParentRow(F.Hierarchy, B, C);
				Runner.RecordParents(F, TEXT("reparented B"), Survivors);
				Runner.RecordTree(F, TEXT("reparented B"), C, true);
			});
		});

		It("Moves between parents, then the old and the new parent destroyed", [this]()
		{
			// Repeated moves between parents, then the old and the new parent destroyed: the children of each parent have to follow the moves.
			RunOnBothAndCompare(TEXT("move then destroy parents"), [this](FBackendFixture& F)
			{
				const RowHandle P1 = Runner.AddRow(F, TEXT("P1"));
				const RowHandle P2 = Runner.AddRow(F, TEXT("P2"));
				const RowHandle P3 = Runner.AddRow(F, TEXT("P3"));
				const RowHandle A = Runner.AddRow(F, TEXT("A"));
				const RowHandle B = Runner.AddRow(F, TEXT("B"));
				const RowHandle C = Runner.AddRow(F, TEXT("C"));
				Runner.Storage->SetParentRow(F.Hierarchy, A, P1);
				Runner.Storage->SetParentRow(F.Hierarchy, B, P1);
				Runner.Storage->SetParentRow(F.Hierarchy, C, A);
				const RowHandle All[] = { P1, P2, P3, A, B, C };

				Runner.Storage->SetParentRow(F.Hierarchy, A, P2);
				Runner.RecordParents(F, TEXT("A moved to P2"), All);
				Runner.RecordTree(F, TEXT("A moved to P2"), P1, true);
				Runner.RecordTree(F, TEXT("A moved to P2"), P2, true);

				Runner.Storage->SetParentRow(F.Hierarchy, A, P3);
				Runner.Storage->SetParentRow(F.Hierarchy, B, P2);
				Runner.Storage->SetParentRow(F.Hierarchy, A, P2);
				Runner.RecordParents(F, TEXT("A via P3 back to P2, B to P2"), All);
				Runner.RecordTree(F, TEXT("A via P3 back to P2, B to P2"), P2, true);
				Runner.RecordTree(F, TEXT("A via P3 back to P2, B to P2"), P3, true);

				Runner.Storage->RemoveRow(P1);
				const RowHandle AfterP1[] = { P2, P3, A, B, C };
				Runner.RecordParents(F, TEXT("after removing the old parent P1"), AfterP1);
				Runner.RecordTree(F, TEXT("after removing the old parent P1"), P2, true);

				Runner.Storage->RemoveRow(P2);
				const RowHandle AfterP2[] = { P3, A, B, C };
				Runner.RecordParents(F, TEXT("after removing the new parent P2"), AfterP2);
				Runner.RecordTree(F, TEXT("after removing the new parent P2"), A, true);

				Runner.Storage->SetParentRow(F.Hierarchy, A, P3);
				Runner.Storage->SetParentRow(F.Hierarchy, B, A);
				Runner.Storage->SetParentRow(F.Hierarchy, B, P3);
				Runner.RecordParents(F, TEXT("A and B parented again"), AfterP2);
				Runner.RecordTree(F, TEXT("A and B parented again"), P3, true);
			});
		});

		It("Child destroyed: parent loses the child only", [this]()
		{
			RunOnBothAndCompare(TEXT("child destroyed"), [this](FBackendFixture& F)
			{
				const RowHandle A = Runner.AddRow(F, TEXT("A"));
				const RowHandle B = Runner.AddRow(F, TEXT("B"));
				const RowHandle C = Runner.AddRow(F, TEXT("C"));
				const RowHandle D = Runner.AddRow(F, TEXT("D"));
				Runner.Storage->SetParentRow(F.Hierarchy, B, A);
				Runner.Storage->SetParentRow(F.Hierarchy, C, A);
				Runner.Storage->SetParentRow(F.Hierarchy, D, C);

				Runner.Storage->RemoveRow(C);
				const RowHandle Survivors[] = { A, B, D };
				Runner.RecordParents(F, TEXT("after removing C"), Survivors);
				Runner.RecordTree(F, TEXT("after removing C"), A);

				Runner.Storage->RemoveRow(B);
				Runner.RecordTree(F, TEXT("after removing B"), A);
			});
		});

		It("ResolveHierarchy resolves unresolved parents that are mapped", [this]()
		{
			RunOnBothAndCompare(TEXT("ResolveHierarchy"), [this](FBackendFixture& F)
			{
				const RowHandle Child = Runner.AddRow(F, TEXT("Child"));
				const RowHandle Parent = Runner.AddRow(F, TEXT("Parent"));
				const FMapKey Key(static_cast<uint64>(Runner.NextMapKey++));
				Runner.Storage->SetUnresolvedParent(F.Hierarchy, Child, FMapKey(Key), ParityMappingDomain);
				const RowHandle Rows[] = { Child, Parent };
				Runner.RecordParents(F, TEXT("unmapped"), Rows);

				Runner.Storage->MapRow(ParityMappingDomain, FMapKey(Key), Parent);
				Runner.Storage->ResolveHierarchy(F.Hierarchy);
				Runner.RecordParents(F, TEXT("resolved"), Rows);
				Runner.RecordTree(F, TEXT("resolved"), Parent);
				const UScriptStruct* Unresolved = Runner.Storage->GetUnresolvedParentColumnType(F.Hierarchy);
				Runner.Record(F, FString::Printf(TEXT("unresolved column left=%d"), Runner.Storage->HasColumns(Child, TConstArrayView<const UScriptStruct*>({ Unresolved })) ? 1 : 0));
			});
		});

		It("Query-context GetParentRow reports the same parents as the direct API", [this]()
		{
			RunOnBothAndCompare(TEXT("context GetParentRow"), [this](FBackendFixture& F)
			{
				const RowHandle A = Runner.AddRow(F, TEXT("A"));
				const RowHandle B = Runner.AddRow(F, TEXT("B"));
				const RowHandle C = Runner.AddRow(F, TEXT("C"));
				Runner.Storage->SetParentRow(F.Hierarchy, B, A);
				Runner.Storage->SetParentRow(F.Hierarchy, C, B);
				Runner.RecordContextParents(F, TEXT("built"));
			});
		});

		It("Deep chain (depth 1000) and wide fan-out (10000 children) walk and iterate the same", [this]()
		{
			RunOnBothAndCompare(TEXT("stress shapes"), [this](FBackendFixture& F)
			{
				constexpr int32 Depth = 1000;
				TArray<RowHandle> Chain;
				Chain.Add(Runner.AddRow(F, TEXT("Chain0")));
				for (int32 Index = 1; Index < Depth; ++Index)
				{
					Chain.Add(Runner.AddRow(F, *FString::Printf(TEXT("Chain%d"), Index)));
					Runner.Storage->SetParentRow(F.Hierarchy, Chain[Index], Chain[Index - 1]);
				}
				int32 Visited = 0;
				int32 OrderErrors = 0;
				Runner.Storage->WalkDepthFirst(F.Hierarchy, Chain[0], [&Visited, &OrderErrors, &Chain](const ICoreProvider&, RowHandle, RowHandle Target)
					{
						OrderErrors += (Chain.IsValidIndex(Visited) && Chain[Visited] == Target) ? 0 : 1;
						++Visited;
					});
				Runner.Record(F, FString::Printf(TEXT("chain visited=%d order-errors=%d leaf-parent=%s"),
					Visited, OrderErrors, *F.Name(Runner.Storage->GetParentRow(F.Hierarchy, Chain.Last()))));

				constexpr int32 FanOut = 10000;
				const RowHandle Folder = Runner.AddRow(F, TEXT("Folder"));
				TArray<RowHandle> Children;
				for (int32 Index = 0; Index < FanOut; ++Index)
				{
					Children.Add(Runner.AddRow(F, *FString::Printf(TEXT("Leaf%d"), Index)));
					Runner.Storage->SetParentRow(F.Hierarchy, Children.Last(), Folder);
				}
				int32 Iterated = 0;
				int32 IterateOrderErrors = 0;
				Runner.Storage->IterateChildren(F.Hierarchy, Folder, [&Iterated, &IterateOrderErrors, &Children](const ICoreProvider&, RowHandle Child)
					{
						IterateOrderErrors += (Children.IsValidIndex(Iterated) && Children[Iterated] == Child) ? 0 : 1;
						++Iterated;
						return true;
					});
				Runner.Record(F, FString::Printf(TEXT("fan-out iterated=%d insertion-order-errors=%d"), Iterated, IterateOrderErrors));

				// Move half the leaves to the end of the chain.
				for (int32 Index = 0; Index < FanOut; Index += 2)
				{
					Runner.Storage->SetParentRow(F.Hierarchy, Children[Index], Chain.Last());
				}
				int32 FolderCount = 0;
				Runner.Storage->IterateChildren(F.Hierarchy, Folder, [&FolderCount](const ICoreProvider&, RowHandle) { ++FolderCount; return true; });
				int32 ChainCount = 0;
				Runner.Storage->WalkDepthFirst(F.Hierarchy, Chain[0], [&ChainCount](const ICoreProvider&, RowHandle, RowHandle) { ++ChainCount; });
				Runner.Record(F, FString::Printf(TEXT("after move: folder-children=%d chain-tree=%d"), FolderCount, ChainCount));
			});
		});

		LatentIt("Unresolved parent resolves on a later frame once the parent is mapped", EAsyncExecution::TaskGraphMainTick,
			[this](const FDoneDelegate& Done)
		{
			struct FState { RowHandle Child[2]; RowHandle Parent[2]; RowHandle Other[2]; uint64 Key = 0; };
			TSharedRef<FState> State = MakeShared<FState>();
			State->Key = Runner.NextMapKey++;
			TSharedRef<FLatentSteps> Steps = MakeShared<FLatentSteps>();
			FBackendFixture* Fixtures[2] = { Legacy.Get(), Relations.Get() };

			Steps->Steps.Add({ 0, [this, State, Fixtures]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					State->Child[I] = Runner.AddRow(F, TEXT("Child"));
					State->Parent[I] = Runner.AddRow(F, TEXT("Parent"));
					State->Other[I] = Runner.AddRow(F, TEXT("Other"));
					// Each backend gets its own key so the mapping can point at its own parent row.
					Runner.Storage->SetUnresolvedParent(F.Hierarchy, State->Child[I], FMapKey(static_cast<uint64>(State->Key * 2 + I)), ParityMappingDomain);
					const RowHandle Rows[] = { State->Child[I] };
					Runner.RecordParents(F, TEXT("frame0 unmapped"), Rows);
				}
			} });
			Steps->Steps.Add({ 2, [this, State, Fixtures]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					const RowHandle Rows[] = { State->Child[I] };
					Runner.RecordParents(F, TEXT("frame2 still unmapped"), Rows);
					Runner.Storage->MapRow(ParityMappingDomain, FMapKey(static_cast<uint64>(State->Key * 2 + I)), State->Parent[I]);
				}
			} });
			Steps->Steps.Add({ 3, [this, State, Fixtures]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					const RowHandle Rows[] = { State->Child[I] };
					Runner.RecordParents(F, TEXT("after mapping"), Rows);
					Runner.RecordTree(F, TEXT("after mapping"), State->Parent[I]);
					const UScriptStruct* Unresolved = Runner.Storage->GetUnresolvedParentColumnType(F.Hierarchy);
					Runner.Record(F, FString::Printf(TEXT("unresolved column left=%d"),
						Runner.Storage->HasColumns(State->Child[I], TConstArrayView<const UScriptStruct*>({ Unresolved })) ? 1 : 0));
					// An explicit SetParentRow after an unresolved parent wins, and later resolving doesn't undo it.
					Runner.Storage->SetUnresolvedParent(F.Hierarchy, State->Other[I], FMapKey(static_cast<uint64>(State->Key * 2 + 100 + I)), ParityMappingDomain);
					Runner.Storage->SetParentRow(F.Hierarchy, State->Other[I], State->Parent[I]);
					Runner.Storage->MapRow(ParityMappingDomain, FMapKey(static_cast<uint64>(State->Key * 2 + 100 + I)), State->Child[I]);
				}
			} });
			Steps->Steps.Add({ 3, [this, State, Fixtures, Done]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					const RowHandle Rows[] = { State->Other[I] };
					Runner.RecordParents(F, TEXT("explicit set after unresolved"), Rows);
				}
				CompareTraces(TEXT("unresolved, latent"));
			} });
			RunLatent(Steps, Done);
		});

		LatentIt("SetUnresolvedParent keeps the current parent until the resolve processor runs, even for a mapped parent", EAsyncExecution::TaskGraphMainTick,
			[this](const FDoneDelegate& Done)
		{
			struct FState
			{
				RowHandle Child[2]; RowHandle Current[2]; RowHandle Mapped[2];
				RowHandle Orphan[2]; RowHandle Fallback[2]; RowHandle Removed[2]; RowHandle Restored[2];
				uint64 Key = 0;
			};
			TSharedRef<FState> State = MakeShared<FState>();
			State->Key = Runner.NextMapKey++ + 2000;
			TSharedRef<FLatentSteps> Steps = MakeShared<FLatentSteps>();
			FBackendFixture* Fixtures[2] = { Legacy.Get(), Relations.Get() };
			auto MappedKey = [State](int32 I) { return FMapKey(static_cast<uint64>(State->Key * 4 + I)); };
			auto RemovedKey = [State](int32 I) { return FMapKey(static_cast<uint64>(State->Key * 4 + 2 + I)); };

			Steps->Steps.Add({ 0, [this, State, Fixtures, MappedKey, RemovedKey]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					State->Child[I] = Runner.AddRow(F, TEXT("Child"));
					State->Current[I] = Runner.AddRow(F, TEXT("Current"));
					State->Mapped[I] = Runner.AddRow(F, TEXT("Mapped"));
					Runner.Storage->SetParentRow(F.Hierarchy, State->Child[I], State->Current[I]);
					Runner.Storage->MapRow(ParityMappingDomain, MappedKey(I), State->Mapped[I]);
					Runner.Storage->SetUnresolvedParent(F.Hierarchy, State->Child[I], MappedKey(I), ParityMappingDomain);

					// A fallback parent is set, then the unresolved parent points at a row that is removed right after, as when the
					// parent of a row is deleted and its key may come back on undo.
					State->Orphan[I] = Runner.AddRow(F, TEXT("Orphan"));
					State->Fallback[I] = Runner.AddRow(F, TEXT("Fallback"));
					State->Removed[I] = Runner.AddRow(F, TEXT("Removed"));
					Runner.Storage->SetParentRow(F.Hierarchy, State->Orphan[I], State->Removed[I]);
					Runner.Storage->MapRow(ParityMappingDomain, RemovedKey(I), State->Removed[I]);
					Runner.Storage->SetParentRow(F.Hierarchy, State->Orphan[I], State->Fallback[I]);
					Runner.Storage->SetUnresolvedParent(F.Hierarchy, State->Orphan[I], RemovedKey(I), ParityMappingDomain);
					Runner.Storage->RemoveRowMapping(ParityMappingDomain, FMapKeyView(RemovedKey(I)));
					Runner.Storage->RemoveRow(State->Removed[I]);

					const RowHandle Rows[] = { State->Child[I], State->Orphan[I] };
					Runner.RecordParents(F, TEXT("same frame"), Rows);
				}
			} });
			Steps->Steps.Add({ 2, [this, State, Fixtures, RemovedKey]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					const RowHandle Rows[] = { State->Child[I], State->Orphan[I] };
					Runner.RecordParents(F, TEXT("after the resolve processor"), Rows);
					const UScriptStruct* Unresolved = Runner.Storage->GetUnresolvedParentColumnType(F.Hierarchy);
					Runner.Record(F, FString::Printf(TEXT("orphan keeps unresolved column=%d"),
						Runner.Storage->HasColumns(State->Orphan[I], TConstArrayView<const UScriptStruct*>({ Unresolved })) ? 1 : 0));

					State->Restored[I] = Runner.AddRow(F, TEXT("Restored"));
					Runner.Storage->MapRow(ParityMappingDomain, RemovedKey(I), State->Restored[I]);
				}
			} });
			Steps->Steps.Add({ 3, [this, State, Fixtures, Done]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					const RowHandle Rows[] = { State->Orphan[I] };
					Runner.RecordParents(F, TEXT("after the key is mapped again"), Rows);
				}
				CompareTraces(TEXT("SetUnresolvedParent, latent"));
			} });
			RunLatent(Steps, Done);
		});

		LatentIt("Reserved but not yet built rows: direct SetParentRow is kept until the rows are built", EAsyncExecution::TaskGraphMainTick,
			[this](const FDoneDelegate& Done)
		{
			struct FState { RowHandle ReservedParent[2]; RowHandle Child[2]; RowHandle ReservedChild[2]; RowHandle Parent[2]; };
			TSharedRef<FState> State = MakeShared<FState>();
			TSharedRef<FLatentSteps> Steps = MakeShared<FLatentSteps>();
			FBackendFixture* Fixtures[2] = { Legacy.Get(), Relations.Get() };

			Steps->Steps.Add({ 0, [this, State, Fixtures]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					State->ReservedParent[I] = Runner.ReserveRow(F, TEXT("ReservedParent"));
					State->Child[I] = Runner.AddRow(F, TEXT("Child"));
					State->ReservedChild[I] = Runner.ReserveRow(F, TEXT("ReservedChild"));
					State->Parent[I] = Runner.AddRow(F, TEXT("Parent"));
					Runner.Storage->SetParentRow(F.Hierarchy, State->Child[I], State->ReservedParent[I]);
					Runner.Storage->SetParentRow(F.Hierarchy, State->ReservedChild[I], State->Parent[I]);
					const RowHandle Rows[] = { State->Child[I], State->ReservedChild[I] };
					Runner.RecordParents(F, TEXT("set while reserved"), Rows);
					// Build the reserved rows in the same frame, like AddCompatibleObject does.
					Runner.Storage->AddRow(State->ReservedParent[I], Runner.Table);
					Runner.Storage->AddRow(State->ReservedChild[I], Runner.Table);
					Runner.Record(F, FString::Printf(TEXT("built ReservedParent=%d ReservedChild=%d"),
						Runner.Storage->IsRowAssigned(State->ReservedParent[I]) ? 1 : 0, Runner.Storage->IsRowAssigned(State->ReservedChild[I]) ? 1 : 0));
				}
			} });
			Steps->Steps.Add({ 3, [this, State, Fixtures]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					const RowHandle Rows[] = { State->Child[I], State->ReservedChild[I] };
					Runner.RecordParents(F, TEXT("after build"), Rows);
					Runner.RecordTree(F, TEXT("after build"), State->ReservedParent[I]);
					Runner.RecordTree(F, TEXT("after build"), State->Parent[I]);
				}
				CompareTraces(TEXT("reserved rows, direct"));
			} });
			RunLatent(Steps, Done);
		});

		LatentIt("Reserved parent set through a query context and through the resolve processor", EAsyncExecution::TaskGraphMainTick,
			[this](const FDoneDelegate& Done)
		{
			// Known Legacy drop path: both the deferred FSetParentCommand and the resolve processor accept a parent that is reserved but
			// not built, and then drop the link when the command runs. Relations keeps the parent pending instead. The trace of each
			// backend is logged; Relations must end up parented, Legacy is reported as-is.
			struct FState { RowHandle ReservedParent[2]; RowHandle ViaContext[2]; RowHandle ViaUnresolved[2]; uint64 Key = 0; };
			TSharedRef<FState> State = MakeShared<FState>();
			State->Key = Runner.NextMapKey++ + 1000;
			TSharedRef<FLatentSteps> Steps = MakeShared<FLatentSteps>();
			FBackendFixture* Fixtures[2] = { Legacy.Get(), Relations.Get() };

			Steps->Steps.Add({ 0, [this, State, Fixtures]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					State->ReservedParent[I] = Runner.ReserveRow(F, TEXT("ReservedParent"));
					State->ViaContext[I] = Runner.AddRow(F, TEXT("ViaContext"));
					State->ViaUnresolved[I] = Runner.AddRow(F, TEXT("ViaUnresolved"));
					Runner.SetParentThroughContext(F, State->ViaContext[I], State->ReservedParent[I]);
					Runner.Storage->MapRow(ParityMappingDomain, FMapKey(static_cast<uint64>(State->Key * 2 + I)), State->ReservedParent[I]);
					Runner.Storage->SetUnresolvedParent(F.Hierarchy, State->ViaUnresolved[I], FMapKey(static_cast<uint64>(State->Key * 2 + I)), ParityMappingDomain);
				}
			} });
			Steps->Steps.Add({ 2, [this, State, Fixtures]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					// The resolve processor has run at least once while the parent was still reserved.
					Runner.Storage->AddRow(State->ReservedParent[I], Runner.Table);
				}
			} });
			Steps->Steps.Add({ 3, [this, State, Fixtures]()
			{
				for (int32 I = 0; I < 2; ++I)
				{
					FBackendFixture& F = *Fixtures[I];
					const RowHandle Rows[] = { State->ViaContext[I], State->ViaUnresolved[I] };
					Runner.RecordParents(F, TEXT("after build"), Rows);
				}
				AddInfo(FString::Printf(TEXT("Legacy:\n%s"), *FString::Join(Legacy->Trace, TEXT("\n"))));
				AddInfo(FString::Printf(TEXT("Relations:\n%s"), *FString::Join(Relations->Trace, TEXT("\n"))));
				TestEqual(TEXT("Relations: query-context parent kept"), Runner.Storage->GetParentRow(Relations->Hierarchy, State->ViaContext[1]), State->ReservedParent[1]);
				TestEqual(TEXT("Relations: unresolved parent kept"), Runner.Storage->GetParentRow(Relations->Hierarchy, State->ViaUnresolved[1]), State->ReservedParent[1]);
			} });
			RunLatent(Steps, Done);
		});

		LatentIt("Parent-changed column is stamped on the same rows in the same frame", EAsyncExecution::TaskGraphMainTick,
			[this](const FDoneDelegate& Done)
		{
			struct FState
			{
				RowHandle A[2] = { InvalidRowHandle, InvalidRowHandle };
				RowHandle B[2] = { InvalidRowHandle, InvalidRowHandle };
				RowHandle C[2] = { InvalidRowHandle, InvalidRowHandle };
				RowHandle D[2] = { InvalidRowHandle, InvalidRowHandle };
				RowHandle P[2] = { InvalidRowHandle, InvalidRowHandle };
				uint64 StepFrame = 0;
			};
			TSharedRef<FState> State = MakeShared<FState>();
			TSharedRef<FLatentSteps> Steps = MakeShared<FLatentSteps>();
			FBackendFixture* Fixtures[2] = { Legacy.Get(), Relations.Get() };

			auto AddStep = [this, Steps, State, Fixtures](const TCHAR* Label, TFunction<void(int32, FBackendFixture&)> Action)
			{
				// Record the stamps of the previous step (the frame-end cleanup has run since), then do this step.
				FString LabelString(Label);
				Steps->Steps.Add({ 2, [this, State, Fixtures, LabelString, Action]()
				{
					for (int32 I = 0; I < 2; ++I)
					{
						FBackendFixture& F = *Fixtures[I];
						for (const TPair<RowHandle, uint64>& Stamp : F.Stamps)
						{
							Runner.Record(F, FString::Printf(TEXT("  stamp of %s in step frame: %d"), *F.Name(Stamp.Key), Stamp.Value == State->StepFrame ? 1 : 0));
						}
						Runner.RecordStamps(F, TEXT("previous step"));
					}
					State->StepFrame = GFrameCounter;
					for (int32 I = 0; I < 2; ++I)
					{
						FBackendFixture& F = *Fixtures[I];
						Runner.Record(F, FString::Printf(TEXT("step: %s"), *LabelString));
						Action(I, F);
					}
				} });
			};

			AddStep(TEXT("create rows"), [this, State](int32 I, FBackendFixture& F)
			{
				State->A[I] = Runner.AddRow(F, TEXT("A"));
				State->B[I] = Runner.AddRow(F, TEXT("B"));
				State->C[I] = Runner.AddRow(F, TEXT("C"));
				State->D[I] = Runner.AddRow(F, TEXT("D"));
				State->P[I] = Runner.AddRow(F, TEXT("P"));
			});
			AddStep(TEXT("set parents B,C under A; D under C"), [this, State](int32 I, FBackendFixture& F)
			{
				Runner.Storage->SetParentRow(F.Hierarchy, State->B[I], State->A[I]);
				Runner.Storage->SetParentRow(F.Hierarchy, State->C[I], State->A[I]);
				Runner.Storage->SetParentRow(F.Hierarchy, State->D[I], State->C[I]);
			});
			AddStep(TEXT("reparent B under P"), [this, State](int32 I, FBackendFixture& F)
			{
				Runner.Storage->SetParentRow(F.Hierarchy, State->B[I], State->P[I]);
			});
			AddStep(TEXT("same parent for B"), [this, State](int32 I, FBackendFixture& F)
			{
				Runner.Storage->SetParentRow(F.Hierarchy, State->B[I], State->P[I]);
			});
			AddStep(TEXT("clear B"), [this, State](int32 I, FBackendFixture& F)
			{
				Runner.Storage->SetParentRow(F.Hierarchy, State->B[I], InvalidRowHandle);
			});
			AddStep(TEXT("clear B again"), [this, State](int32 I, FBackendFixture& F)
			{
				Runner.Storage->SetParentRow(F.Hierarchy, State->B[I], InvalidRowHandle);
			});
			AddStep(TEXT("reparent through query context: B under C"), [this, State](int32 I, FBackendFixture& F)
			{
				Runner.SetParentThroughContext(F, State->B[I], State->C[I]);
			});
			AddStep(TEXT("destroy parent A (child C)"), [this, State](int32 I, FBackendFixture& F)
			{
				Runner.Storage->RemoveRow(State->A[I]);
			});
			AddStep(TEXT("destroy child D"), [this, State](int32 I, FBackendFixture& F)
			{
				Runner.Storage->RemoveRow(State->D[I]);
			});
			AddStep(TEXT("destroy parent C (child B)"), [this, State](int32 I, FBackendFixture& F)
			{
				Runner.Storage->RemoveRow(State->C[I]);
			});
			AddStep(TEXT("done"), [](int32, FBackendFixture&) {});
			Steps->Steps.Add({ 0, [this]() { CompareTraces(TEXT("parent-changed stamping")); } });
			RunLatent(Steps, Done);
		});
	}
}

#endif // WITH_TESTS
