// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicSelectActionMenu.h"

#include "Algo/AllOf.h"
#include "Containers/Map.h"
#include "Framework/Application/SlateApplication.h"
#include "SListViewSelectorDropdownMenu.h"
#include "Styling/AppStyle.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicEventCollection.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBorder.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"

#define LOCTEXT_NAMESPACE "SubsonicSelectActionMenu"


namespace UE::Subsonic::Editor
{
	namespace SelectActionMenuPrivate
	{
		// The struct picker's dropdown size (see SInstancedStructPicker::GenerateStructPicker).
		constexpr float MenuWidth = 280.0f;
		constexpr float MenuMaxHeight = 500.0f;

		const FSlateBrush* GetActionIcon(const UScriptStruct& ActionStruct)
		{
			// The editor icon is a virtual, so a default instance answers for the type.
			TInstancedStruct<Core::FSubsonicEventActionBase> Probe;
			Probe.InitializeAsScriptStruct(&ActionStruct);
			const Core::FSubsonicEventActionBase* Action = Probe.GetPtr();
			const FSlateBrush* Icon = Action ? Action->GetEditorIcon() : nullptr;
			return Icon ? Icon : FAppStyle::Get().GetBrush("Icons.Event");
		}
	} // namespace SelectActionMenuPrivate

	namespace SelectActionMenu
	{
		bool IsListed(const UScriptStruct& ActionStruct)
		{
			static const FName HiddenName = "Hidden";
			static const FName AbstractName = "Abstract";
			return !ActionStruct.HasMetaData(HiddenName) && !ActionStruct.HasMetaData(AbstractName);
		}

		FString GetCategory(const UScriptStruct& ActionStruct)
		{
			static const FName CategoryName = "Category";
			FString Category;
			ActionStruct.GetStringMetaDataHierarchical(CategoryName, &Category);
			return Category;
		}
	} // namespace SelectActionMenu

	// A group, or an action type: a group holds its actions and has no struct.
	struct SSubsonicSelectActionMenu::FNode
	{
		FText DisplayName;
		FText ToolTip;

		// The group's name, on a group and on each of its actions; a search matches it as well as the name.
		FString Category;

		const FSlateBrush* Icon = nullptr;
		TWeakObjectPtr<const UScriptStruct> ActionStruct;

		TArray<FNodePtr> AllChildren;
		TArray<FNodePtr> ShownChildren;
		bool bIsGroup = false;
	};

