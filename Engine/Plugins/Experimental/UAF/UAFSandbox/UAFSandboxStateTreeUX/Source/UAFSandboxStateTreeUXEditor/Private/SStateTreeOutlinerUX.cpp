// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SStateTreeOutlinerUX.h"

#include "AssetToolsModule.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAssetTools.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "SStateTreeUXPill.h"
#include "StateTree.h"
#include "StateTreeState.h"
#include "StateTreeUXBinding.h"
#include "StateTreeUXCommands.h"
#include "StateTreeViewModel.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Types/ISlateMetaData.h"
#include "UAFSandboxStateTreeUXDragDrop.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UAFSandboxStateTreeUXStyle.h"
#include "UAFSandboxStateTreeUXValueEditors.h"
#include "UAFSandboxStateTreeUXWidgets.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SStateTreeOutlinerUX"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	// Row metrics from the design's tree.css: 26px rows, 14px per level, guides on the level's left edge
	constexpr float RowHeight = 26.0f;
	constexpr float IndentPerLevel = 14.0f;
	constexpr float ElbowWidth = 13.0f;
	constexpr float ChevronSize = 16.0f;
	constexpr float ChevronInset = 4.0f;

	int32 CountStates(const UStateTreeState& State)
	{
		int32 Count = State.Parent ? 1 : 0;
		for (const UStateTreeState* Child : State.Children)
		{
			Count += Child ? CountStates(*Child) : 0;
		}
		return Count;
	}

	int32 CountTransitions(const UStateTreeState& State)
	{
		int32 Count = State.Transitions.Num();
		for (const UStateTreeState* Child : State.Children)
		{
			Count += Child ? CountTransitions(*Child) : 0;
		}
		return Count;
	}

	bool IsInSubtree(const UStateTreeState* State, const UStateTreeState* SubtreeRoot)
	{
		for (const UStateTreeState* Current = State; Current; Current = Current->Parent)
		{
			if (Current == SubtreeRoot)
			{
				return true;
			}
		}
		return false;
	}

	bool HasChildren(const UStateTreeState& State)
	{
		return State.Children.ContainsByPredicate([](const UStateTreeState* Child) { return Child != nullptr; });
	}

	bool IsLastChild(const UStateTreeState& State)
	{
		if (State.Parent == nullptr)
		{
			return true;
		}
		for (int32 Index = State.Parent->Children.Num() - 1; Index >= 0; --Index)
		{
			if (const UStateTreeState* Child = State.Parent->Children[Index])
			{
				return Child == &State;
			}
		}
		return true;
	}

	/** Which guide lines run through a row: one per ancestor level whose branch carries on below this row. */
	struct FRowGuides
	{
		int32 Depth = 0;
		TArray<bool> ContinuesAtLevel;
	};

	FRowGuides GetRowGuides(const UStateTreeState& State)
	{
		TArray<const UStateTreeState*> Path;
		for (const UStateTreeState* Current = &State; Current; Current = Current->Parent)
		{
			Path.Insert(Current, 0);
		}
		FRowGuides Guides;
		Guides.Depth = Path.Num() - 1;
		Guides.ContinuesAtLevel.Init(false, Path.Num());
		for (int32 Level = 1; Level < Path.Num(); ++Level)
		{
			Guides.ContinuesAtLevel[Level] = !IsLastChild(*Path[Level]);
		}
		return Guides;
	}

	/**
	 * The design's hierarchy guides for one row: a 1px line down each ancestor level that carries on, and an elbow
	 * into this row's own pill. A last child's line stops at its elbow.
	 */
	class SOutlinerGuides : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SOutlinerGuides) {}
			SLATE_ARGUMENT(FRowGuides, Guides)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Guides = InArgs._Guides;
			SetVisibility(EVisibility::HitTestInvisible);
		}

		virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
		{
			return FVector2D(IndentPerLevel * (Guides.Depth + 1), RowHeight);
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			const FLinearColor Color = FStyle::Color("Guide");
			const float Height = AllottedGeometry.GetLocalSize().Y;
			const float Middle = FMath::RoundToFloat(Height * 0.5f);
			auto DrawLine = [&AllottedGeometry, &OutDrawElements, LayerId, &Color](float X, float Y, float Width, float LineHeight)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(FVector2f(Width, LineHeight), FSlateLayoutTransform(FVector2f(X, Y))), FStyle::SolidBrush(), ESlateDrawEffect::None, Color);
			};

			for (int32 Level = 1; Level < Guides.Depth; ++Level)
			{
				if (Guides.ContinuesAtLevel[Level])
				{
					DrawLine(Level * IndentPerLevel, 0.0f, 1.0f, Height);
				}
			}
			if (Guides.Depth > 0)
			{
				const float X = Guides.Depth * IndentPerLevel;
				DrawLine(X, 0.0f, 1.0f, Guides.ContinuesAtLevel[Guides.Depth] ? Height : Middle);
				DrawLine(X - 1.0f, Middle, ElbowWidth, 1.0f);
			}
			return LayerId + 1;
		}

	private:
		FRowGuides Guides;
	};

	/**
	 * An outliner row. It owns selection, double-click and drag (the pill inside is only a label, as in the design),
	 * builds none of the tree row's own expander or indent, and paints the design's selection bar, centred tint and
	 * cyan drop lines, or red ones when the drop is refused.
	 */
	class SOutlinerRow : public STableRow<SStateTreeOutlinerUX::FItem>
	{
	public:
		void SetIsCentred(TAttribute<bool> InIsCentred)
		{
			IsCentred = MoveTemp(InIsCentred);
		}

		void SetIsDropRefused(TAttribute<bool> InIsDropRefused)
		{
			IsDropRefused = MoveTemp(InIsDropRefused);
		}

	protected:
		virtual void ConstructChildren(ETableViewMode::Type InOwnerTableMode, const TAttribute<FMargin>& InPadding, const TSharedRef<SWidget>& InContent) override
		{
			Content = InContent;
			ChildSlot
			[
				InContent
			];
			InnerContentSlot = &ChildSlot.AsSlot();
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			const bool bSelected = IsSelected();
			if (!bSelected && IsCentred.Get(false))
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), FStyle::SolidBrush(), ESlateDrawEffect::None, FStyle::Blend(FStyle::Color("Panel"), FStyle::Color("Focus"), 0.07f));
			}
			const int32 ContentLayer = STableRow::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 1, InWidgetStyle, bParentEnabled);
			if (bSelected)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, ContentLayer + 1, AllottedGeometry.ToPaintGeometry(FVector2f(2.0f, AllottedGeometry.GetLocalSize().Y), FSlateLayoutTransform()), FStyle::SolidBrush(), ESlateDrawEffect::None, FStyle::Color("SelectRing"));
			}
			return ContentLayer + 1;
		}

		virtual int32 OnPaintDropIndicator(EItemDropZone InItemDropZone, const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			const FLinearColor Color = IsDropRefused.Get(false) ? FStyle::Color("TickFalse") : FStyle::Color("Drop");
			const FVector2f Size = AllottedGeometry.GetLocalSize();
			auto DrawBox = [&AllottedGeometry, &OutDrawElements, LayerId, &Color](FVector2f Position, FVector2f BoxSize)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(BoxSize, FSlateLayoutTransform(Position)), FStyle::SolidBrush(), ESlateDrawEffect::None, Color);
			};
			switch (InItemDropZone)
			{
			case EItemDropZone::AboveItem:
				DrawBox(FVector2f::ZeroVector, FVector2f(Size.X, 2.0f));
				break;
			case EItemDropZone::BelowItem:
				DrawBox(FVector2f(0.0f, Size.Y - 2.0f), FVector2f(Size.X, 2.0f));
				break;
			default:
				DrawBox(FVector2f::ZeroVector, FVector2f(Size.X, 1.0f));
				DrawBox(FVector2f(0.0f, Size.Y - 1.0f), FVector2f(Size.X, 1.0f));
				DrawBox(FVector2f::ZeroVector, FVector2f(1.0f, Size.Y));
				DrawBox(FVector2f(Size.X - 1.0f, 0.0f), FVector2f(1.0f, Size.Y));
				break;
			}
			return LayerId + 1;
		}

	private:
		TAttribute<bool> IsCentred;
		TAttribute<bool> IsDropRefused;
	};
}

