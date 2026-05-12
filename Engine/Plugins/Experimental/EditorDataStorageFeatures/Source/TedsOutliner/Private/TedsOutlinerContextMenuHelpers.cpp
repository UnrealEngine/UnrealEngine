// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsOutlinerContextMenuHelpers.h"

#include "EditorActorFolders.h"
#include "SceneOutlinerFwd.h"
#include "SSceneOutliner.h"
#include "Selection.h"
#include "TedsOutlinerFolderHelpers.h"
#include "TedsOutlinerItem.h"
#include "TedsOutlinerMode.h"
#include "TedsOutlinerModule.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowMergeNode.h"
#include "TedsRowQueryResultsNode.h"
#include "UnrealEdGlobals.h"
#include "ActorFolders/ActorFolderColumns.h"
#include "Context/TedsPickerContextUtil.h"
#include "Editor/UnrealEdEngine.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementFolderColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Widgets/SEverythingPicker.h"
#include "Framework/Application/SlateApplication.h"
#include "ScopedTransaction.h"
#include "ActorDesc/TedsActorDescColumns.h"
#include "HAL/PlatformApplicationMisc.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"

#define LOCTEXT_NAMESPACE "TedsOutlinerContextMenuHelpers"

namespace UE::Editor::Outliner::Helpers
{
	using namespace UE::Editor::DataStorage;

	namespace Private
	{
		static RowHandle GetRow(const FSceneOutlinerTreeItemPtr& Item)
		{
			if (Item.IsValid())
			{
				if (const FTedsOutlinerTreeItem* TedsItem = Item->CastTo<FTedsOutlinerTreeItem>())
				{
					return TedsItem->GetRowHandle();
				}
			}
			return InvalidRowHandle;
		}

		struct FTedsSelection
		{
			explicit FTedsSelection(const TArray<FSceneOutlinerTreeItemPtr>& InItems)
				: Items(InItems)
			{
			}

			int32 Num() const { return Items.Num(); }

			// Raw item access for loops that don't need TEDS filtering (e.g. root-object computation).
			const TArray<FSceneOutlinerTreeItemPtr>& GetItems() const { return Items; }

			int32 Count(TFunctionRef<bool(RowHandle)> Predicate) const
			{
				int32 NumMatching = 0;
				for (const FSceneOutlinerTreeItemPtr& Item : Items)
				{
					if (const RowHandle Row = GetRow(Item); Row != InvalidRowHandle && Predicate(Row))
					{
						++NumMatching;
					}
				}
				return NumMatching;
			}

			void ForEach(TFunctionRef<bool(RowHandle)> Predicate, TFunctionRef<void(RowHandle, const FSceneOutlinerTreeItemPtr&)> Func) const
			{
				for (const FSceneOutlinerTreeItemPtr& Item : Items)
				{
					if (const RowHandle Row = GetRow(Item); Row != InvalidRowHandle && Predicate(Row))
					{
						Func(Row, Item);
					}
				}
			}

		private:
			const TArray<FSceneOutlinerTreeItemPtr>& Items;
		};

		namespace Folder
		{

