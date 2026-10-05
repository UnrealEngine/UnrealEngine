// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Algo/Transform.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/Guid.h"
#include "Templates/UniquePtr.h"
#include "TedsNavigationContextColumns.h"
#include "TedsNavigationContextController.h"
#include "TedsTypeInfo/Public/Elements/Columns/TedsTypeInfoColumns.h"

namespace UE::Editor::DataStorage::NavigationContext::Tests
{
	BEGIN_DEFINE_SPEC(FNavigationControllerSpec,
		"Editor.DataStorage.NavigationContext.NavigationController",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		/** Rows with a path column stand in for whatever the editor is actually navigating to. */
		const FName TargetTableName = TEXT("TestTable_NavigationControllerTargets");

		ICoreProvider* DataStorage = nullptr;
		TUniquePtr<FNavigationController> Controller;
		RowHandle ContextRow = InvalidRowHandle;
		TableHandle TargetTable = InvalidTableHandle;

		TArray<RowHandle> TargetRows;

		/**
		 * Location rows are shared across the whole editor, so every test works in its own
		 * path space to keep one test's locations from being handed to the next one.
		 */
		FGuid RunId;

		FString MakePath(const TCHAR* Name) const
		{
			return FString::Printf(TEXT("/NavigationControllerSpec/%s/%s"), *RunId.ToString(EGuidFormats::Digits), Name);
		}

		RowHandle AddTargetRowForPath(const FString& Path)
		{
			const RowHandle Row = DataStorage->AddRow(TargetTable, [this, &Path](RowHandle Row)
			{
				DataStorage->AddColumn(Row, FDataStorageTypeInfoObjectPathColumn
				{
					.ObjectPath = Path
				});
			});
			TargetRows.Add(Row);
			return Row;
		}

		/** Creates a navigable target row at this test's path for Name. */
		RowHandle AddTarget(const TCHAR* Name)
		{
			return AddTargetRowForPath(MakePath(Name));
		}

		RowHandle FindLocationForPath(const FString& Path) const
		{
			const RowHandle Target = DataStorage->LookupMappedRow(NavigationTargetMappingDomain, FMapKeyView(Path));
			if (DataStorage->IsRowAvailable(Target))
			{
				const RelationTypeHandle RelationHandle = DataStorage->FindRelationType(ViewedByRelationName);
				if (DataStorage->IsValidRelationType(RelationHandle))
				{
					return DataStorage->GetRelationObject(RelationHandle, Target);
				}		
			}
			return InvalidRowHandle;
		}

		/** The location row that navigating to Name resolves to, or InvalidRowHandle if it hasn't been visited yet. */
		RowHandle LocationOf(const TCHAR* Name) const
		{
			return FindLocationForPath(MakePath(Name));
		}

		TArray<RowHandle> GetLocations(RowHandle ViewScopeRow) const
		{
			TArray<RowHandle> Result;
			if (const FNavigationViewScopeColumn* Scope = DataStorage->GetColumn<FNavigationViewScopeColumn>(ViewScopeRow))
			{
				Algo::Transform(Scope->Locations, Result, [](const FTedsRowHandle& Handle) { return Handle.RowHandle; });
			}
			return Result;
		}

		RowHandle GetCurrentLocation(RowHandle ViewScopeRow) const
		{
			const FNavigationViewScopeColumn* Scope = DataStorage->GetColumn<FNavigationViewScopeColumn>(ViewScopeRow);
			return Scope ? Scope->CurrentLocation.RowHandle : InvalidRowHandle;
		}

		int32 GetHistoryLength() const
		{
			const FNavigationHistoryColumn* History = Controller->GetHistory();
			return History ? History->HistoryLength : INDEX_NONE;
		}

		void TestLocations(const TCHAR* What, RowHandle ViewScopeRow, TConstArrayView<RowHandle> Expected)
		{
			const TArray<RowHandle> Actual = GetLocations(ViewScopeRow);
			if (TestEqual(*FString::Printf(TEXT("%s: number of locations"), What), Actual.Num(), Expected.Num()))
			{
				for (int32 Index = 0; Index < Expected.Num(); ++Index)
				{
					TestEqual(*FString::Printf(TEXT("%s: location %i"), What, Index), Actual[Index], Expected[Index]);
				}
			}
		}

	END_DEFINE_SPEC(FNavigationControllerSpec)

	void FNavigationControllerSpec::Define()
	{
		BeforeEach([this]
		{
			RunId = FGuid::NewGuid();

			DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!TestNotNull(TEXT("Editor data storage"), DataStorage))
			{
				return;
			}

			TargetTable = DataStorage->FindTable(TargetTableName);
			if (TargetTable == InvalidTableHandle)
			{
				TargetTable = DataStorage->RegisterTable({ FDataStorageTypeInfoObjectPathColumn::StaticStruct() }, TargetTableName);
			}

			const TableHandle ContextTable = DataStorage->FindTable(NavigationContextTableName);
			if (!TestNotEqual(TEXT("Navigation history table is registered"), ContextTable, InvalidTableHandle))
			{
				return;
			}

			ContextRow = DataStorage->AddRow(ContextTable);
			Controller = MakeUnique<FNavigationController>(DataStorage, ContextRow);
		});

		AfterEach([this]
		{
			Controller.Reset();

			if (DataStorage)
			{
				// Removing the history row takes the view scopes it owns with it.
				if (DataStorage->IsRowAvailable(ContextRow))
				{
					DataStorage->RemoveRow(ContextRow);
				}
				
				const RelationTypeHandle RelationHandle = DataStorage->FindRelationType(ViewedByRelationName);
				
				for (RowHandle Row : TargetRows)
				{
					if (RelationHandle != InvalidRelationTypeHandle)
					{
						const RowHandle LocationRow = DataStorage->GetRelationObject(RelationHandle, Row);
						if (DataStorage->IsRowAvailable(LocationRow))
						{
							DataStorage->RemoveRow(LocationRow);
						}
					}
					DataStorage->RemoveRow(Row);
				}
			}

			TargetRows.Reset();
			ContextRow = InvalidRowHandle;
			TargetTable = InvalidTableHandle;
			DataStorage = nullptr;
		});

		Describe("A controller on a fresh history row", [this]
		{
			It("Finds the history column on its row", [this]
			{
				const FNavigationHistoryColumn* History = Controller->GetHistory();
				if (TestNotNull(TEXT("History column"), History))
				{
					TestEqual(TEXT("Current view scope"), History->Current.RowHandle, InvalidRowHandle);
					TestEqual(TEXT("History length"), History->HistoryLength, 0);
				}
			});

			It("Has no current view scope", [this]
			{
				TestEqual(TEXT("Current view scope row"), Controller->GetCurrentViewScopeRow(), InvalidRowHandle);
				TestNull(TEXT("Current view scope"), Controller->GetCurrentViewScope());
			});

			It("Cannot move through the history", [this]
			{
				TestFalse(TEXT("Can go back"), Controller->CanGoBack());
				TestFalse(TEXT("Can go forward"), Controller->CanGoForward());
				TestEqual(TEXT("Go back"), Controller->GoBack(), InvalidRowHandle);
				TestEqual(TEXT("Go forward"), Controller->GoForward(), InvalidRowHandle);
				TestEqual(TEXT("History length"), GetHistoryLength(), 0);
			});
		});

		Describe("NavigateTo", [this]
		{
			It("Creates a view scope holding the location of the target row", [this]
			{
				const RowHandle Target = AddTarget(TEXT("A"));

				const RowHandle ViewScope = Controller->NavigateTo({ .TargetRow = Target });

				TestNotEqual(TEXT("Returned view scope"), ViewScope, InvalidRowHandle);
				TestEqual(TEXT("Current view scope row"), Controller->GetCurrentViewScopeRow(), ViewScope);
				TestNotNull(TEXT("Current view scope"), Controller->GetCurrentViewScope());
				TestEqual(TEXT("History length"), GetHistoryLength(), 1);

				const RowHandle Location = LocationOf(TEXT("A"));
				TestNotEqual(TEXT("Location row"), Location, InvalidRowHandle);
				TestLocations(TEXT("View scope"), ViewScope, { Location });
				TestEqual(TEXT("Current location"), GetCurrentLocation(ViewScope), Location);
			});

			It("Records the path of the target on the location row", [this]
			{
				const RowHandle Target = AddTarget(TEXT("A"));
				Controller->NavigateTo({ .TargetRow = Target });

				const FNavigationPathColumn* Path = DataStorage->GetColumn<FNavigationPathColumn>(LocationOf(TEXT("A")));
				if (TestNotNull(TEXT("Path column"), Path))
				{
					TestEqual(TEXT("Full path"), Path->FullPath, MakePath(TEXT("A")));
					TestEqual(TEXT("Number of path segments"), Path->PathSegments.Num(), 3);
					TestEqual(TEXT("Last path segment"), Path->PathSegments.Last(), FString(TEXT("A")));
				}
			});

			It("Resolves a target row from a path when no target row is given", [this]
			{
				const RowHandle Target = AddTarget(TEXT("A"));

				const RowHandle ViewScope = Controller->NavigateTo({ .TargetPath = MakePath(TEXT("A")) });

				TestNotEqual(TEXT("Returned view scope"), ViewScope, InvalidRowHandle);
				TestLocations(TEXT("View scope"), ViewScope, { LocationOf(TEXT("A")) });
				TestTrue(TEXT("Target row is still available"), DataStorage->IsRowAvailable(Target));
			});

			It("Does nothing when the requested location is already current", [this]
			{
				const RowHandle Target = AddTarget(TEXT("A"));
				const RowHandle ViewScope = Controller->NavigateTo({ .TargetRow = Target });

				TestEqual(TEXT("Repeated navigation"), Controller->NavigateTo({ .TargetRow = Target }), ViewScope);
				TestEqual(TEXT("Current view scope row"), Controller->GetCurrentViewScopeRow(), ViewScope);
				TestEqual(TEXT("History length"), GetHistoryLength(), 1);
			});

			It("Accepts a location row as the target", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				const RowHandle Location = LocationOf(TEXT("A"));

				const RowHandle ViewScope = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });
				TestEqual(TEXT("Current location"), GetCurrentLocation(ViewScope), LocationOf(TEXT("B")));

				const RowHandle BackToFirst = Controller->NavigateTo({ .TargetRow = Location });
				TestNotEqual(TEXT("Returned view scope"), BackToFirst, InvalidRowHandle);
				TestEqual(TEXT("Current location"), GetCurrentLocation(BackToFirst), Location);
			});