void SStateTreeOutlinerUX::Construct(const FArguments& InArgs, const TSharedPtr<UE::Workspace::IWorkspaceEditor>& InWorkspaceEditor)
{
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeToolbar()
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			MakeSubBar()
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(FMargin(8.0f, 6.0f, 8.0f, 0.0f))
			[
				SNew(SOverlay)
				+ SOverlay::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Visibility_Lambda([this]() { return Roots.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					.Text(LOCTEXT("NoStateTree", "Open a State Tree in this workspace to see it here."))
					.ColorAndOpacity(FStyle::Color("TextFaint"))
				]
				+ SOverlay::Slot()
				[
					SAssignNew(Tree, STreeView<FItem>)
					.AddMetaData<FTagMetaData>(FTagMetaData("UX.OutlinerTree"))
					.TreeViewStyle(&FStyle::OutlinerTreeStyle())
					.TreeItemsSource(&Roots)
					.SelectionMode(ESelectionMode::Single)
					.OnGenerateRow(this, &SStateTreeOutlinerUX::MakeRow)
					.OnGetChildren(this, &SStateTreeOutlinerUX::GetItemChildren)
					.OnSelectionChanged(this, &SStateTreeOutlinerUX::HandleSelectionChanged)
					.OnMouseButtonClick(this, &SStateTreeOutlinerUX::HandleClick)
					.OnMouseButtonDoubleClick(this, &SStateTreeOutlinerUX::HandleDoubleClick)
					.OnExpansionChanged(this, &SStateTreeOutlinerUX::HandleExpansionChanged)
					.OnContextMenuOpening(this, &SStateTreeOutlinerUX::MakeContextMenu)
				]
			]
		]
	];

	Binding = MakeShared<FStateTreeUXBinding>();
	FStateTreeUXBinding::FCallbacks Callbacks;
	Callbacks.OnStateTreeChanged = FSimpleDelegate::CreateSPLambda(this, [this]()
	{
		Collapsed.Reset();
		if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
		{
			TArray<FItem> SubTrees;
			ViewModel->GetSubTrees(SubTrees);
			TFunction<void(UStateTreeState&)> GatherCollapsed = [this, &GatherCollapsed](UStateTreeState& State)
			{
				if (!State.bExpanded && Private::HasChildren(State))
				{
					Collapsed.Add(FItem(&State));
				}
				for (UStateTreeState* Child : State.Children)
				{
					if (Child)
					{
						GatherCollapsed(*Child);
					}
				}
			};
			for (const FItem& SubTree : SubTrees)
			{
				if (UStateTreeState* Root = SubTree.Get())
				{
					GatherCollapsed(*Root);
				}
			}
		}
		Refresh();
	});
	Callbacks.OnContentChanged = FSimpleDelegate::CreateSP(this, &SStateTreeOutlinerUX::RequestRefresh);
	Callbacks.OnSelectionChanged = FSimpleDelegate::CreateSP(this, &SStateTreeOutlinerUX::SyncSelectionFromViewModel);
	Callbacks.OnViewStateChanged = FSimpleDelegate::CreateSPLambda(this, [this]() { Tree->RebuildList(); });
	Binding->Initialize(InWorkspaceEditor, MoveTemp(Callbacks));
}

void SStateTreeOutlinerUX::ShowStateTree(UStateTree* InStateTree)
{
	Binding->ShowStateTree(InStateTree);
}

void SStateTreeOutlinerUX::RequestRefresh()
{
	// Edits arrive as bursts of notifications; refresh once on the next frame
	if (bRefreshPending)
	{
		return;
	}
	bRefreshPending = true;
	RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSPLambda(this, [this](double, float)
	{
		bRefreshPending = false;
		Refresh();
		return EActiveTimerReturnType::Stop;
	}));
}