			static void AddHierarchySection(
				UToolMenu* InMenu,
				const FTedsSelection& Selection,
				ICoreProvider& Storage,
				TWeakPtr<SSceneOutliner> WeakOutliner,
				TWeakObjectPtr<UWorld> World)
			{
				FToolMenuSection& Section = InMenu->FindOrAddSection("Section");
				Section.Label = LOCTEXT("HierarchySectionName", "Hierarchy");

				auto IsFolderRow = [&Storage](RowHandle Row)
					{
						return Storage.HasColumns<FFolderCompatibilityColumn>(Row);
					};

				const int32 NumFolders = Selection.Count(IsFolderRow);
				const bool bSingleFolderSelected = (Selection.Num() == 1) && (NumFolders == 1);
				const bool bAllAreFolders = (Selection.Num() > 0) && (NumFolders == Selection.Num());

				if (bSingleFolderSelected)
				{
					FSceneOutlinerTreeItemPtr SelectedFolder;
					Selection.ForEach(IsFolderRow, [&SelectedFolder](RowHandle, const FSceneOutlinerTreeItemPtr& Item)
						{
							SelectedFolder = Item;
						});

					const FSlateIcon NewFolderIcon(FAppStyle::GetAppStyleSetName(), "SceneOutliner.NewFolderIcon");

					// Create Sub Folder
					Section.AddMenuEntry(
						"CreateSubFolder",
						LOCTEXT("CreateSubFolder", "Create Sub Folder"),
						FText(),
						NewFolderIcon,
						FUIAction(FExecuteAction::CreateLambda([SelectedFolder, WeakOutliner, World]()
							{
								ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
								if (!Storage)
								{
									return;
								}

								if (!World.IsValid())
								{
									return;
								}

								if (const TSharedPtr<SSceneOutliner> OutlinerPinned = WeakOutliner.Pin())
								{
									Helpers::CreateFolder(*Storage, *OutlinerPinned, *World, SelectedFolder);
								}
							})));

					// Duplicate Hierarchy
					Section.AddMenuEntry(
						"DuplicateFolderHierarchy",
						LOCTEXT("DuplicateFolderHierarchy", "Duplicate Hierarchy"),
						FText(),
						FSlateIcon(),
						FUIAction(
							FExecuteAction::CreateLambda([SelectedFolder, WeakOutliner, World]()
								{
									ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
									if (!Storage)
									{
										return;
									}

									if (!World.IsValid())
									{
										return;
									}

									if (const TSharedPtr<SSceneOutliner> OutlinerPinned = WeakOutliner.Pin())
									{
										const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "DuplicateFoldersHierarchy", "Duplicate Folders Hierarchy"));

										GEditor->SelectNone(/*bNoteSelectionChange*/ false, /*bDeselectBSPSurfs*/ true);
										Helpers::SelectDescendantActors(*OutlinerPinned, { SelectedFolder }, /*bSelectImmediateChildrenOnly*/ false);

										GUnrealEd->Exec(World.Get(), TEXT("DUPLICATE"));
									}
								}),
							FCanExecuteAction::CreateLambda([SelectedFolder]()
								{
									return GEditor != nullptr && GUnrealEd != nullptr && SelectedFolder != nullptr;
								})));
				}

				if (bAllAreFolders)
				{
					TArray<FSceneOutlinerTreeItemPtr> SelectedFolderItems;
					Selection.ForEach(IsFolderRow, [&SelectedFolderItems](RowHandle, const FSceneOutlinerTreeItemPtr& Item)
						{
							SelectedFolderItems.Add(Item);
						});

					Section.AddSubMenu(
						"SelectSubMenu",
						LOCTEXT("SelectSubmenu", "Select"),
						LOCTEXT("SelectSubmenu_Tooltip", "Select the contents of the current selection"),
						FNewToolMenuDelegate::CreateLambda([SelectedFolderItems, WeakOutliner](UToolMenu* InSubMenu)
							{
								FToolMenuSection& SubSection = InSubMenu->AddSection("Section");
								// Select Immediate Children
								SubSection.AddMenuEntry(
									"AddChildrenToSelection",
									LOCTEXT("AddChildrenToSelection", "Immediate Children"),
									LOCTEXT("AddChildrenToSelection_ToolTip", "Select all immediate children of the selected folders"),
									FSlateIcon(),
									FExecuteAction::CreateLambda([SelectedFolderItems, WeakOutliner]()
										{
											if (TSharedPtr<SSceneOutliner> OutlinerPinned = WeakOutliner.Pin())
											{
												Helpers::SelectDescendantActors(*OutlinerPinned, SelectedFolderItems, /*bSelectImmediateChildrenOnly*/ true);
											}
										}));

								// Select All Descendants
								SubSection.AddMenuEntry(
									"AddDescendantsToSelection",
									LOCTEXT("AddDescendantsToSelection", "All Descendants"),
									LOCTEXT("AddDescendantsToSelection_ToolTip", "Select all descendants of the selected folders"),
									FSlateIcon(),
									FExecuteAction::CreateLambda([SelectedFolderItems, WeakOutliner]()
										{
											if (TSharedPtr<SSceneOutliner> OutlinerPinned = WeakOutliner.Pin())
											{
												Helpers::SelectDescendantActors(*OutlinerPinned, SelectedFolderItems, /*bSelectImmediateChildrenOnly*/ false);
											}
										}));
							}));
				}
			}

