// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicEventPickerMenu.h"

#include "ContentBrowserDataUtils.h"
#include "Editor.h"
#include "Engine/AssetManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleColors.h"
#include "SubsonicCoreLog.h"
#include "SubsonicEditorSubsystem.h"
#include "SubsonicEditorUserSettings.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SubsonicEventPickerMenu"

namespace UE::Subsonic::Editor
{
	namespace SubsonicEventPickerMenuPrivate
	{
		bool CollectionNameLess(const FSoftObjectPath& Left, const FSoftObjectPath& Right)
		{
			return Left.GetAssetName() < Right.GetAssetName();
		}

		// The Subsonic event collection asset icon, falling back to the generic folder icon if the plugin
		// style set is unavailable.
		const FSlateBrush* CollectionIcon()
		{
			if (const ISlateStyle* SubsonicStyle = FSlateStyleRegistry::FindSlateStyle("SubsonicStyle"))
			{
				if (const FSlateBrush* Brush = SubsonicStyle->GetBrush("SubsonicEditor.SubsonicEventCollection.Icon"))
				{
					return Brush;
				}
			}
			return FAppStyle::Get().GetBrush("Icons.FolderClosed");
		}

		// Content Browser folder label for a path segment, keyed on its real package path. Defers to the
		// Content Browser's own override logic, so mount roots relabel to match it exactly ("/Game" ->
		// "Content", "/Engine" -> engine content, plugin roots -> friendly name, honoring the user's Content
		// Browser settings). Deeper folders have no override and keep their literal directory name.
		FString FolderSegmentDisplayName(const FString& FolderPath, const FString& Segment)
		{
			const FText Override = ContentBrowserDataUtils::GetFolderItemDisplayNameOverride(
				FName(*FolderPath), Segment, /*bIsClassesFolder*/ false, /*bIsCookedPath*/ false);
			return Override.IsEmpty() ? Segment : Override.ToString();
		}

		// Content Browser folder-icon category, mirroring SAssetTreeItem's path-tree classification:
		// developer content, a plugin's own content root, or the default folder.
		enum class EFolderIconType : uint8
		{
			Default,
			Developer,
			PluginRoot
		};

		EFolderIconType ClassifyFolder(const FString& PackagePath)
		{
			if (PackagePath == TEXT("/Game/Developers") || PackagePath.StartsWith(TEXT("/Game/Developers/")))
			{
				return EFolderIconType::Developer;
			}

			// A mount root is a single path segment (no separator after the leading slash). Plugin mount
			// roots take the plugin-root icon; the project ("Game") and engine roots stay default.
			const FString RootName = PackagePath.RightChop(1);
			const bool bIsMountRoot = !RootName.IsEmpty() && !RootName.Contains(TEXT("/"));
			if (bIsMountRoot && RootName != TEXT("Game") && RootName != TEXT("Engine")
				&& IPluginManager::Get().FindPlugin(RootName).IsValid())
			{
				return EFolderIconType::PluginRoot;
			}

			return EFolderIconType::Default;
		}

		// Content Browser folder brush for a category + expansion state, falling back to the generic folder
		// icon if the Content Browser style set is unavailable.
		const FSlateBrush* FolderIcon(EFolderIconType IconType, bool bExpanded)
		{
			if (const ISlateStyle* ContentBrowserStyle = FSlateStyleRegistry::FindSlateStyle("ContentBrowser"))
			{
				const TCHAR* BrushName = bExpanded ? TEXT("ContentBrowser.AssetTreeFolderOpen") : TEXT("ContentBrowser.AssetTreeFolderClosed");
				switch (IconType)
				{
				case EFolderIconType::Developer:
					BrushName = bExpanded ? TEXT("ContentBrowser.AssetTreeFolderOpenDeveloper") : TEXT("ContentBrowser.AssetTreeFolderClosedDeveloper");
					break;
				case EFolderIconType::PluginRoot:
					BrushName = bExpanded ? TEXT("ContentBrowser.AssetTreeFolderOpenPluginRoot") : TEXT("ContentBrowser.AssetTreeFolderClosedPluginRoot");
					break;
				default:
					break;
				}
				if (const FSlateBrush* Brush = ContentBrowserStyle->GetBrush(BrushName))
				{
					return Brush;
				}
			}
			return FAppStyle::Get().GetBrush("Icons.FolderClosed");
		}
	} // namespace SubsonicEventPickerMenuPrivate