void SStateTreeOutlinerUX::Refresh()
{
	Roots.Reset();
	if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
	{
		ViewModel->GetSubTrees(Roots);
	}

	// Rows are rebuilt so pills and guides pick up renames, moves and type changes; folds come from the collapsed set
	Tree->RebuildList();
	TFunction<void(const FItem&)> RestoreExpansion = [this, &RestoreExpansion](const FItem& Item)
	{
		if (const UStateTreeState* State = Item.Get())
		{
			Tree->SetItemExpansion(Item, !Collapsed.Contains(Item));
			for (UStateTreeState* Child : State->Children)
			{
				RestoreExpansion(FItem(Child));
			}
		}
	};
	for (const FItem& Root : Roots)
	{
		RestoreExpansion(Root);
	}
	SyncSelectionFromViewModel();
}

void SStateTreeOutlinerUX::SyncSelectionFromViewModel()
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (!ViewModel.IsValid() || bSyncingSelection)
	{
		return;
	}

	TGuardValue<bool> Guard(bSyncingSelection, true);
	UStateTreeState* Selected = ViewModel->GetLastSelectedState();
	if (Selected && ViewModel->IsSelected(Selected))
	{
		for (UStateTreeState* Parent = Selected->Parent; Parent; Parent = Parent->Parent)
		{
			Tree->SetItemExpansion(FItem(Parent), true);
		}
		Tree->SetSelection(FItem(Selected));
		Tree->RequestScrollIntoView(FItem(Selected));
	}
	else
	{
		Tree->ClearSelection();
	}
}

TSharedRef<SWidget> SStateTreeOutlinerUX::MakeBarIconButton(FName IconName, const FText& ToolTip, FOnClicked OnClicked, bool bEnabled)
{
	const TSharedRef<TWeakPtr<SWidget>> ButtonHolder = MakeShared<TWeakPtr<SWidget>>();
	TSharedRef<SButton> Button = SNew(SButton)
		.ButtonStyle(&FStyle::BarIconButtonStyle())
		.ContentPadding(0.0f)
		.IsEnabled(bEnabled)
		.ToolTipText(ToolTip)
		.OnClicked(OnClicked)
		[
			SNew(SBox)
			.WidthOverride(28.0f)
			.HeightOverride(26.0f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(FStyle::Icon(IconName))
				.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
				.ColorAndOpacity_Lambda([ButtonHolder]()
				{
					const TSharedPtr<SWidget> PinnedButton = ButtonHolder->Pin();
					return FSlateColor(PinnedButton.IsValid() && PinnedButton->IsHovered() ? FLinearColor::White : FStyle::Color("TextDim"));
				})
			]
		];
	*ButtonHolder = Button;
	return Button;
}

TSharedRef<SWidget> SStateTreeOutlinerUX::MakeToolbar()
{
	return SNew(SBox)
		.HeightOverride(40.0f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(0.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				.Padding(8.0f, 0.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						MakeBarIconButton("back", LOCTEXT("BackTip", "Back"), FOnClicked(), false)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f, 0.0f, 0.0f)
					[
						MakeBarIconButton("fwd", LOCTEXT("ForwardTip", "Forward"), FOnClicked(), false)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f, 0.0f, 0.0f)
					[
						SNew(SBox)
						.WidthOverride(28.0f)
						.HeightOverride(26.0f)
						.HAlign(HAlign_Center)
						.VAlign(VAlign_Center)
						.ToolTipText(LOCTEXT("AssetGlyphTip", "State Tree"))
						[
							SNew(SImage)
							.Image(FSlateIconFinder::FindIconBrushForClass(UStateTree::StaticClass()))
							.DesiredSizeOverride(FVector2D(14.0f, 14.0f))
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f)
					[
						SNew(SEditableTextBox)
						.AddMetaData<FTagMetaData>(FTagMetaData("UX.OutlinerAssetName"))
						.Style(&FStyle::AssetNameTextBoxStyle())
						.Text_Lambda([this]()
						{
							// The field reads its text while the outliner is still being built, before the binding exists
							const UStateTree* StateTree = Binding.IsValid() ? Binding->GetStateTree() : nullptr;
							return StateTree ? FText::FromString(StateTree->GetOutermostObject()->GetName()) : FText::GetEmpty();
						})
						.ToolTipText(LOCTEXT("AssetNameTip", "Rename the State Tree asset"))
						.OnTextCommitted(this, &SStateTreeOutlinerUX::CommitAssetName)
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						MakeBarIconButton("save", LOCTEXT("SaveTip", "Save"), FOnClicked::CreateSPLambda(this, [this]()
						{
							if (UStateTree* StateTree = Binding->GetStateTree())
							{
								FEditorFileUtils::PromptForCheckoutAndSave({ StateTree->GetPackage() }, false, false);
							}
							return FReply::Handled();
						}))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f, 0.0f, 0.0f)
					[
						MakeBarIconButton("browse", LOCTEXT("BrowseTip", "Browse to asset"), FOnClicked::CreateSPLambda(this, [this]()
						{
							if (UStateTree* StateTree = Binding->GetStateTree(); StateTree && GEditor)
							{
								GEditor->SyncBrowserToObjects(TArray<UObject*>{ StateTree->GetOutermostObject() });
							}
							return FReply::Handled();
						}))
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(1.0f)
					[
						SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("BarEdge"))
					]
				]
			]
		];
}

void SStateTreeOutlinerUX::CommitAssetName(const FText& NewName, ETextCommit::Type CommitType)
{
	// Renaming saves the new package and its referencers, so never do it implicitly on focus loss
	const UStateTree* StateTree = Binding->GetStateTree();
	if (StateTree == nullptr || CommitType != ETextCommit::OnEnter)
	{
		return;
	}
	// The view model's tree is a subobject of the UAF asset; renaming it directly would move it out of its owner
	UObject* Asset = StateTree->GetOutermostObject();
	const FString Trimmed = NewName.ToString().TrimStartAndEnd();
	if (Trimmed.IsEmpty() || Trimmed == Asset->GetName())
	{
		return;
	}
	const FString PackagePath = FPackageName::GetLongPackagePath(Asset->GetPackage()->GetName());
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	if (!AssetTools.RenameAssets({ FAssetRenameData(Asset, PackagePath, Trimmed) }))
	{
		ShowToast(FText::Format(LOCTEXT("AssetRenameFailed", "Could not rename the asset to \"{0}\"."), FText::FromString(Trimmed)));
	}
}