			It("Appends the new location to the right of the current one", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				const RowHandle ViewScope = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });

				TestLocations(TEXT("View scope"), ViewScope, { LocationOf(TEXT("A")), LocationOf(TEXT("B")) });
				TestEqual(TEXT("Current location"), GetCurrentLocation(ViewScope), LocationOf(TEXT("B")));
				TestEqual(TEXT("History length"), GetHistoryLength(), 2);
			});

			It("Inserts the new location to the left of the current one", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				const RowHandle ViewScope = Controller->NavigateTo({
					.TargetRow = AddTarget(TEXT("B")),
					.Direction = EViewDirection::Left
				});

				TestLocations(TEXT("View scope"), ViewScope, { LocationOf(TEXT("B")), LocationOf(TEXT("A")) });
				TestEqual(TEXT("Current location"), GetCurrentLocation(ViewScope), LocationOf(TEXT("B")));
			});

			It("Drops the locations to the right of the current one when branching", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("C")) });

				// Re-select A within the scope, then navigate somewhere new from there.
				Controller->NavigateTo({ .TargetRow = LocationOf(TEXT("A")) });
				const RowHandle ViewScope = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("D")) });

				TestLocations(TEXT("View scope"), ViewScope, { LocationOf(TEXT("A")), LocationOf(TEXT("D")) });
				TestEqual(TEXT("Current location"), GetCurrentLocation(ViewScope), LocationOf(TEXT("D")));
			});

			It("Re-selecting a location in the scope keeps the location list intact", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });

				const RowHandle ViewScope = Controller->NavigateTo({ .TargetRow = LocationOf(TEXT("A")) });

				TestLocations(TEXT("View scope"), ViewScope, { LocationOf(TEXT("A")), LocationOf(TEXT("B")) });
				TestEqual(TEXT("Current location"), GetCurrentLocation(ViewScope), LocationOf(TEXT("A")));
				TestEqual(TEXT("History length"), GetHistoryLength(), 3);
			});

			It("Branches from RelativeTo when it is part of the current scope", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("C")) });

				const RowHandle ViewScope = Controller->NavigateTo({
					.TargetRow = AddTarget(TEXT("D")),
					.RelativeTo = LocationOf(TEXT("A"))
				});

				TestLocations(TEXT("View scope"), ViewScope, { LocationOf(TEXT("A")), LocationOf(TEXT("D")) });
				TestEqual(TEXT("Current location"), GetCurrentLocation(ViewScope), LocationOf(TEXT("D")));
			});

			It("Falls back to the current location when RelativeTo is not part of the current scope", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });

				// A location that exists but was never added to this scope.
				const RowHandle Stranger = GetLocationForTargetRow(DataStorage, AddTarget(TEXT("Stranger")));

				const RowHandle ViewScope = Controller->NavigateTo({
					.TargetRow = AddTarget(TEXT("C")),
					.RelativeTo = Stranger
				});

				TestLocations(TEXT("View scope"), ViewScope,
					{ LocationOf(TEXT("A")), LocationOf(TEXT("B")), LocationOf(TEXT("C")) });
			});

			It("Chains each new view scope onto the one it was navigated from", [this]
			{
				const RowHandle First = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				const RowHandle Second = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });

				const FNavigationHistoryLinkColumn* FirstLink = DataStorage->GetColumn<FNavigationHistoryLinkColumn>(First);
				const FNavigationHistoryLinkColumn* SecondLink = DataStorage->GetColumn<FNavigationHistoryLinkColumn>(Second);

				if (TestNotNull(TEXT("First link column"), FirstLink) && TestNotNull(TEXT("Second link column"), SecondLink))
				{
					TestEqual(TEXT("First has no previous"), FirstLink->Previous.RowHandle, InvalidRowHandle);
					TestEqual(TEXT("First points at second"), FirstLink->Next.RowHandle, Second);
					TestEqual(TEXT("Second points back at first"), SecondLink->Previous.RowHandle, First);
					TestEqual(TEXT("Second has no next"), SecondLink->Next.RowHandle, InvalidRowHandle);
				}
			});

			It("Broadcasts a change on the history row", [this]
			{
				const RowHandle Target = AddTarget(TEXT("A"));

				int32 BroadcastCount = 0;
				RowHandle BroadcastRow = InvalidRowHandle;

				FDelegateHandle DelegateHandle;
				if (FOnNavigationRowChangedColumn* ChangedColumn = DataStorage->GetColumn<FOnNavigationRowChangedColumn>(ContextRow))
				{
					DelegateHandle = ChangedColumn->OnRowChanged->AddLambda([&BroadcastCount, &BroadcastRow](RowHandle Row)
					{
						++BroadcastCount;
						BroadcastRow = Row;
					});
				}

				Controller->NavigateTo({ .TargetRow = Target });
				TestEqual(TEXT("Broadcast count"), BroadcastCount, 1);
				TestEqual(TEXT("Broadcast row"), BroadcastRow, ContextRow);

				// Navigating to where the controller already is doesn't count as a change.
				Controller->NavigateTo({ .TargetRow = Target });
				TestEqual(TEXT("Broadcast count after a no-op navigation"), BroadcastCount, 1);

				if (FOnNavigationRowChangedColumn* ChangedColumn = DataStorage->GetColumn<FOnNavigationRowChangedColumn>(ContextRow))
				{
					ChangedColumn->OnRowChanged->Remove(DelegateHandle);
				}
			});

			It("Reports an error when no target is given", [this]
			{
				AddExpectedErrorPlain(TEXT("Pushed an invalid target row into a navigation controller"),
					EAutomationExpectedErrorFlags::Contains, 1);

				TestEqual(TEXT("Returned view scope"), Controller->NavigateTo(), InvalidRowHandle);
				TestEqual(TEXT("Current view scope row"), Controller->GetCurrentViewScopeRow(), InvalidRowHandle);
				TestEqual(TEXT("History length"), GetHistoryLength(), 0);
			});

			It("Reports an error when the target path cannot be resolved", [this]
			{
				AddExpectedErrorPlain(TEXT("Could not get a target row from"),
					EAutomationExpectedErrorFlags::Contains, 1);

				TestEqual(TEXT("Returned view scope"),
					Controller->NavigateTo({ .TargetPath = MakePath(TEXT("NothingLivesHere")) }), InvalidRowHandle);
				TestEqual(TEXT("History length"), GetHistoryLength(), 0);
			});

			It("Reports an error when the target row has no path", [this]
			{
				AddExpectedErrorPlain(TEXT("Could not find a path for the target row"),
					EAutomationExpectedErrorFlags::Contains, 1);
				AddExpectedErrorPlain(TEXT("Could not derive a location for"),
					EAutomationExpectedErrorFlags::Contains, 1);

				// The history row is a perfectly valid row that simply carries no path to navigate to.
				TestEqual(TEXT("Returned view scope"),
					Controller->NavigateTo({ .TargetRow = ContextRow }), InvalidRowHandle);
				TestEqual(TEXT("History length"), GetHistoryLength(), 0);
			});
		});

		Describe("Moving through the history", [this]
		{
			It("Can go back but not forward after navigating twice", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });

				TestTrue(TEXT("Can go back"), Controller->CanGoBack());
				TestFalse(TEXT("Can go forward"), Controller->CanGoForward());
			});

			It("Goes back to the previous view scope", [this]
			{
				const RowHandle First = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				const RowHandle Second = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });

				TestEqual(TEXT("Go back"), Controller->GoBack(), First);
				TestEqual(TEXT("Current view scope row"), Controller->GetCurrentViewScopeRow(), First);
				TestEqual(TEXT("Current location"), GetCurrentLocation(First), LocationOf(TEXT("A")));
				TestFalse(TEXT("Can go back"), Controller->CanGoBack());
				TestTrue(TEXT("Can go forward"), Controller->CanGoForward());
				TestTrue(TEXT("Forward view scope is still available"), DataStorage->IsRowAvailable(Second));
			});

			It("Goes forward again to the newer view scope", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				const RowHandle Second = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });
				Controller->GoBack();

				TestEqual(TEXT("Go forward"), Controller->GoForward(), Second);
				TestEqual(TEXT("Current view scope row"), Controller->GetCurrentViewScopeRow(), Second);
				TestTrue(TEXT("Can go back"), Controller->CanGoBack());
				TestFalse(TEXT("Can go forward"), Controller->CanGoForward());
			});

			It("Walks the whole chain in both directions", [this]
			{
				const RowHandle First = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				const RowHandle Second = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });
				const RowHandle Third = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("C")) });

				TestEqual(TEXT("Back to the second"), Controller->GoBack(), Second);
				TestEqual(TEXT("Back to the first"), Controller->GoBack(), First);
				TestEqual(TEXT("Forward to the second"), Controller->GoForward(), Second);
				TestEqual(TEXT("Forward to the third"), Controller->GoForward(), Third);
			});

			It("Stays put at either end of the history", [this]
			{
				const RowHandle First = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });

				TestEqual(TEXT("Go back"), Controller->GoBack(), InvalidRowHandle);
				TestEqual(TEXT("Go forward"), Controller->GoForward(), InvalidRowHandle);
				TestEqual(TEXT("Current view scope row"), Controller->GetCurrentViewScopeRow(), First);
				TestEqual(TEXT("History length"), GetHistoryLength(), 1);
			});

			It("Moves HistoryLength along with the current view scope", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				TestEqual(TEXT("After one navigation"), GetHistoryLength(), 1);

				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });
				TestEqual(TEXT("After two navigations"), GetHistoryLength(), 2);

				Controller->GoBack();
				TestEqual(TEXT("After going back"), GetHistoryLength(), 1);

				Controller->GoForward();
				TestEqual(TEXT("After going forward"), GetHistoryLength(), 2);
			});

			It("Broadcasts a change on the history row", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });

				int32 BroadcastCount = 0;
				FDelegateHandle DelegateHandle;
				if (FOnNavigationRowChangedColumn* ChangedColumn = DataStorage->GetColumn<FOnNavigationRowChangedColumn>(ContextRow))
				{
					DelegateHandle = ChangedColumn->OnRowChanged->AddLambda([&BroadcastCount](RowHandle) { ++BroadcastCount; });
				}

				Controller->GoBack();
				TestEqual(TEXT("Broadcast count after going back"), BroadcastCount, 1);

				Controller->GoForward();
				TestEqual(TEXT("Broadcast count after going forward"), BroadcastCount, 2);

				// Running off the end of the history isn't a change.
				Controller->GoForward();
				TestEqual(TEXT("Broadcast count after a no-op"), BroadcastCount, 2);

				if (FOnNavigationRowChangedColumn* ChangedColumn = DataStorage->GetColumn<FOnNavigationRowChangedColumn>(ContextRow))
				{
					ChangedColumn->OnRowChanged->Remove(DelegateHandle);
				}
			});

			It("Truncates the forward history when navigating from an earlier view scope", [this]
			{
				const RowHandle First = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				const RowHandle Second = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });
				Controller->GoBack();

				const RowHandle Third = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("C")) });

				TestFalse(TEXT("Truncated view scope is available"), DataStorage->IsRowAvailable(Second));
				TestEqual(TEXT("Current view scope row"), Controller->GetCurrentViewScopeRow(), Third);
				TestTrue(TEXT("Can go back"), Controller->CanGoBack());
				TestFalse(TEXT("Can go forward"), Controller->CanGoForward());
				TestEqual(TEXT("History length"), GetHistoryLength(), 2);
				TestEqual(TEXT("Go back"), Controller->GoBack(), First);
			});

			It("Truncates every view scope ahead of the current one", [this]
			{
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("A")) });
				const RowHandle Second = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("B")) });
				const RowHandle Third = Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("C")) });

				Controller->GoBack();
				Controller->GoBack();
				Controller->NavigateTo({ .TargetRow = AddTarget(TEXT("D")) });

				TestFalse(TEXT("Second view scope is available"), DataStorage->IsRowAvailable(Second));
				TestFalse(TEXT("Third view scope is available"), DataStorage->IsRowAvailable(Third));
				TestFalse(TEXT("Can go forward"), Controller->CanGoForward());
			});
		});

		Describe("A controller that cannot reach its state", [this]
		{
			It("Does nothing without data storage", [this]
			{
				AddExpectedErrorPlain(TEXT("Navigation Controller has no data storage!"),
					EAutomationExpectedErrorFlags::Contains, 3);

				FNavigationController Detached(nullptr, InvalidRowHandle);

				TestNull(TEXT("History column"), Detached.GetHistory());
				TestEqual(TEXT("Current view scope row"), Detached.GetCurrentViewScopeRow(), InvalidRowHandle);
				TestFalse(TEXT("Can go back"), Detached.CanGoBack());
				TestFalse(TEXT("Can go forward"), Detached.CanGoForward());
				TestEqual(TEXT("Navigate to"), Detached.NavigateTo({ .TargetRow = 1 }), InvalidRowHandle);
				TestEqual(TEXT("Go back"), Detached.GoBack(), InvalidRowHandle);
				TestEqual(TEXT("Go forward"), Detached.GoForward(), InvalidRowHandle);
			});

			It("Does nothing when its row has no history column", [this]
			{
				AddExpectedErrorPlain(TEXT("No history column found!"),
					EAutomationExpectedErrorFlags::Contains, 1);

				const RowHandle Target = AddTarget(TEXT("A"));
				FNavigationController Misplaced(DataStorage, Target);

				TestNull(TEXT("History column"), Misplaced.GetHistory());
				TestEqual(TEXT("Current view scope row"), Misplaced.GetCurrentViewScopeRow(), InvalidRowHandle);
				TestFalse(TEXT("Can go back"), Misplaced.CanGoBack());
				TestEqual(TEXT("Navigate to"), Misplaced.NavigateTo({ .TargetRow = Target }), InvalidRowHandle);
				TestEqual(TEXT("Go back"), Misplaced.GoBack(), InvalidRowHandle);
				TestEqual(TEXT("Go forward"), Misplaced.GoForward(), InvalidRowHandle);
			});
		});
	}
} // namespace UE::Editor::DataStorage::NavigationContext::Tests

#endif // WITH_AUTOMATION_TESTS