	void SSubsonicEventPickerMenu::Construct(const FArguments& InArgs)
	{
		OnEventPicked = InArgs._OnEventPicked;

		// Restore the grouping the user last chose (persisted in their per-project editor settings).
		if (const USubsonicEditorUserSettings* Settings = GetDefault<USubsonicEditorUserSettings>())
		{
			Organization = Settings->EventPickerOrganization;
		}

		if (USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr)
		{
			FavoritesChangedHandle = EditorSubsystem->GetOnFavoritesChangedDelegate().AddSP(this, &SSubsonicEventPickerMenu::BuildTree);
			RegistryChangedHandle = EditorSubsystem->GetOnCollectionRegistryChangedDelegate().AddSP(this, &SSubsonicEventPickerMenu::BuildTree);
		}

		ChildSlot
		[
			SNew(SBox)
			.WidthOverride(320.0f)
			.MaxDesiredHeight(400.0f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush("Menu.Background"))
				.Padding(2.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.0f, 6.0f, 8.0f, 2.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("PickerHeader", "Copy Existing Event..."))
						.TextStyle(FAppStyle::Get(), "SmallText")
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(6.0f, 2.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							SAssignNew(SearchBox, SSearchBox)
							.HintText(LOCTEXT("PickerSearchHint", "Search events"))
							.OnTextChanged(this, &SSubsonicEventPickerMenu::OnFilterTextChanged)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.0f, 0.0f, 0.0f, 0.0f)
						[
							SNew(SComboButton)
							.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
							.HasDownArrow(false)
							.ContentPadding(2.0f)
							.ForegroundColor(FSlateColor::UseForeground())
							.ToolTipText(LOCTEXT("PickerOrganizeToolTip", "Organize events by composition or by folder"))
							.OnGetMenuContent(this, &SSubsonicEventPickerMenu::BuildOrganizationMenu)
							.ButtonContent()
							[
								SNew(SImage)
								.Image(FAppStyle::Get().GetBrush("Icons.Filter"))
								.ColorAndOpacity(FSlateColor::UseForeground())
							]
						]
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					.Padding(2.0f)
					[
						SAssignNew(TreeView, STreeView<TSharedPtr<FPickerNode>>)
						.TreeItemsSource(&RootNodes)
						.SelectionMode(ESelectionMode::Single)
						.OnGetChildren(this, &SSubsonicEventPickerMenu::OnGetChildren)
						.OnGenerateRow(this, &SSubsonicEventPickerMenu::OnGenerateRow)
						.OnMouseButtonClick(this, &SSubsonicEventPickerMenu::OnNodeClicked)
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.0f, 6.0f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("NoEvents", "No events found"))
						.ColorAndOpacity(FStyleColors::Foreground)
						.Visibility_Lambda([this]()
						{
							return RootNodes.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
						})
					]
				]
			]
		];

		BuildTree();

		// Grab keyboard focus on the next frame, once the menu is shown, so typing filters immediately.
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SSubsonicEventPickerMenu::FocusSearchBox));
	}

	SSubsonicEventPickerMenu::~SSubsonicEventPickerMenu()
	{
		if (USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr)
		{
			EditorSubsystem->GetOnFavoritesChangedDelegate().Remove(FavoritesChangedHandle);
			EditorSubsystem->GetOnCollectionRegistryChangedDelegate().Remove(RegistryChangedHandle);
		}
	}

	void SSubsonicEventPickerMenu::BuildTree()
	{
		RootNodes.Reset();
		Collections.Reset();
		ChildrenByParent.Reset();
		VisitedCollections.Reset();
		PickerNodeBudget = 20000;
		bLoggedNodeBudget = false;

		USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		if (!EditorSubsystem)
		{
			if (TreeView)
			{
				TreeView->RequestTreeRefresh();
			}
			return;
		}

		// Snapshot the registry so the recursive build can look up parents and detect overrides.
		EditorSubsystem->ForEachCollection([this](const FSoftObjectPath& Path, const FSubsonicCollectionRegistryEntry& Entry)
		{
			Collections.Add(Path, Entry);
		});

		if (Organization == ESubsonicEventPickerOrganization::Folder)
		{
			BuildFolderNodes();
		}
		else
		{
			BuildCompositionNodes();
		}

		// Gather resolvable favorites under a Favorites header. A stale favorite (unknown collection or
		// event) is skipped rather than shown; ReconcileFavorites prunes it from disk on the next editor load.
		TArray<TSharedPtr<FPickerNode>> PinnedNodes;
		EditorSubsystem->ForEachFavorite([this, &PinnedNodes](const FSoftObjectPath& Collection, FName EventName)
		{
			const FSubsonicCollectionRegistryEntry* Entry = Collections.Find(Collection);
			if (!Entry || !Entry->LocalEvents.Contains(EventName))
			{
				return;
			}
			if (!MatchesFilter(Collection, EventName))
			{
				return;
			}

			TSharedRef<FPickerNode> Node = MakeShared<FPickerNode>();
			Node->Kind = FPickerNode::ENodeKind::Event;
			Node->Collection = Collection;
			Node->EventName = EventName;
			Node->bIsOverride = IsEventOverride(Collection, EventName);
			Node->bIsFavorite = true;
			PinnedNodes.Add(Node);
		});
		PinnedNodes.Sort([](const TSharedPtr<FPickerNode>& Left, const TSharedPtr<FPickerNode>& Right)
		{
			return Left->EventName.LexicalLess(Right->EventName);
		});

		if (PinnedNodes.Num() > 0)
		{
			TSharedRef<FPickerNode> FavoritesHeader = MakeShared<FPickerNode>();
			FavoritesHeader->Kind = FPickerNode::ENodeKind::Favorites;
			FavoritesHeader->Children = MoveTemp(PinnedNodes);
			RootNodes.Insert(FavoritesHeader, 0);
		}

		if (TreeView)
		{
			TreeView->RequestTreeRefresh();
			ExpandCollectionsRecursive(RootNodes);
		}
	}

	void SSubsonicEventPickerMenu::BuildCompositionNodes()
	{
		// Map each in-set parent to its derived collections and remember which collections have a parent.
		TSet<FSoftObjectPath> HasInSetParent;
		for (const TPair<FSoftObjectPath, FSubsonicCollectionRegistryEntry>& CollectionPair : Collections)
		{
			for (const FSoftObjectPath& Parent : CollectionPair.Value.Parents)
			{
				if (Collections.Contains(Parent))
				{
					ChildrenByParent.FindOrAdd(Parent).Add(CollectionPair.Key);
					HasInSetParent.Add(CollectionPair.Key);
				}
			}
		}

		// Roots have no in-set parent.
		TArray<FSoftObjectPath> Roots;
		for (const TPair<FSoftObjectPath, FSubsonicCollectionRegistryEntry>& CollectionPair : Collections)
		{
			if (!HasInSetParent.Contains(CollectionPair.Key))
			{
				Roots.Add(CollectionPair.Key);
			}
		}
		Roots.Sort(SubsonicEventPickerMenuPrivate::CollectionNameLess);

		for (const FSoftObjectPath& Root : Roots)
		{
			TSet<FSoftObjectPath> BranchAncestors;
			if (TSharedPtr<FPickerNode> Node = BuildCollectionNode(Root, FSoftObjectPath(), BranchAncestors))
			{
				RootNodes.Add(Node);
			}
		}

		// Seed any collection not reached from a natural root (a reference cycle with no acyclic entry, or a
		// disconnected component) as its own root, so its events are never silently dropped.
		TArray<FSoftObjectPath> AllPaths;
		Collections.GetKeys(AllPaths);
		AllPaths.Sort(SubsonicEventPickerMenuPrivate::CollectionNameLess);
		for (const FSoftObjectPath& Path : AllPaths)
		{
			if (!VisitedCollections.Contains(Path))
			{
				TSet<FSoftObjectPath> BranchAncestors;
				if (TSharedPtr<FPickerNode> Node = BuildCollectionNode(Path, FSoftObjectPath(), BranchAncestors))
				{
					RootNodes.Add(Node);
				}
			}
		}
	}

	void SSubsonicEventPickerMenu::BuildFolderNodes()
	{
		// Folder nodes keyed by their accumulated content path (for example "/Game/Audio"), created lazily
		// as each collection's directory chain is walked. Only directories on the path to a collection with
		// matching events are created, so empty directories never appear.
		TMap<FString, TSharedPtr<FPickerNode>> FoldersByPath;

		TArray<FSoftObjectPath> AllPaths;
		Collections.GetKeys(AllPaths);
		AllPaths.Sort([](const FSoftObjectPath& Left, const FSoftObjectPath& Right)
		{
			return Left.GetLongPackageName() < Right.GetLongPackageName();
		});

		for (const FSoftObjectPath& CollectionPath : AllPaths)
		{
			TSharedPtr<FPickerNode> CollectionNode = BuildFolderCollectionNode(CollectionPath);
			if (!CollectionNode)
			{
				continue;
			}

			const FString DirectoryPath = FPackageName::GetLongPackagePath(CollectionPath.GetLongPackageName());

			TArray<FString> Segments;
			DirectoryPath.ParseIntoArray(Segments, TEXT("/"), true);

			// AccumulatedPath keys folders by their real package path; AccumulatedDisplay is the Content
			// Browser-style label chain shown to the user (the "Game" mount root reads as "Content").
			FString AccumulatedPath;
			FString AccumulatedDisplay;
			TSharedPtr<FPickerNode> Parent;
			for (int32 SegmentIndex = 0; SegmentIndex < Segments.Num(); ++SegmentIndex)
			{
				const FString& Segment = Segments[SegmentIndex];
				AccumulatedPath += TEXT("/");
				AccumulatedPath += Segment;

				const FString DisplaySegment = SubsonicEventPickerMenuPrivate::FolderSegmentDisplayName(AccumulatedPath, Segment);
				if (!AccumulatedDisplay.IsEmpty())
				{
					AccumulatedDisplay += TEXT("/");
				}
				AccumulatedDisplay += DisplaySegment;

				TSharedPtr<FPickerNode> FolderNode = FoldersByPath.FindRef(AccumulatedPath);
				if (!FolderNode.IsValid())
				{
					TSharedRef<FPickerNode> NewFolder = MakeShared<FPickerNode>();
					NewFolder->Kind = FPickerNode::ENodeKind::Folder;
					NewFolder->FolderName = DisplaySegment;
					NewFolder->FolderPath = AccumulatedDisplay;
					NewFolder->FolderPackagePath = AccumulatedPath;
					FolderNode = NewFolder;
					FoldersByPath.Add(AccumulatedPath, FolderNode);

					if (Parent.IsValid())
					{
						Parent->Children.Add(NewFolder);
					}
					else
					{
						RootNodes.Add(NewFolder);
					}
				}
				Parent = FolderNode;
			}

			if (Parent.IsValid())
			{
				Parent->Children.Add(CollectionNode);
			}
			else
			{
				RootNodes.Add(CollectionNode);
			}
		}

		SortFolderChildren(RootNodes);
	}

	TSharedPtr<SSubsonicEventPickerMenu::FPickerNode> SSubsonicEventPickerMenu::BuildFolderCollectionNode(const FSoftObjectPath& Collection)
	{
		const FSubsonicCollectionRegistryEntry* Entry = Collections.Find(Collection);
		if (!Entry)
		{
			return nullptr;
		}

		TSharedRef<FPickerNode> Node = MakeShared<FPickerNode>();
		Node->Kind = FPickerNode::ENodeKind::Collection;
		Node->Collection = Collection;

		for (const FName EventName : Entry->LocalEvents)
		{
			if (!MatchesFilter(Collection, EventName))
			{
				continue;
			}

			TSharedRef<FPickerNode> Leaf = MakeShared<FPickerNode>();
			Leaf->Kind = FPickerNode::ENodeKind::Event;
			Leaf->Collection = Collection;
			Leaf->EventName = EventName;
			Leaf->bIsOverride = IsEventOverride(Collection, EventName);
			Node->Children.Add(Leaf);
		}

		if (Node->Children.IsEmpty())
		{
			return nullptr;
		}
		return Node;
	}

	void SSubsonicEventPickerMenu::SortFolderChildren(TArray<TSharedPtr<FPickerNode>>& Nodes) const
	{
		// Folders first, then collections, then events; StableSort preserves the path-sorted order already
		// established within each group.
		Nodes.StableSort([](const TSharedPtr<FPickerNode>& Left, const TSharedPtr<FPickerNode>& Right)
		{
			auto Rank = [](FPickerNode::ENodeKind Kind)
			{
				return Kind == FPickerNode::ENodeKind::Folder ? 0 : (Kind == FPickerNode::ENodeKind::Collection ? 1 : 2);
			};
			return Rank(Left->Kind) < Rank(Right->Kind);
		});

		for (const TSharedPtr<FPickerNode>& Node : Nodes)
		{
			if (Node)
			{
				SortFolderChildren(Node->Children);
			}
		}
	}

	TSharedPtr<SSubsonicEventPickerMenu::FPickerNode> SSubsonicEventPickerMenu::BuildCollectionNode(const FSoftObjectPath& Collection, const FSoftObjectPath& ParentCollection, TSet<FSoftObjectPath>& BranchAncestors)
	{
		if (BranchAncestors.Contains(Collection))
		{
			return nullptr;
		}

		if (PickerNodeBudget <= 0)
		{
			if (!bLoggedNodeBudget)
			{
				UE_LOGF(LogSubsonic, Warning, "Subsonic event picker exceeded its node budget; some deeply nested inherited collections were omitted from the Copy Event tree.");
				bLoggedNodeBudget = true;
			}
			return nullptr;
		}
		--PickerNodeBudget;

		BranchAncestors.Add(Collection);
		VisitedCollections.Add(Collection);

		TSharedRef<FPickerNode> Node = MakeShared<FPickerNode>();
		Node->Kind = FPickerNode::ENodeKind::Collection;
		Node->Collection = Collection;

		// This collection's own event leaves first, then its derived collections.
		if (const FSubsonicCollectionRegistryEntry* Entry = Collections.Find(Collection))
		{
			for (const FName EventName : Entry->LocalEvents)
			{
				if (!MatchesFilter(Collection, EventName))
				{
					continue;
				}

				const bool bIsOverride = IsEventOverride(Collection, EventName);

				// A collection inheriting from multiple parents appears under each. List an override only
				// under a parent whose lineage actually provides the event, so it is not shown as an override
				// beneath an unrelated parent that never defined it.
				if (bIsOverride && !ParentCollection.IsNull() && !DoesCollectionProvideEvent(ParentCollection, EventName))
				{
					continue;
				}

				TSharedRef<FPickerNode> Leaf = MakeShared<FPickerNode>();
				Leaf->Kind = FPickerNode::ENodeKind::Event;
				Leaf->Collection = Collection;
				Leaf->EventName = EventName;
				Leaf->bIsOverride = bIsOverride;
				Node->Children.Add(Leaf);
			}
		}

		if (const TArray<FSoftObjectPath>* ChildPaths = ChildrenByParent.Find(Collection))
		{
			TArray<FSoftObjectPath> SortedChildren = *ChildPaths;
			SortedChildren.Sort(SubsonicEventPickerMenuPrivate::CollectionNameLess);
			for (const FSoftObjectPath& Child : SortedChildren)
			{
				if (TSharedPtr<FPickerNode> ChildNode = BuildCollectionNode(Child, Collection, BranchAncestors))
				{
					Node->Children.Add(ChildNode);
				}
			}
		}

		BranchAncestors.Remove(Collection);

		if (Node->Children.IsEmpty())
		{
			return nullptr;
		}
		return Node;
	}

	bool SSubsonicEventPickerMenu::IsEventOverride(const FSoftObjectPath& Collection, FName EventName) const
	{
		const FSubsonicCollectionRegistryEntry* Entry = Collections.Find(Collection);
		if (!Entry)
		{
			return false;
		}

		TSet<FSoftObjectPath> Visited;
		TArray<FSoftObjectPath> Stack = Entry->Parents;
		while (Stack.Num() > 0)
		{
			const FSoftObjectPath Parent = Stack.Pop();
			if (Visited.Contains(Parent))
			{
				continue;
			}
			Visited.Add(Parent);

			const FSubsonicCollectionRegistryEntry* ParentEntry = Collections.Find(Parent);
			if (!ParentEntry)
			{
				continue;
			}
			if (ParentEntry->LocalEvents.Contains(EventName))
			{
				return true;
			}
			Stack.Append(ParentEntry->Parents);
		}
		return false;
	}

	bool SSubsonicEventPickerMenu::DoesCollectionProvideEvent(const FSoftObjectPath& Collection, FName EventName) const
	{
		const FSubsonicCollectionRegistryEntry* Entry = Collections.Find(Collection);
		if (!Entry)
		{
			return false;
		}
		return Entry->LocalEvents.Contains(EventName) || IsEventOverride(Collection, EventName);
	}

	bool SSubsonicEventPickerMenu::MatchesFilter(const FSoftObjectPath& Collection, FName EventName) const
	{
		if (FilterText.IsEmpty())
		{
			return true;
		}
		return EventName.ToString().Contains(FilterText) || Collection.GetAssetName().Contains(FilterText);
	}

	void SSubsonicEventPickerMenu::OnGetChildren(TSharedPtr<FPickerNode> Node, TArray<TSharedPtr<FPickerNode>>& OutChildren)
	{
		if (Node)
		{
			OutChildren = Node->Children;
		}
	}

	TSharedRef<ITableRow> SSubsonicEventPickerMenu::OnGenerateRow(TSharedPtr<FPickerNode> Node, const TSharedRef<STableViewBase>& OwnerTable)
	{
		TSharedRef<STableRow<TSharedPtr<FPickerNode>>> Row = SNew(STableRow<TSharedPtr<FPickerNode>>, OwnerTable)
			.Padding(FMargin(2.0f, 2.0f));

		TSharedRef<SHorizontalBox> RowBox = SNew(SHorizontalBox);

		if (Node->Kind == FPickerNode::ENodeKind::Favorites)
		{
			// A static section header: no expander arrow (so it cannot be collapsed) and no interactions.
			RowBox->AddSlot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(4.0f, 2.0f, 0.0f, 2.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("FavoritesHeader", "Favorites"))
				.TextStyle(FAppStyle::Get(), "SmallText")
			];

			Row->SetRowContent(RowBox);
			return Row;
		}

		RowBox->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SExpanderArrow, Row)
			.IndentAmount(12.0f)
		];

		if (Node->Kind == FPickerNode::ENodeKind::Collection)
		{
			RowBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(SImage)
				.Image(SubsonicEventPickerMenuPrivate::CollectionIcon())
			];
			RowBox->AddSlot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Node->Collection.GetAssetName()))
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			];

			// Only the asset name is shown on the row; the full path is available on hover.
			RowBox->SetToolTipText(FText::FromString(Node->Collection.ToString()));
		}
		else if (Node->Kind == FPickerNode::ENodeKind::Folder)
		{
			const SubsonicEventPickerMenuPrivate::EFolderIconType FolderIconType =
				SubsonicEventPickerMenuPrivate::ClassifyFolder(Node->FolderPackagePath);
			const TSharedPtr<FPickerNode> IconNode = Node;

			RowBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(SImage)
				// Content Browser folders swap between open and closed art with their expansion state.
				.Image_Lambda([this, IconNode, FolderIconType]() -> const FSlateBrush*
				{
					const bool bExpanded = TreeView.IsValid() && TreeView->IsItemExpanded(IconNode);
					return SubsonicEventPickerMenuPrivate::FolderIcon(FolderIconType, bExpanded);
				})
				.ColorAndOpacity(FolderIconType == SubsonicEventPickerMenuPrivate::EFolderIconType::Default
					? FSlateColor::UseForeground()
					: FStyleColors::White)
			];
			RowBox->AddSlot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Node->FolderName))
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			];

			// The row shows only the directory name; the full content path is available on hover.
			RowBox->SetToolTipText(FText::FromString(Node->FolderPath));
		}
		else
		{
			const FSoftObjectPath Collection = Node->Collection;
			const FName EventName = Node->EventName;

			// Kick a lazy resolve so the action count and description tooltip fill in once the source loads.
			RequestDetail(Collection, EventName);

			RowBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f, 6.0f, 0.0f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(0)
				.IsFocusable(false)
				.ToolTipText(LOCTEXT("PickerFavoriteToolTip", "Favorite this event so it appears under Favorites"))
				.OnClicked_Lambda([this, Collection, EventName]()
				{
					ToggleNodeFavorite(Collection, EventName);
					return FReply::Handled();
				})
				[
					SNew(SImage)
					.Image_Lambda([this, Collection, EventName]() -> const FSlateBrush*
					{
						return FAppStyle::Get().GetBrush(IsNodeFavorited(Collection, EventName) ? "Icons.Star" : "Icons.Star.Outline");
					})
					.ColorAndOpacity(FStyleColors::AccentYellow)
				]
			];
			RowBox->AddSlot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::FromName(EventName))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.0f, 0.0f, 0.0f, 0.0f)
				[
					// Marks a leaf that overrides an event inherited from a parent collection.
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("DetailsView.OverrideHere"))
					.ToolTipText(FText::Format(
						LOCTEXT("PickerOverrideEventToolTip_Format", "Overrides event '{0}' inherited from an ancestor collection"),
						FText::FromName(Node->EventName)))
					.Visibility(Node->bIsOverride ? EVisibility::Visible : EVisibility::Collapsed)
				]
			];
			RowBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(6.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FStyleColors::Foreground)
				.ToolTipText(LOCTEXT("PickerActionCountToolTip", "Number of actions on this event"))
				.Text_Lambda([this, Collection, EventName]()
				{
					const FResolvedDetail* Detail = FindDetail(Collection, EventName);
					return (Detail && Detail->bResolved) ? FText::AsNumber(Detail->ActionCount) : FText::GetEmpty();
				})
			];

			// The event's author description is shown as the row tooltip (empty until resolved / if unset).
			RowBox->SetToolTipText(TAttribute<FText>::CreateLambda([this, Collection, EventName]()
			{
				const FResolvedDetail* Detail = FindDetail(Collection, EventName);
				return (Detail && Detail->bResolved) ? Detail->Description : FText::GetEmpty();
			}));
		}

		Row->SetRowContent(RowBox);
		return Row;
	}

	void SSubsonicEventPickerMenu::OnNodeClicked(TSharedPtr<FPickerNode> Node)
	{
		if (!Node)
		{
			return;
		}

		if (Node->Kind == FPickerNode::ENodeKind::Event)
		{
			OnEventPicked.ExecuteIfBound(Node->EventName, Node->Collection);
			FSlateApplication::Get().DismissAllMenus();
		}
		else if ((Node->Kind == FPickerNode::ENodeKind::Collection || Node->Kind == FPickerNode::ENodeKind::Folder) && TreeView)
		{
			TreeView->SetItemExpansion(Node, !TreeView->IsItemExpanded(Node));
		}
	}

	void SSubsonicEventPickerMenu::OnFilterTextChanged(const FText& InText)
	{
		FilterText = InText.ToString();
		BuildTree();
	}

	EActiveTimerReturnType SSubsonicEventPickerMenu::FocusSearchBox(double InCurrentTime, float InDeltaTime)
	{
		if (SearchBox.IsValid())
		{
			FSlateApplication::Get().SetKeyboardFocus(SearchBox, EFocusCause::SetDirectly);
		}
		return EActiveTimerReturnType::Stop;
	}

	void SSubsonicEventPickerMenu::ExpandCollectionsRecursive(const TArray<TSharedPtr<FPickerNode>>& Nodes)
	{
		if (!TreeView)
		{
			return;
		}

		for (const TSharedPtr<FPickerNode>& Node : Nodes)
		{
			if (Node && Node->Children.Num() > 0)
			{
				TreeView->SetItemExpansion(Node, true);
				ExpandCollectionsRecursive(Node->Children);
			}
		}
	}

	bool SSubsonicEventPickerMenu::IsNodeFavorited(const FSoftObjectPath& Collection, FName EventName) const
	{
		const USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		return EditorSubsystem && EditorSubsystem->IsEventFavorited(Collection, EventName);
	}

	void SSubsonicEventPickerMenu::ToggleNodeFavorite(const FSoftObjectPath& Collection, FName EventName)
	{
		if (USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr)
		{
			EditorSubsystem->ToggleEventFavorite(Collection, EventName);
		}
	}

	void SSubsonicEventPickerMenu::RequestDetail(const FSoftObjectPath& Collection, FName EventName)
	{
		const FDetailKey Key(Collection, EventName);
		FResolvedDetail& Detail = DetailCache.FindOrAdd(Key);
		if (Detail.bRequested)
		{
			return;
		}
		Detail.bRequested = true;

		TWeakPtr<SSubsonicEventPickerMenu> WeakSelf = StaticCastSharedRef<SSubsonicEventPickerMenu>(AsShared());
		FStreamableDelegate Apply = FStreamableDelegate::CreateLambda([WeakSelf, Key]()
		{
			TSharedPtr<SSubsonicEventPickerMenu> Self = WeakSelf.Pin();
			if (!Self)
			{
				return;
			}

			const USubsonicEventCollection* SourceCollection = Cast<USubsonicEventCollection>(Key.Key.ResolveObject());
			if (!SourceCollection)
			{
				return;
			}

			if (const Core::FSubsonicEvent* Event = SourceCollection->GetDefinition().FindEffectiveEvent(Key.Value))
			{
				FResolvedDetail& Resolved = Self->DetailCache.FindOrAdd(Key);
				Resolved.Description = Event->GetDescription();
				Resolved.ActionCount = Event->GetActionCollection().Num();
				Resolved.bResolved = true;
			}
		});

		// Already-resident sources resolve synchronously; otherwise stream in and resolve on completion.
		if (Key.Key.ResolveObject() != nullptr)
		{
			Apply.ExecuteIfBound();
		}
		else
		{
			UAssetManager::Get().GetStreamableManager().RequestAsyncLoad(Key.Key, Apply);
		}
	}

	const SSubsonicEventPickerMenu::FResolvedDetail* SSubsonicEventPickerMenu::FindDetail(const FSoftObjectPath& Collection, FName EventName) const
	{
		return DetailCache.Find(FDetailKey(Collection, EventName));
	}

	TSharedRef<SWidget> SSubsonicEventPickerMenu::BuildOrganizationMenu()
	{
		// bShouldCloseWindowAfterMenuSelection = false keeps the picker open so the organization can be
		// toggled and the tree reorganizes in place without reopening the menu.
		FMenuBuilder MenuBuilder(false, nullptr);
		MenuBuilder.BeginSection(NAME_None, LOCTEXT("OrganizeEventsSection", "Organize Events By"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("OrganizeComposition", "Composition"),
				LOCTEXT("OrganizeCompositionToolTip", "Group events by collection inheritance"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &SSubsonicEventPickerMenu::SetOrganization, ESubsonicEventPickerOrganization::Composition),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &SSubsonicEventPickerMenu::IsOrganization, ESubsonicEventPickerOrganization::Composition)),
				NAME_None,
				EUserInterfaceActionType::RadioButton);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("OrganizeFolder", "Folder"),
				LOCTEXT("OrganizeFolderToolTip", "Group events by the content directory each collection is saved in"),
				FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSP(this, &SSubsonicEventPickerMenu::SetOrganization, ESubsonicEventPickerOrganization::Folder),
					FCanExecuteAction(),
					FIsActionChecked::CreateSP(this, &SSubsonicEventPickerMenu::IsOrganization, ESubsonicEventPickerOrganization::Folder)),
				NAME_None,
				EUserInterfaceActionType::RadioButton);
		}
		MenuBuilder.EndSection();
		return MenuBuilder.MakeWidget();
	}

	void SSubsonicEventPickerMenu::SetOrganization(ESubsonicEventPickerOrganization NewOrganization)
	{
		if (Organization == NewOrganization)
		{
			return;
		}
		Organization = NewOrganization;

		// Persist the choice so it survives editor sessions.
		if (USubsonicEditorUserSettings* Settings = GetMutableDefault<USubsonicEditorUserSettings>())
		{
			Settings->EventPickerOrganization = NewOrganization;
			Settings->SaveConfig();
		}

		BuildTree();
	}

	bool SSubsonicEventPickerMenu::IsOrganization(ESubsonicEventPickerOrganization Candidate) const
	{
		return Organization == Candidate;
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