TSharedRef<SWidget> SStateTreeOutlinerUX::MakeSubBar()
{
	return SNew(SBox)
		.HeightOverride(32.0f)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(0.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				.Padding(6.0f, 0.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SAssignNew(AddMenuAnchor, SMenuAnchor)
						.Placement(MenuPlacement_BelowAnchor)
						.OnGetMenuContent(this, &SStateTreeOutlinerUX::MakeAddMenu)
						[
							SNew(SButton)
							.AddMetaData<FTagMetaData>(FTagMetaData("UX.OutlinerAdd"))
							.ButtonStyle(&FStyle::PrimaryButtonStyle())
							.ContentPadding(0.0f)
							.ToolTipText(LOCTEXT("AddTip", "Add a node beside the selected state  (N adds a State)"))
							.OnClicked_Lambda([this]()
							{
								AddMenuAnchor->SetIsOpen(!AddMenuAnchor->IsOpen());
								return FReply::Handled();
							})
							[
								SNew(SBox)
								.WidthOverride(30.0f)
								.HeightOverride(24.0f)
								.HAlign(HAlign_Center)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
									.Text(FText::FromString(TEXT("+")))
									.Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
									.ColorAndOpacity(FStyle::Color("Task"))
								]
							]
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					.Padding(6.0f, 0.0f)
					[
						SNew(STextBlock)
						.AddMetaData<FTagMetaData>(FTagMetaData("UX.OutlinerSummary"))
						.Text(this, &SStateTreeOutlinerUX::GetSummaryText)
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
						.ColorAndOpacity(FStyle::Color("Text"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SBox)
						.AddMetaData<FTagMetaData>(FTagMetaData("UX.OutlinerExpandAll"))
						[
							MakeBarIconButton("gear", LOCTEXT("ExpandAllTip", "Expand all"), FOnClicked::CreateSPLambda(this, [this]()
							{
								Collapsed.Reset();
								Refresh();
								return FReply::Handled();
							}))
						]
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(1.0f)
					[
						SNew(SBorder).BorderImage(FStyle::SolidBrush()).BorderBackgroundColor(FStyle::Color("BarEdge"))
					]
				]
			]
		];
}

TSharedRef<SWidget> SStateTreeOutlinerUX::MakeAddMenu()
{
	FMenuBuilder MenuBuilder(true, nullptr);
	MenuBuilder.BeginSection(NAME_None, LOCTEXT("AddHeading", "Add"));
	AddTypeEntry(MenuBuilder, LOCTEXT("NewState", "New State"), LOCTEXT("NewStateTip", "A state that plays something and can be stayed in"), EStateKind::State,
		FUIAction(FExecuteAction::CreateSP(this, &SStateTreeOutlinerUX::AddBeside, EAddKind::State)));
	AddTypeEntry(MenuBuilder, LOCTEXT("NewGroup", "New Group"), LOCTEXT("NewGroupTip", "A group picks between the states inside it; it starts with one"), EStateKind::Group,
		FUIAction(FExecuteAction::CreateSP(this, &SStateTreeOutlinerUX::AddBeside, EAddKind::Group)));
	AddConduitEntry(MenuBuilder, LOCTEXT("NewConduit", "New Conduit"));
	MenuBuilder.EndSection();
	return MenuBuilder.MakeWidget();
}

FText SStateTreeOutlinerUX::GetSummaryText() const
{
	int32 States = 0;
	int32 Transitions = 0;
	for (const FItem& Root : Roots)
	{
		if (const UStateTreeState* State = Root.Get())
		{
			States += Private::CountStates(*State);
			Transitions += Private::CountTransitions(*State);
		}
	}
	return FText::Format(LOCTEXT("Summary", "{0} {0}|plural(one=state,other=states) {1} {2} {2}|plural(one=transition,other=transitions)"), States, MakeGlyph(0x00B7), Transitions);
}

TSharedRef<ITableRow> SStateTreeOutlinerUX::MakeRow(FItem Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	UStateTreeState* State = Item.Get();
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	TSharedRef<Private::SOutlinerRow> Row = SNew(Private::SOutlinerRow, OwnerTable)
		.Style(&FStyle::OutlinerRowStyle())
		.Padding(FMargin(0.0f))
		.OnCanAcceptDrop(this, &SStateTreeOutlinerUX::CanAcceptDrop)
		.OnAcceptDrop(this, &SStateTreeOutlinerUX::AcceptDrop)
		.OnDragDetected(this, &SStateTreeOutlinerUX::HandleRowDragDetected, Item);
	if (State == nullptr || !ViewModel.IsValid())
	{
		return Row;
	}
	Row->AddMetadata(MakeShared<FTagMetaData>(*FString::Printf(TEXT("UX.OutlinerRow.%s"), *State->Name.ToString())));
	Row->SetIsCentred(TAttribute<bool>::CreateSPLambda(this, [this, Item]()
	{
		const TSharedPtr<FStateTreeViewModel> RowViewModel = Binding->GetViewModel();
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return RowViewModel.IsValid() && RowViewModel->GetViewState() == Item.Get();
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}));
	Row->SetIsDropRefused(TAttribute<bool>::CreateSPLambda(this, [this, Item]() { return RefusedDropTarget == Item; }));
	Row->SetToolTipText(GetPillToolTip(*State, true));

	const Private::FRowGuides Guides = Private::GetRowGuides(*State);
	const TWeakPtr<Private::SOutlinerRow> WeakRow = Row;
	TSharedRef<SWidget> Chevron = SNew(SSpacer).Size(FVector2D(Private::ChevronSize, Private::ChevronSize));
	if (Private::HasChildren(*State))
	{
		Chevron = SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "NoBorder")
			.ContentPadding(0.0f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.OnClicked_Lambda([WeakRow]()
			{
				if (const TSharedPtr<Private::SOutlinerRow> PinnedRow = WeakRow.Pin())
				{
					PinnedRow->ToggleExpansion();
				}
				return FReply::Handled();
			})
			[
				SNew(SBox)
				.WidthOverride(Private::ChevronSize)
				.HeightOverride(Private::ChevronSize)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.ChevronRight"))
					.DesiredSizeOverride(FVector2D(11.0f, 11.0f))
					.ColorAndOpacity(FStyle::Color("Chevron"))
					.RenderTransformPivot(FVector2D(0.5f, 0.5f))
					.RenderTransform_Lambda([this, Item]()
					{
						// Turns from right to down over 0.08s after a toggle, as the design's chevron does
						const bool bExpanded = Tree->IsItemExpanded(Item);
						const double* ToggledAt = ChevronToggleTimes.Find(Item);
						const float Progress = ToggledAt ? FMath::Clamp(static_cast<float>((FSlateApplication::Get().GetCurrentTime() - *ToggledAt) / 0.08), 0.0f, 1.0f) : 1.0f;
						const float Angle = bExpanded ? 90.0f * Progress : 90.0f * (1.0f - Progress);
						return TOptional<FSlateRenderTransform>(FSlateRenderTransform(FQuat2D(FMath::DegreesToRadians(Angle))));
					})
				]
			];
	}

	TSharedRef<SWidget> NameWidget = RenamingItem == Item ? MakeRenameEditor(Item) : SNew(SStateTreeUXPill, ViewModel.ToSharedRef(), State).Size(EPillSize::Small).Interactive(false);

	TSharedRef<SWidget> AssetBadge = SNullWidget::NullWidget;
	FAnimationTaskInfo AnimationTask;
	if (FindAnimationTask(*State, AnimationTask) && AnimationTask.Asset)
	{
		AssetBadge = MakeAssetGestures(AnimationTask.Asset, Binding->GetWorkspaceEditor(),
			SNew(SBox)
			.WidthOverride(18.0f)
			.HeightOverride(18.0f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.ToolTipText(FText::Format(LOCTEXT("AssetTip", "{0}\n{1}\nDouble-click to open it"), FText::FromString(AnimationTask.Asset->GetName()), AnimationTask.Asset->GetClass()->GetDisplayNameText()))
			[
				SNew(SImage)
				.Image(FStyle::AssetIcon(AnimationTask.Asset, false))
				.DesiredSizeOverride(FVector2D(11.0f, 11.0f))
			],
			[this, Item]()
			{
				if (const TSharedPtr<FStateTreeViewModel> BadgeViewModel = Binding->GetViewModel(); BadgeViewModel.IsValid() && Item.IsValid())
				{
					SelectState(*BadgeViewModel, Item.Get());
				}
			});
	}

	Row->SetContent(
		SNew(SBox)
		.HeightOverride(Private::RowHeight)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			.HAlign(HAlign_Left)
			[
				SNew(Private::SOutlinerGuides).Guides(Guides)
			]
			+ SOverlay::Slot()
			.HAlign(HAlign_Left)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(Guides.Depth * Private::IndentPerLevel + Private::ChevronInset, 0.0f, 0.0f, 0.0f)
				[
					Chevron
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					NameWidget
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.0f, 0.0f, 0.0f, 0.0f)
				[
					AssetBadge
				]
			]
		]);
	return Row;
}