			// Build the "Move To" submenu from TEDS folder rows rather than going through SSceneOutliner::FillFoldersSubMenu.
			static void AddMoveToSection(
				UToolMenu* InMenu,
				const FTedsSelection& Selection,
				ICoreProvider& Storage,
				TWeakPtr<SSceneOutliner> WeakOutliner,
				TWeakObjectPtr<UWorld> World)
			{
				// Determine the common root object across the full selection. Mixed roots produce an invalid root.
				FFolder::FRootObject TargetRoot = FFolder::GetInvalidRootObject();
				{
					TOptional<FFolder::FRootObject> Common;
					bool bMixed = false;
					for (const FSceneOutlinerTreeItemPtr& Item : Selection.GetItems())
					{
						if (!Item.IsValid())
						{
							continue;
						}
						const FFolder::FRootObject ItemRoot = Item->GetRootObject();
						if (!Common.IsSet())
						{
							Common = ItemRoot;
						}
						else if (Common.GetValue() != ItemRoot)
						{
							bMixed = true;
							break;
						}
					}
					if (!bMixed && Common.IsSet())
					{
						TargetRoot = Common.GetValue();
					}
				}

				if (!FFolder::IsRootObjectValid(TargetRoot))
				{
					return;
				}

				TArray<FSceneOutlinerTreeItemPtr> SelectedFolderItems;
				Selection.ForEach(
					[&Storage](RowHandle Row)
				{
					return Storage.HasColumns<FFolderCompatibilityColumn>(Row);
				},
				[&SelectedFolderItems](RowHandle, const FSceneOutlinerTreeItemPtr& Item)
				{
					SelectedFolderItems.Add(Item);
				});

				TArray<FSceneOutlinerTreeItemPtr> SelectedActorItems;
				Selection.ForEach(
					[&Storage](RowHandle Row)
				{
					return Storage.HasColumns<FTypedElementActorTag>(Row);
				},
				[&SelectedActorItems](RowHandle, const FSceneOutlinerTreeItemPtr& Item)
				{
					SelectedActorItems.Add(Item);
				});

				FToolMenuSection& MainSection = InMenu->FindOrAddSection(
					"MainSection",
					LOCTEXT("OutlinerSectionName", "Outliner"),
					FToolMenuInsert(NAME_None, EToolMenuInsertType::Last));
				MainSection.AddSubMenu(
					"MoveActorsTo",
					LOCTEXT("MoveActorsTo", "Move To"),
					LOCTEXT("MoveActorsTo_Tooltip", "Move selection to another folder"),
					FNewToolMenuDelegate::CreateLambda([WeakOutliner, TargetRoot, SelectedFolderItems, SelectedActorItems, World](UToolMenu* InSubMenu)
						{
							using namespace UE::Editor::DataStorage::Picker;
							using namespace UE::Editor::DataStorage::QueryStack;
							using namespace UE::Editor::DataStorage::Queries;

							ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
							if (!Storage)
							{
								return;
							}

							// Collect selected folders so the picker can exclude them and their descendants.
							// Matches SSceneOutliner::GatherInvalidMoveToDestinations.
							TArray<FFolder> ExcludedFolders;
							TArray<FFolder> ExcludedParentFolders;
							bool bSelectionHasRootItem = false;
							for (const FSceneOutlinerTreeItemPtr& Item : SelectedFolderItems)
							{
								if (const FTedsOutlinerTreeItem* TedsItem = Item.IsValid() ? Item->CastTo<FTedsOutlinerTreeItem>() : nullptr)
								{
									const RowHandle Row = TedsItem->GetRowHandle();
									if (const FFolderCompatibilityColumn* FolderColumn = Storage->GetColumn<FFolderCompatibilityColumn>(Row))
									{
										if (!FolderColumn->Folder.IsNone())
										{
											ExcludedFolders.Add(FolderColumn->Folder);

											if (FFolder ParentFolder = FolderColumn->Folder.GetParent(); !ParentFolder.IsNone())
											{
												ExcludedParentFolders.Add(ParentFolder);
											}
											else
											{
												bSelectionHasRootItem = true;
											}
										}
									}
								}
							}
							for (const FSceneOutlinerTreeItemPtr& Item : SelectedActorItems)
							{
								if (const FTedsOutlinerTreeItem* TedsItem = Item.IsValid() ? Item->CastTo<FTedsOutlinerTreeItem>() : nullptr)
								{
									const RowHandle Row = TedsItem->GetRowHandle();
									if (Storage->HasColumns<FTypedElementActorTag>(Row))
									{
										if (const FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(Row))
										{
											if (const AActor* Actor = Cast<AActor>(ObjectColumn->Object.Get()))
											{
												if (FFolder ActorFolder = Actor->GetFolder(); !ActorFolder.IsNone())
												{
													ExcludedParentFolders.Add(ActorFolder);
												}
												else
												{
													bSelectionHasRootItem = true;
												}
											}
										}
									}
								}
							}

							// Keep "Create New Folder" as a one-click entry above the picker for feature parity
							const FSlateIcon NewFolderIcon(FAppStyle::GetAppStyleSetName(), "SceneOutliner.NewFolderIcon");
							FToolMenuSection& NewSection = InSubMenu->AddSection("CreateNew");
							NewSection.AddMenuEntry(
								"CreateNew",
								LOCTEXT("CreateNew", "Create New Folder"),
								LOCTEXT("CreateNew_ToolTip", "Move to a new folder"),
								NewFolderIcon,
								FUIAction(FExecuteAction::CreateLambda([WeakOutliner, SelectedFolderItems, World]()
									{
										ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
										if (!Storage)
										{
											return;
										}

										if (!World.IsValid())
										{
											return;
										}

										if (const TSharedPtr<SSceneOutliner> OutlinerPinned = WeakOutliner.Pin())
										{
											Helpers::CreateFolderForSelection(*Storage, *OutlinerPinned, *World, SelectedFolderItems);
										}
									})));

							// Query available Folder options
							TSharedRef<FQueryNode> QueryNode = MakeShared<FQueryNode>(*Storage,
								Select()
								.ReadOnly<FFolderCompatibilityColumn>()
								.Where()
								.All<FFolderTag>()
								.None<FHideRowFromUITag>()
								.Compile());
							TSharedRef<FRowQueryResultsNode> ResultsNode = MakeShared<FRowQueryResultsNode>(*Storage, QueryNode);
							TSharedPtr<FRowFilterNode> FilterNode = MakeShared<FRowFilterNode>(Storage, ResultsNode.ToSharedPtr(),
								[TargetRoot, ExcludedFolders, ExcludedParentFolders](TConstQueryContext<CurrentRowInfo> , const FFolderCompatibilityColumn& FolderColumn)
								{
									if (FolderColumn.Folder.IsNone() || FolderColumn.Folder.GetRootObject() != TargetRoot)
									{
										return false;
									}
									for (const FFolder& Excluded : ExcludedFolders)
									{
										if (FolderColumn.Folder == Excluded || FolderColumn.Folder.IsChildOf(Excluded))
										{
											return false;
										}
									}
									for (const FFolder& Excluded : ExcludedParentFolders)
									{
										if (FolderColumn.Folder == Excluded)
										{
											return false;
										}
									}
									return true;
								});

							// For parity, display the World object for a root drop but only when no selected item is already at the root level
							TSharedPtr<IRowNode> MergedNode = FilterNode;
							if (!bSelectionHasRootItem)
							{
								TSharedRef<FQueryNode> WorldQueryNode = MakeShared<FQueryNode>(*Storage,
									Select()
									.ReadOnly<FTypedElementUObjectColumn>()
									.Where()
									.All<FWorldTag>()
									.Compile());
								TSharedRef<FRowQueryResultsNode> WorldResultsNode = MakeShared<FRowQueryResultsNode>(*Storage, WorldQueryNode);
								TSharedPtr<FRowFilterNode> WorldFilterNode = MakeShared<FRowFilterNode>(Storage, WorldResultsNode.ToSharedPtr(),
									[World](TConstQueryContext<CurrentRowInfo>, const FTypedElementUObjectColumn& ObjectColumn)
									{
										return ObjectColumn.Object.Get() == World.Get();
									});

								// Merge the World Filter before, so it's pinned on top
								const TSharedPtr<IRowNode> MergeInputs[] = { WorldFilterNode, FilterNode };
								MergedNode = MakeShared<FRowMergeNode>(MergeInputs, FRowMergeNode::EMergeApproach::Append);
							}

							const TSharedRef<SWidget> PickerWidget =
								SNew(SEverythingPicker)
								.MinDesiredWidth(200.f)
								.MaxDesiredHeight(400.f)
								.ShowTabLabelWhenSingle(false)
								+ SEverythingPicker::Context()
								.Label(LOCTEXT("MoveToFoldersTab", "Folders"))
								[
									SNew(SObjectReferenceContextView)
										.QueryStack(MergedNode)
										.HierarchyHandle(Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName))
										.SearchingEnabled(true)
										.Columns({ FTypedElementLabelColumn::StaticStruct() })
										.OnSelectionChanged(FOnSelectionChanged::CreateLambda(
											[WeakOutliner](RowHandle Row, ESelectInfo::Type)
											{
												ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
												if (!Storage)
												{
													return;
												}

												FFolder NewFolder = FFolder::GetInvalidFolder();

												// Allow only Folder and World rows
												if (const FFolderCompatibilityColumn* FolderColumn = Storage->GetColumn<FFolderCompatibilityColumn>(Row))
												{
													NewFolder = FolderColumn->Folder;
												}
												else if (!Storage->HasColumns<FWorldTag>(Row))
												{
													return;
												}

												// We can use the SSceneOutliner::MoveSelectionTo here
												if (TSharedPtr<SSceneOutliner> Outliner = WeakOutliner.Pin())
												{
													Outliner->MoveSelectionTo(NewFolder);
												}
												FSlateApplication::Get().DismissAllMenus();
											}))
								];

							FToolMenuSection& PickerSection = InSubMenu->AddSection("MoveToPickerSection", LOCTEXT("ExistingFolders", "Existing:"));
							PickerSection.AddEntry(FToolMenuEntry::InitWidget("MoveToPicker", PickerWidget, FText::GetEmpty()));
						}));
			}

			static void AddActorEditorContextSection(
				UToolMenu* InMenu,
				const FTedsSelection& Selection,
				ICoreProvider& Storage,
				TWeakPtr<SSceneOutliner> WeakOutliner,
				TWeakObjectPtr<UWorld> World)
			{
				FToolMenuSection& EditorContextSection = InMenu->FindOrAddSection("ActorEditorContextSection", LOCTEXT("ActorEditorContextSectionName", "Actor Editor Context"));

				auto IsFolderRow = [&Storage](RowHandle Row)
					{
						return Storage.HasColumns<FFolderCompatibilityColumn>(Row);
					};

				const bool bSingleFolderSelected = (Selection.Num() == 1) && (Selection.Count(IsFolderRow) == 1);
				if (bSingleFolderSelected)
				{
					RowHandle SingleFolderRow = InvalidRowHandle;
					Selection.ForEach(IsFolderRow, [&SingleFolderRow](RowHandle Row, const FSceneOutlinerTreeItemPtr&)
						{
							SingleFolderRow = Row;
						});

					EditorContextSection.AddMenuEntry(
						"MakeCurrentFolder",
						LOCTEXT("MakeCurrentFolder", "Make Current Folder"),
						FText(),
						FSlateIcon(),
						FUIAction(
							FExecuteAction::CreateLambda([SingleFolderRow, World]()
								{
									if (!World.IsValid())
									{
										return;
									}

									ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
									if (!Storage)
									{
										return;
									}
									const FFolderCompatibilityColumn* FolderColumn = Storage->GetColumn<FFolderCompatibilityColumn>(SingleFolderRow);
									if (!FolderColumn)
									{
										return;
									}

									const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "MakeCurrentActorFolder", "Make Current Actor Folder"));
									FActorFolders::Get().SetActorEditorContextFolder(*World, FolderColumn->Folder);
								}),
							FCanExecuteAction::CreateLambda([SingleFolderRow, World]()
								{
									if (!World.IsValid())
									{
										return false;
									}

									ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
									if (!Storage)
									{
										return false;
									}
									const FFolderCompatibilityColumn* FolderColumn = Storage->GetColumn<FFolderCompatibilityColumn>(SingleFolderRow);
									if (!FolderColumn)
									{
										return false;
									}

									return FActorFolders::Get().GetActorEditorContextFolder(*World) != FolderColumn->Folder;
								})));
				}

				EditorContextSection.AddMenuEntry(
					"ClearCurrentFolder",
					LOCTEXT("ClearCurrentFolder", "Clear Current Folder"),
					FText(),
					FSlateIcon(),
					FUIAction(
						FExecuteAction::CreateLambda([WeakOutliner, World]()
							{
								if (!World.IsValid())
								{
									return;
								}
								ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
								if (!Storage)
								{
									return;
								}
								if (TSharedPtr<SSceneOutliner> Outliner = WeakOutliner.Pin())
								{
									const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "ClearCurrentActorFolder", "Clear Current Actor Folder"));
									FActorFolders::Get().SetActorEditorContextFolder(*World, FFolder::GetWorldRootFolder(World.Get()));
								}
							}),
						FCanExecuteAction::CreateLambda([World]()
							{
								if (!World.IsValid())
								{
									return false;
								}
								ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
								if (!Storage)
								{
									return false;
								}

								return !FActorFolders::Get().GetActorEditorContextFolder(*World).IsNone();
							})));
			}
		} // namespace Folder

		namespace ActorDesc
		{
			static const FWorldPartitionActorDescInstance* ResolveActorDescInstance(DataStorage::RowHandle Row)
			{
				using namespace UE::Editor::DataStorage;

				ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				if (!Storage)
				{
					return nullptr;
				}
				if (const FWorldPartitionHandleColumn* HandleCol = Storage->GetColumn<FWorldPartitionHandleColumn>(Row))
				{
					return *HandleCol->Handle;
				}
				return nullptr;
			}

			static void FocusActorBoundsForRow(DataStorage::RowHandle Row)
			{
				if (const FWorldPartitionActorDescInstance* DescInstance = ResolveActorDescInstance(Row))
				{
					const FBox EditorBounds = DescInstance->GetEditorBounds();
					if (EditorBounds.IsValid && GEditor)
					{
						const bool bActiveViewportOnly = true;
						GEditor->MoveViewportCamerasToBox(EditorBounds, bActiveViewportOnly, 0.5f);
					}
				}
			}

			static void CopyActorFilePathToClipboardForRow(DataStorage::RowHandle Row)
			{
				if (const FWorldPartitionActorDescInstance* DescInstance = ResolveActorDescInstance(Row))
				{
					FString PackageFilename;
					if (FPackageName::TryConvertLongPackageNameToFilename(
						DescInstance->GetActorPackage().ToString(),
						PackageFilename,
						FPackageName::GetAssetPackageExtension()))
					{
						FString Result = FPaths::ConvertRelativePathToFull(PackageFilename);
						FPaths::MakePlatformFilename(Result);
						FPlatformApplicationMisc::ClipboardCopy(*Result);
					}
				}
			}
		} // namespace ActorDesc
	} // namespace Private

	static void FillFolderContextMenuSection(
		UToolMenu* InMenu,
		const Private::FTedsSelection& Selection,
		ICoreProvider& Storage,
		TWeakPtr<SSceneOutliner> WeakOutliner,
		TWeakObjectPtr<UWorld> World)
	{
		if (Selection.Num() == 0)
		{
			FToolMenuSection& Section = InMenu->FindOrAddSection("Section");
			Section.Label = LOCTEXT("HierarchySectionName", "Hierarchy");

			const FSlateIcon NewFolderIcon(FAppStyle::GetAppStyleSetName(), "SceneOutliner.NewFolderIcon");
			Section.AddMenuEntry(
				"CreateFolder",
				LOCTEXT("CreateFolder", "Create Folder"),
				LOCTEXT("CreateFolderTooltip", "Create Folder"),
				NewFolderIcon,
				FUIAction(FExecuteAction::CreateLambda([WeakOutliner, World]()
				{
					ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
					if (!Storage)
					{
						return;
					}
					if (!World.IsValid())
					{
						return;
					}
					if (const TSharedPtr<SSceneOutliner> OutlinerPinned = WeakOutliner.Pin())
					{
						Helpers::CreateFolder(*Storage, *OutlinerPinned, *World);
					}
				})));
			return;
		}

		Private::Folder::AddHierarchySection(InMenu, Selection, Storage, WeakOutliner, World);
		Private::Folder::AddMoveToSection(InMenu, Selection, Storage, WeakOutliner, World);
		Private::Folder::AddActorEditorContextSection(InMenu, Selection, Storage, WeakOutliner, World);
	}

	static void FillActorDescContextMenuSection(
		UToolMenu* InMenu,
		const Private::FTedsSelection& Selection,
		ICoreProvider& Storage,
		TWeakPtr<SSceneOutliner> WeakOutliner,
		TWeakObjectPtr<UWorld> World)
	{
		// TODO: Implement actor desc (unloaded actor) context menu entries.
		// Use  to guard,
		// then Selection.ForEach([&Storage](RowHandle Row) { return Storage.HasColumns<FActorDescTag>(Row); }, ...) to iterate.

		const int32 Count = Selection.Count([&Storage](RowHandle Row)
			{
				return Storage.HasColumns<FActorDescTag>(Row);
			});

		if (Count == 0)
		{
			return;
		}

		if (Selection.Num() == 1)
		{
			FSceneOutlinerTreeItemPtr SelectedItem = Selection.GetItems()[0];

			FToolMenuSection& Section = InMenu->FindOrAddSection("Section");
			Section.AddMenuEntry(
				"FocusActorBounds",
				LOCTEXT("FocusActorBounds", "Focus Actor Bounds"),
				FText(),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([SelectedItem]()
					{
						Private::ActorDesc::FocusActorBoundsForRow(Private::GetRow(SelectedItem));
					})));

			Section.AddMenuEntry(
				"CopyActorFilePath",
				LOCTEXT("CopyActorFilePath", "Copy Actor File Path"),
				LOCTEXT("CopyActorFilePathTooltip", "Copy the file path where this actor is saved"),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
				FUIAction(FExecuteAction::CreateLambda([SelectedItem]()
					{
						Private::ActorDesc::CopyActorFilePathToClipboardForRow(Private::GetRow(SelectedItem));
					})));
		}
		else
		{
			
		}
	}

	

	void BuildTedsOutlinerContextMenu(UToolMenu* InMenu, TWeakObjectPtr<UWorld> World)
	{
		const UTedsOutlinerMenuContext* TedsContext = InMenu->FindContext<UTedsOutlinerMenuContext>();
		if (!TedsContext || !TedsContext->OwningSceneOutliner)
		{
			return;
		}

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!Storage)
		{
			return;
		}

		SSceneOutliner& Outliner = *TedsContext->OwningSceneOutliner;
		const TArray<FSceneOutlinerTreeItemPtr> Items = Outliner.GetTree().GetSelectedItems();
		const Private::FTedsSelection Selection(Items);
		const TWeakPtr<SSceneOutliner> WeakOutliner = StaticCastSharedRef<SSceneOutliner>(Outliner.AsShared());

		FillFolderContextMenuSection(InMenu, Selection, *Storage, WeakOutliner, World);
		FillActorDescContextMenuSection(InMenu, Selection, *Storage, WeakOutliner, World);
	}

} // namespace UE::Editor::Outliner::Helpers

#undef LOCTEXT_NAMESPACE