	void SSubsonicSelectActionMenu::Construct(const FArguments& InArgs)
	{
		using namespace SelectActionMenuPrivate;

		OnActionStructPicked = InArgs._OnActionStructPicked;
		BuildNodes(InArgs._ActionStructs, InArgs._SelectedActionStruct);

		SAssignNew(SearchBox, SSearchBox)
			.OnTextChanged(this, &SSubsonicSelectActionMenu::OnFilterTextChanged);

		SAssignNew(Tree, STreeView<FNodePtr>)
			.SelectionMode(ESelectionMode::Single)
			.TreeItemsSource(&RootNodes)
			.OnGenerateRow(this, &SSubsonicSelectActionMenu::OnGenerateRow)
			.OnGetChildren(this, &SSubsonicSelectActionMenu::OnGetChildren)
			.OnExpansionChanged(this, &SSubsonicSelectActionMenu::OnExpansionChanged)
			.OnMouseButtonClick(this, &SSubsonicSelectActionMenu::OnMouseButtonClick)
			// Each click already toggles a group; unhandled, a double click would toggle it a third time.
			.OnMouseButtonDoubleClick_Lambda([](FNodePtr) { })
			.OnSelectionChanged(this, &SSubsonicSelectActionMenu::OnSelectionChanged);

		ChildSlot
		[
			SNew(SListViewSelectorDropdownMenu<FNodePtr>, SearchBox, Tree)
			[
				SNew(SBox)
				.WidthOverride(MenuWidth)
				.MaxDesiredHeight(MenuMaxHeight)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(2.0f, 2.0f)
					[
						SearchBox.ToSharedRef()
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					[
						SNew(SSeparator)
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					[
						SNew(SScrollBorder, Tree.ToSharedRef())
						[
							Tree.ToSharedRef()
						]
					]
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(8.0f, 4.0f)
					[
						SNew(STextBlock)
						.Text(this, &SSubsonicSelectActionMenu::GetItemCountText)
					]
				]
			]
		];

		Populate();

		// The menu opens without keyboard focus; take it once it is up, so typing goes to the search box.
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
		{
			FSlateApplication::Get().SetKeyboardFocus(SearchBox, EFocusCause::SetDirectly);
			return EActiveTimerReturnType::Stop;
		}));
	}

	void SSubsonicSelectActionMenu::BuildNodes(TConstArrayView<const UScriptStruct*> ActionStructs, const UScriptStruct* SelectedActionStruct)
	{
		TMap<FString, FNodePtr> Groups;
		TArray<FNodePtr> Ungrouped;
		for (const UScriptStruct* ActionStruct : ActionStructs)
		{
			if (!ActionStruct || !SelectActionMenu::IsListed(*ActionStruct))
			{
				continue;
			}

			FNodePtr Node = MakeShared<FNode>();
			Node->DisplayName = ActionStruct->GetDisplayNameText();
			Node->ToolTip = ActionStruct->GetToolTipText();
			Node->Category = SelectActionMenu::GetCategory(*ActionStruct);
			Node->Icon = SelectActionMenuPrivate::GetActionIcon(*ActionStruct);
			Node->ActionStruct = ActionStruct;
			if (ActionStruct == SelectedActionStruct)
			{
				SelectedNode = Node;
			}

			if (Node->Category.IsEmpty())
			{
				Ungrouped.Add(MoveTemp(Node));
				continue;
			}

			FNodePtr& Group = Groups.FindOrAdd(Node->Category);
			if (!Group)
			{
				Group = MakeShared<FNode>();
				Group->DisplayName = FText::FromString(Node->Category);
				Group->Category = Node->Category;
				Group->bIsGroup = true;
			}
			Group->AllChildren.Add(MoveTemp(Node));
		}

		const auto ByName = [](const FNodePtr& A, const FNodePtr& B)
		{
			return A->DisplayName.CompareTo(B->DisplayName) < 0;
		};

		for (TPair<FString, FNodePtr>& Pair : Groups)
		{
			Pair.Value->AllChildren.Sort(ByName);
			AllRootNodes.Add(Pair.Value);
		}
		AllRootNodes.Sort(ByName);

		Ungrouped.Sort(ByName);
		AllRootNodes.Append(MoveTemp(Ungrouped));
	}

	void SSubsonicSelectActionMenu::Populate()
	{
		TArray<FString> Words;
		FilterText.ToString().ParseIntoArrayWS(Words);

		const auto Matches = [&Words](const FNode& Node)
		{
			return Algo::AllOf(Words, [&Node](const FString& Word)
			{
				return Node.DisplayName.ToString().Contains(Word) || Node.Category.Contains(Word);
			});
		};

		TGuardValue<bool> PopulatingGuard(bIsPopulating, true);

		RootNodes.Reset();
		NumShownActions = 0;
		FNodePtr FirstMatch;
		for (const FNodePtr& Node : AllRootNodes)
		{
			if (Node->bIsGroup)
			{
				Node->ShownChildren = Node->AllChildren.FilterByPredicate([&Matches](const FNodePtr& Child)
				{
					return Matches(*Child);
				});
				if (Node->ShownChildren.IsEmpty())
				{
					continue;
				}

				RootNodes.Add(Node);
				NumShownActions += Node->ShownChildren.Num();
				Tree->SetItemExpansion(Node, !Words.IsEmpty() || !UnfilteredCollapsedGroups.Contains(Node));
				if (!FirstMatch)
				{
					FirstMatch = Node->ShownChildren[0];
				}
			}
			else if (Matches(*Node))
			{
				RootNodes.Add(Node);
				++NumShownActions;
				if (!FirstMatch)
				{
					FirstMatch = Node;
				}
			}
		}

		Tree->RequestTreeRefresh();

		if (const FNodePtr Highlighted = Words.IsEmpty() ? SelectedNode : FirstMatch)
		{
			Tree->SetSelection(Highlighted, ESelectInfo::OnNavigation);
			Tree->RequestScrollIntoView(Highlighted);
		}
		else
		{
			Tree->ClearSelection();
		}
	}

	TSharedRef<ITableRow> SSubsonicSelectActionMenu::OnGenerateRow(FNodePtr Node, const TSharedRef<STableViewBase>& OwnerTable)
	{
		// The struct picker's row: icon, then the name with the search highlighted. A tree's STableRow adds the expander
		// itself; a group has no icon.
		return SNew(STableRow<FNodePtr>, OwnerTable)
			.ToolTipText(Node->ToolTip)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 6.0f, 0.0f)
				[
					SNew(SImage)
					.Image(Node->Icon)
					.Visibility(Node->bIsGroup ? EVisibility::Collapsed : EVisibility::Visible)
					.DesiredSizeOverride(FVector2D(16.0f, 16.0f))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				.Padding(0.0f, 3.0f, 6.0f, 3.0f)
				[
					SNew(STextBlock)
					.Text(Node->DisplayName)
					.HighlightText(this, &SSubsonicSelectActionMenu::GetFilterText)
				]
			];
	}

	void SSubsonicSelectActionMenu::OnGetChildren(FNodePtr Node, TArray<FNodePtr>& OutChildren) const
	{
		if (Node)
		{
			OutChildren = Node->ShownChildren;
		}
	}

	void SSubsonicSelectActionMenu::OnExpansionChanged(FNodePtr Node, bool bIsExpanded)
	{
		if (bIsPopulating || !Node || !FilterText.IsEmptyOrWhitespace())
		{
			return;
		}

		if (bIsExpanded)
		{
			UnfilteredCollapsedGroups.Remove(Node);
		}
		else
		{
			UnfilteredCollapsedGroups.Add(Node);
		}
	}

	void SSubsonicSelectActionMenu::OnMouseButtonClick(FNodePtr Node)
	{
		// Clicks act here rather than on selection, which does not change when the row is already highlighted.
		if (!Node)
		{
			return;
		}

		if (Node->bIsGroup)
		{
			ToggleGroup(Node);
		}
		else
		{
			Pick(*Node);
		}
	}

	void SSubsonicSelectActionMenu::OnSelectionChanged(FNodePtr Node, ESelectInfo::Type SelectInfo)
	{
		// Enter re-selects the highlighted row directly (see SListViewSelectorDropdownMenu); arrows navigate, and clicks
		// go to OnMouseButtonClick.
		if (!Node || SelectInfo != ESelectInfo::Direct)
		{
			return;
		}

		if (Node->bIsGroup)
		{
			ToggleGroup(Node);
		}
		else
		{
			Pick(*Node);
		}
	}

	void SSubsonicSelectActionMenu::OnFilterTextChanged(const FText& InFilterText)
	{
		FilterText = InFilterText;
		Populate();
	}

	void SSubsonicSelectActionMenu::ToggleGroup(const FNodePtr& Node)
	{
		Tree->SetItemExpansion(Node, !Tree->IsItemExpanded(Node));
	}

	void SSubsonicSelectActionMenu::Pick(const FNode& Node)
	{
		const UScriptStruct* ActionStruct = Node.ActionStruct.Get();
		if (!ActionStruct)
		{
			return;
		}

		// Copied first: the handler may rebuild the button that opened the menu, and this widget with it.
		const FOnActionStructPicked Picked = OnActionStructPicked;
		FSlateApplication::Get().DismissAllMenus();
		Picked.ExecuteIfBound(*ActionStruct);
	}

	FText SSubsonicSelectActionMenu::GetFilterText() const
	{
		return FilterText;
	}

	FText SSubsonicSelectActionMenu::GetItemCountText() const
	{
		return FText::Format(LOCTEXT("ItemCount", "{0} {0}|plural(one=item,other=items)"), NumShownActions);
	}
} // namespace UE::Subsonic::Editor
#undef LOCTEXT_NAMESPACE