TSharedRef<SWidget> SStateTreeOutlinerUX::MakeRenameEditor(FItem Item)
{
	const UStateTreeState* State = Item.Get();
	TSharedRef<SEditableTextBox> Editor = SNew(SEditableTextBox)
		.AddMetaData<FTagMetaData>(FTagMetaData("UX.OutlinerRename"))
		.Style(&FStyle::RenameTextBoxStyle())
		.Text(State ? FText::FromName(State->Name) : FText::GetEmpty())
		.SelectAllTextWhenFocused(true)
		.OnTextCommitted(this, &SStateTreeOutlinerUX::CommitRename, Item)
		.OnKeyDownHandler_Lambda([this](const FGeometry&, const FKeyEvent& KeyEvent)
		{
			// Escape leaves the name as it was; the editor's own Escape only clears its text selection first
			if (KeyEvent.GetKey() == EKeys::Escape)
			{
				bRenameCancelled = true;
				RenamingItem.Reset();
				RequestRefresh();
				return FReply::Handled();
			}
			return FReply::Unhandled();
		});

	// Focus is taken once, when renaming starts, not on every rebuild of the row
	if (bFocusRenameEditor)
	{
		bFocusRenameEditor = false;
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([WeakEditor = TWeakPtr<SEditableTextBox>(Editor)](double, float)
		{
			if (const TSharedPtr<SEditableTextBox> PinnedEditor = WeakEditor.Pin())
			{
				FSlateApplication::Get().SetKeyboardFocus(PinnedEditor, EFocusCause::SetDirectly);
			}
			return EActiveTimerReturnType::Stop;
		}));
	}
	return SNew(SBox).MinDesiredWidth(140.0f)[Editor];
}

void SStateTreeOutlinerUX::GetItemChildren(FItem Item, TArray<FItem>& OutChildren) const
{
	if (const UStateTreeState* State = Item.Get())
	{
		for (UStateTreeState* Child : State->Children)
		{
			if (Child)
			{
				OutChildren.Add(Child);
			}
		}
	}
}

void SStateTreeOutlinerUX::HandleSelectionChanged(FItem Item, ESelectInfo::Type SelectInfo)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (!ViewModel.IsValid() || bSyncingSelection || SelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	TGuardValue<bool> Guard(bSyncingSelection, true);
	if (UStateTreeState* State = Item.Get())
	{
		SelectState(*ViewModel, State);
		return;
	}

	// A click on empty space clears the shared selection too, so Details and the other views follow
	FStateTreeViewModel::FSelectInfo ClearInfo;
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	ClearInfo.bSkipUpdatingViewState = true;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	ViewModel->SetSelection(TArray<TWeakObjectPtr<UStateTreeState>>(), ClearInfo);
}

void SStateTreeOutlinerUX::HandleClick(FItem Item)
{
	// A row the tree already shows as selected raises no selection change, yet another view may have moved the selection
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	UStateTreeState* State = Item.Get();
	if (ViewModel.IsValid() && State && !ViewModel->IsSelected(State))
	{
		TGuardValue<bool> Guard(bSyncingSelection, true);
		SelectState(*ViewModel, State);
	}
}

void SStateTreeOutlinerUX::HandleDoubleClick(FItem Item)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (ViewModel.IsValid() && Item.IsValid())
	{
		CentreOnState(*ViewModel, Item.Get());
	}
}

void SStateTreeOutlinerUX::HandleExpansionChanged(FItem Item, bool bExpanded)
{
	ChevronToggleTimes.Add(Item, FSlateApplication::Get().GetCurrentTime());
	if (bExpanded)
	{
		Collapsed.Remove(Item);
	}
	else
	{
		Collapsed.Add(Item);
	}
}

FReply SStateTreeOutlinerUX::HandleRowDragDetected(const FGeometry& Geometry, const FPointerEvent& MouseEvent, FItem Item)
{
	UStateTreeState* State = Item.Get();
	if (State == nullptr || RenamingItem == Item)
	{
		return FReply::Unhandled();
	}
	return FReply::Handled().BeginDragDrop(FStateDragDropOp::New(*State));
}

FText SStateTreeOutlinerUX::GetDropRefusal(const UStateTreeState& Dragged, const UStateTreeState& Target) const
{
	if (Dragged.Parent == nullptr)
	{
		return LOCTEXT("RootMove", "Root is the tree itself \u2014 it cannot be moved.");
	}
	if (Private::IsInSubtree(&Target, &Dragged))
	{
		return LOCTEXT("OwnChild", "Cannot re-parent a state into its own child.");
	}
	return FText::GetEmpty();
}

EItemDropZone SStateTreeOutlinerUX::ResolveLeafZone(const FDragDropEvent& DragDropEvent, EItemDropZone Zone, FItem Target) const
{
	const UStateTreeState* TargetState = Target.Get();
	if (Zone != EItemDropZone::OntoItem || TargetState == nullptr || Private::HasChildren(*TargetState) || TargetState->Parent == nullptr)
	{
		return Zone;
	}
	if (const TSharedPtr<ITableRow> Row = Tree->WidgetFromItem(Target))
	{
		const FGeometry& Geometry = Row->AsWidget()->GetTickSpaceGeometry();
		const float LocalY = Geometry.AbsoluteToLocal(DragDropEvent.GetScreenSpacePosition()).Y;
		return LocalY < Geometry.GetLocalSize().Y * 0.5f ? EItemDropZone::AboveItem : EItemDropZone::BelowItem;
	}
	return EItemDropZone::BelowItem;
}

TOptional<EItemDropZone> SStateTreeOutlinerUX::CanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone Zone, FItem Target)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	const TSharedPtr<FDragDropOperation> Operation = DragDropEvent.GetOperation();
	const UStateTreeState* TargetState = Target.Get();
	const UStateTreeState* Dragged = ViewModel.IsValid() && Operation.IsValid() && IsStateDrag(*Operation) ? GetDraggedState(*Operation, *ViewModel) : nullptr;
	if (Dragged == nullptr || TargetState == nullptr)
	{
		return {};
	}

	// A refused drop still shows where it would land, in red, and the drag says why; letting go explains it again
	const FText Refusal = GetDropRefusal(*Dragged, *TargetState);
	RefusedDropTarget = Refusal.IsEmpty() ? FItem() : Target;
	if (const TSharedPtr<FDecoratedDragDropOp> Decorated = DragDropEvent.GetOperationAs<FDecoratedDragDropOp>())
	{
		if (Refusal.IsEmpty())
		{
			Decorated->ResetToDefaultToolTip();
		}
		else
		{
			Decorated->SetToolTip(Refusal, FAppStyle::GetBrush("Graph.ConnectorFeedback.Error"));
		}
	}
	return ResolveLeafZone(DragDropEvent, Zone, Target);
}

FReply SStateTreeOutlinerUX::AcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone Zone, FItem Target)
{
	RefusedDropTarget.Reset();
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	UStateTreeState* TargetState = Target.Get();
	UStateTreeState* Dragged = ViewModel.IsValid() && DragDropEvent.GetOperation().IsValid() ? GetDraggedState(*DragDropEvent.GetOperation(), *ViewModel) : nullptr;
	if (Dragged == nullptr || TargetState == nullptr)
	{
		return FReply::Unhandled();
	}
	const FText Refusal = GetDropRefusal(*Dragged, *TargetState);
	if (!Refusal.IsEmpty())
	{
		ShowToast(Refusal);
		return FReply::Handled();
	}

	SelectState(*ViewModel, Dragged);
	if (TargetState->Parent == nullptr)
	{
		// Above or below the Root means first inside it
		if (Zone != EItemDropZone::OntoItem)
		{
			if (!TargetState->Children.IsEmpty() && TargetState->Children[0] != Dragged)
			{
				ViewModel->MoveSelectedStatesBefore(TargetState->Children[0]);
			}
			return FReply::Handled();
		}
		ViewModel->MoveSelectedStatesInto(TargetState);
	}
	else if (Zone == EItemDropZone::AboveItem)
	{
		ViewModel->MoveSelectedStatesBefore(TargetState);
	}
	else if (Zone == EItemDropZone::BelowItem)
	{
		ViewModel->MoveSelectedStatesAfter(TargetState);
	}
	else
	{
		ViewModel->MoveSelectedStatesInto(TargetState);
	}
	return FReply::Handled();
}

UStateTreeState* SStateTreeOutlinerUX::GetCommandState() const
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	return ViewModel.IsValid() ? Commands::GetCommandState(*ViewModel) : nullptr;
}

void SStateTreeOutlinerUX::AddBeside(EAddKind Kind)
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	UStateTreeState* Command = GetCommandState();
	if (ViewModel.IsValid() && Command)
	{
		if (Command->Parent == nullptr)
		{
			Collapsed.Remove(FItem(Command));
		}
		BeginRename(Commands::AddBeside(*ViewModel, *Command, Kind == EAddKind::Group));
	}
}

void SStateTreeOutlinerUX::AddChild(UStateTreeState& Parent, EAddKind Kind)
{
	if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
	{
		Collapsed.Remove(FItem(&Parent));
		BeginRename(Commands::AddChild(*ViewModel, Parent, Kind == EAddKind::Group));
	}
}

void SStateTreeOutlinerUX::MakeGroup(UStateTreeState& State)
{
	if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
	{
		Collapsed.Remove(FItem(&State));
		Commands::MakeGroup(*ViewModel, State);
	}
}

void SStateTreeOutlinerUX::MakeState(UStateTreeState& State)
{
	Commands::MakeState(State);
}

void SStateTreeOutlinerUX::CycleType(UStateTreeState& State)
{
	if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
	{
		Collapsed.Remove(FItem(&State));
		Commands::CycleType(*ViewModel, State);
	}
}

void SStateTreeOutlinerUX::DeleteSelected()
{
	if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
	{
		Commands::DeleteSelection(*ViewModel);
	}
}

void SStateTreeOutlinerUX::DuplicateSelected()
{
	if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
	{
		Commands::DuplicateSelection(*ViewModel);
	}
}

void SStateTreeOutlinerUX::OpenNewTransitionMenu(UStateTreeState& Owner)
{
	if (const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel())
	{
		Edits::OpenNewTransitionPicker(SharedThis(this), *ViewModel, Owner);
	}
}

void SStateTreeOutlinerUX::AddTypeEntry(FMenuBuilder& MenuBuilder, const FText& Label, const FText& ToolTip, EStateKind Kind, const FUIAction& Action)
{
	MenuBuilder.AddMenuEntry(Label, ToolTip, FSlateIcon(FStyle::Get().GetStyleSetName(), Kind == EStateKind::Group ? "TypeIcon.Group" : "TypeIcon.State"), Action);
}

void SStateTreeOutlinerUX::AddConduitEntry(FMenuBuilder& MenuBuilder, const FText& Label)
{
	MenuBuilder.AddMenuEntry(Label, NotInUAFTip(LOCTEXT("ConduitWhy", "a conduit only routes transitions. The closest today is a state whose Selection Behavior is Try Follow Transitions.")),
		FSlateIcon(FStyle::Get().GetStyleSetName(), "TypeIcon.Conduit"), FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]() { return false; })));
}

TSharedPtr<SWidget> SStateTreeOutlinerUX::MakeContextMenu()
{
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (!ViewModel.IsValid())
	{
		return nullptr;
	}

	// Right-clicking blank space lands on the Root, so "add something at the top level" is the same menu
	const TArray<FItem> Selected = Tree->GetSelectedItems();
	UStateTreeState* State = Selected.IsEmpty() ? (Roots.IsEmpty() ? nullptr : Roots[0].Get()) : Selected[0].Get();
	if (State == nullptr)
	{
		return nullptr;
	}
	if (Selected.IsEmpty())
	{
		SelectState(*ViewModel, State);
	}

	const EStateKind Kind = GetStateKind(*State);
	const bool bRoot = Kind == EStateKind::Root;
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	const bool bCentred = ViewModel->GetViewState() == State;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	const TWeakObjectPtr<UStateTreeState> WeakState = State;
	auto WithState = [this, WeakState](void (SStateTreeOutlinerUX::*Action)(UStateTreeState&))
	{
		return FExecuteAction::CreateSPLambda(this, [this, WeakState, Action]()
		{
			if (UStateTreeState* MenuState = WeakState.Get())
			{
				(this->*Action)(*MenuState);
			}
		});
	};
	auto Enabled = [](bool bEnabled) { return FCanExecuteAction::CreateLambda([bEnabled]() { return bEnabled; }); };
	auto CentreThen = [this, WeakState](TFunction<TSharedRef<SWidget>(FStateTreeViewModel&, UStateTreeState&)> MakePicker)
	{
		return FExecuteAction::CreateSPLambda(this, [this, WeakState, MakePicker]()
		{
			const TSharedPtr<FStateTreeViewModel> MenuViewModel = Binding->GetViewModel();
			UStateTreeState* MenuState = WeakState.Get();
			if (MenuViewModel.IsValid() && MenuState)
			{
				// The pick lands on the centre card, so what was just added is on screen
				CentreOnState(*MenuViewModel, MenuState);
				ShowMenuAtCursor(SharedThis(this), MakePicker(*MenuViewModel, *MenuState));
			}
		});
	};

	FMenuBuilder MenuBuilder(true, nullptr);
	MenuBuilder.BeginSection(NAME_None, FText::Format(LOCTEXT("MenuHeading", "{0} \u2014 {1}"), GetKindLabel(Kind), FText::FromName(State->Name)));
	MenuBuilder.AddMenuEntry(LOCTEXT("OpenInScv", "Open in State Centric View  (Dbl-click)"), bCentred ? LOCTEXT("AlreadyCentred", "It is already in the centre.") : FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateSPLambda(this, [this, WeakState]()
	{
		const TSharedPtr<FStateTreeViewModel> MenuViewModel = Binding->GetViewModel();
		if (MenuViewModel.IsValid() && WeakState.IsValid())
		{
			CentreOnState(*MenuViewModel, WeakState.Get());
		}
	}), Enabled(!bCentred)));
	MenuBuilder.AddSeparator();

	AddTypeEntry(MenuBuilder, LOCTEXT("AddChildState", "Add State"), LOCTEXT("AddChildStateTip", "Add a state inside this one; a state with children is a Group"), EStateKind::State, FUIAction(FExecuteAction::CreateSPLambda(this, [this, WeakState]()
	{
		if (UStateTreeState* MenuState = WeakState.Get())
		{
			AddChild(*MenuState, EAddKind::State);
		}
	})));
	AddTypeEntry(MenuBuilder, LOCTEXT("AddChildGroup", "Add Group"), LOCTEXT("AddChildGroupTip", "Add a group inside this one; it starts with one state"), EStateKind::Group, FUIAction(FExecuteAction::CreateSPLambda(this, [this, WeakState]()
	{
		if (UStateTreeState* MenuState = WeakState.Get())
		{
			AddChild(*MenuState, EAddKind::Group);
		}
	})));
	AddConduitEntry(MenuBuilder, LOCTEXT("AddChildConduit", "Add Conduit"));
	MenuBuilder.AddSeparator();

	MenuBuilder.AddMenuEntry(LOCTEXT("AddSibling", "Add Sibling State"), LOCTEXT("AddSiblingTip", "Parked \u2014 the toolbar's + adds a node beside the selected one."), FSlateIcon(), FUIAction(FExecuteAction(), Enabled(false)));
	MenuBuilder.AddMenuEntry(LOCTEXT("AddTransition", "Add Transition..."), FText::GetEmpty(), FSlateIcon(), FUIAction(WithState(&SStateTreeOutlinerUX::OpenNewTransitionMenu), Enabled(!bRoot)));
	MenuBuilder.AddSeparator();

	// All three types, the current one greyed, so the list reads the same every time; (G) marks the one G steps to
	const bool bHasChildren = Private::HasChildren(*State);
	const bool bCanMakeState = !bRoot && Kind == EStateKind::Group && !bHasChildren;
	const bool bCanMakeGroup = !bRoot && Kind == EStateKind::State;
	MenuBuilder.AddMenuEntry(bCanMakeState ? LOCTEXT("MakeStateG", "Make State  (G)") : LOCTEXT("MakeStatePlain", "Make State"),
		Kind == EStateKind::Group && bHasChildren ? LOCTEXT("MakeStateRefusal", "Move its child states out first: a State holds none.") : FText::GetEmpty(), FSlateIcon(),
		FUIAction(WithState(&SStateTreeOutlinerUX::MakeState), Enabled(bCanMakeState)));
	MenuBuilder.AddMenuEntry(bCanMakeGroup ? LOCTEXT("MakeGroupG", "Make Group  (G)") : LOCTEXT("MakeGroupPlain", "Make Group"), LOCTEXT("MakeGroupTip", "Adds a first state inside it; its tasks stay"), FSlateIcon(),
		FUIAction(WithState(&SStateTreeOutlinerUX::MakeGroup), Enabled(bCanMakeGroup)));
	MenuBuilder.AddMenuEntry(LOCTEXT("MakeConduit", "Make Conduit"), NotInUAFTip(LOCTEXT("ConduitWhy", "a conduit only routes transitions. The closest today is a state whose Selection Behavior is Try Follow Transitions.")), FSlateIcon(), FUIAction(FExecuteAction(), Enabled(false)));
	MenuBuilder.AddSeparator();

	const UStateTreeState* PoseOwner = FindAnimationOwner(*State);
	const bool bCanAnimate = Kind == EStateKind::State && PoseOwner == nullptr;
	const FText AnimLabel = PoseOwner
		? FText::Format(LOCTEXT("SetAnimTaskOwned", "Set Animation Task...   ({0} plays the pose)"), FText::FromName(PoseOwner->Name))
		: LOCTEXT("SetAnimTask", "Set Animation Task...");
	MenuBuilder.AddMenuEntry(AnimLabel, FText::GetEmpty(), FSlateIcon(), FUIAction(CentreThen([](FStateTreeViewModel&, UStateTreeState& MenuState) { return MakeAnimationAssetPicker(MenuState); }), Enabled(bCanAnimate)));
	MenuBuilder.AddMenuEntry(LOCTEXT("AddEnterCondition", "Add Enter Condition..."), bRoot ? LOCTEXT("RootNoEnter", "The Root is always entered; it has no enter conditions.") : FText::GetEmpty(), FSlateIcon(),
		FUIAction(CentreThen([](FStateTreeViewModel& MenuViewModel, UStateTreeState& MenuState) { return MakeConditionPickerMenu(MenuViewModel, MenuState, FGuid()); }), Enabled(!bRoot)));
	for (const ETaskPhase Phase : { ETaskPhase::OnEnter, ETaskPhase::OnUpdate, ETaskPhase::OnExit })
	{
		MenuBuilder.AddMenuEntry(FText::Format(LOCTEXT("AddPhaseTask", "Add {0} Task..."), GetPhaseLabel(Phase)), FText::GetEmpty(), FSlateIcon(),
			FUIAction(CentreThen([Phase](FStateTreeViewModel& MenuViewModel, UStateTreeState& MenuState) { return MakeTaskPickerMenu(MenuViewModel, MenuState, Phase); })));
	}
	MenuBuilder.AddSeparator();

	MenuBuilder.AddMenuEntry(LOCTEXT("Rename", "Rename  (F2)"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateSPLambda(this, [this, WeakState]() { BeginRename(WeakState.Get()); })));
	MenuBuilder.AddMenuEntry(LOCTEXT("Duplicate", "Duplicate  (Ctrl+D)"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SStateTreeOutlinerUX::DuplicateSelected), Enabled(!bRoot)));
	MenuBuilder.AddMenuEntry(LOCTEXT("Delete", "Delete  (Del)"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SStateTreeOutlinerUX::DeleteSelected), Enabled(!bRoot)));
	MenuBuilder.EndSection();
	return MenuBuilder.MakeWidget();
}

void SStateTreeOutlinerUX::BeginRename(UStateTreeState* State)
{
	if (State == nullptr)
	{
		return;
	}
	RenamingItem = State;
	bRenameCancelled = false;
	bFocusRenameEditor = true;
	for (UStateTreeState* Parent = State->Parent; Parent; Parent = Parent->Parent)
	{
		Collapsed.Remove(FItem(Parent));
	}
	RequestRefresh();
}

void SStateTreeOutlinerUX::CommitRename(const FText& NewName, ETextCommit::Type CommitType, FItem Item)
{
	// The row rebuild after Escape moves focus away, which commits; that one must not rename
	if (bRenameCancelled)
	{
		bRenameCancelled = false;
		return;
	}
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	RenamingItem.Reset();
	if (CommitType != ETextCommit::OnCleared && ViewModel.IsValid() && Item.IsValid())
	{
		Edits::RenameState(*ViewModel, *Item.Get(), NewName);
	}
	RequestRefresh();
}

FReply SStateTreeOutlinerUX::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	// Keys typed into the rename field are the field's, never outliner commands (Ctrl+D would duplicate the state)
	const TSharedPtr<FStateTreeViewModel> ViewModel = Binding->GetViewModel();
	if (RenamingItem.IsValid() || !ViewModel.IsValid())
	{
		return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
	}

	Commands::FViewHooks Hooks;
	Hooks.MenuParent = SharedThis(this);
	Hooks.BeginRename = [this](UStateTreeState& State) { BeginRename(&State); };
	Hooks.AfterAdd = [this](UStateTreeState& State) { BeginRename(&State); };
	const FReply Reply = Commands::HandleKey(*ViewModel, InKeyEvent, Hooks);
	return Reply.IsEventHandled() ? Reply : SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}
}

#undef LOCTEXT_NAMESPACE
