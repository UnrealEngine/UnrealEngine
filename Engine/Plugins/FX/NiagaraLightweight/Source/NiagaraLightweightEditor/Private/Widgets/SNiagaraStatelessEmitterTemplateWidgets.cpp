// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraStatelessEmitterTemplateWidgets.h"
#include "NiagaraStatelessEmitterTemplateAsset.h"
#include "Stateless/NiagaraStatelessCommon.h"
#include "Stateless/NiagaraStatelessEmitterTemplate.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "ViewModels/NiagaraStatelessEmitterTemplateViewModel.h"
#include "Widgets/NiagaraHLSLSyntaxHighlighter.h"
#include "Widgets/SNiagaraParameterName.h"
#include "NiagaraEditorUtilities.h"

#include "ComputeFramework/ComputeKernelCompileResult.h"
#include "ComputeFramework/ComputeKernelShader.h"
#include "Shader.h"
#include "UObject/UObjectIterator.h"
#include "Components/VerticalBox.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/ConfigCacheIni.h"
#include "SDropTarget.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"
#include "Styling/AppStyle.h"
#include "DetailsViewArgs.h"
#include "IDetailsView.h"
#include "PropertyEditorModule.h"


#define LOCTEXT_NAMESPACE "NiagaraStatelessEmitterTemplateWidgets"

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

namespace NiagaraStatelessEmitterTemplateModulesPrivate
{
	// Set per module class as UCLASS(meta = (NiagaraStatelessCategory = "...")).
	const TCHAR* CategoryMetaDataKey = TEXT("NiagaraStatelessCategory");

	const TCHAR* PaletteConfigSection = TEXT("NiagaraStatelessEmitterTemplateEditor");
	const TCHAR* PaletteCategorizedConfigKey = TEXT("bPaletteCategorized");

	FText GetModuleDisplayName(const UClass* ModuleClass)
	{
		if (!ModuleClass)
		{
			return LOCTEXT("UnknownModule", "Unknown");
		}
		const FText Display = ModuleClass->GetDisplayNameText();
		if (!Display.IsEmpty())
		{
			return Display;
		}
		FString Name = ModuleClass->GetName();
		Name.RemoveFromStart(TEXT("NiagaraStatelessModule_"));
		return FText::FromString(Name);
	}

	FText GetModuleCategory(const UClass* ModuleClass)
	{
		const FString Category = ModuleClass ? ModuleClass->GetMetaData(CategoryMetaDataKey) : FString();
		return Category.IsEmpty() ? LOCTEXT("UncategorizedCategory", "Uncategorized") : FText::FromString(Category);
	}

	class FStatelessModuleDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FStatelessModuleDragDropOp, FDecoratedDragDropOp)

		// INDEX_NONE when the drag originated from the palette rather than the template list.
		int32 SourceIndex = INDEX_NONE;
		TWeakObjectPtr<UClass> ModuleClass;

		bool IsReorder() const { return SourceIndex != INDEX_NONE; }

		static TSharedRef<FStatelessModuleDragDropOp> New(int32 InSourceIndex, UClass* InModuleClass, FText InLabel)
		{
			TSharedRef<FStatelessModuleDragDropOp> Op = MakeShared<FStatelessModuleDragDropOp>();
			Op->SourceIndex = InSourceIndex;
			Op->ModuleClass = InModuleClass;
			Op->DefaultHoverText = InLabel;
			Op->CurrentHoverText = InLabel;
			Op->Construct();
			return Op;
		}
	};
}

void SNiagaraStatelessEmitterTemplateModules::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	check(ViewModel.IsValid());
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateModules::RefreshList);

	BuildPalette();
	RefreshList();

	ChildSlot
	[
		SNew(SSplitter)
		.Orientation(Orient_Vertical)
		+ SSplitter::Slot()
		.Value(0.6f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(8.0f, 4.0f)
			[
				SNew(STextBlock)
				.Text(this, &SNiagaraStatelessEmitterTemplateModules::GetActiveModuleCountText)
				.TextStyle(FAppStyle::Get(), "SmallText.Subdued")
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				// Wraps the list so drops landing past the last row bubble up here and append.
				SNew(SDropTarget)
				.OnAllowDrop(this, &SNiagaraStatelessEmitterTemplateModules::OnPanelAllowDrop)
				.OnIsRecognized(this, &SNiagaraStatelessEmitterTemplateModules::OnPanelAllowDrop)
				.OnDropped(this, &SNiagaraStatelessEmitterTemplateModules::OnPanelDrop)
				[
					SNew(SOverlay)
					+ SOverlay::Slot()
					[
						SAssignNew(ListView, SListView<TSharedPtr<FModuleEntry>>)
						.ListItemsSource(&Entries)
						.SelectionMode(ESelectionMode::Single)
						.OnGenerateRow(this, &SNiagaraStatelessEmitterTemplateModules::OnGenerateRow)
					]
					+ SOverlay::Slot()
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Visibility(this, &SNiagaraStatelessEmitterTemplateModules::GetEmptyListHintVisibility)
						.Text(LOCTEXT("EmptyModuleListHint", "Add modules from the palette below"))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
				]
			]
		]
		+ SSplitter::Slot()
		.Value(0.4f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Orientation(Orient_Horizontal)
				.Thickness(1.0f)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(4.0f, 4.0f, 4.0f, 2.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SNew(SSearchBox)
					.HintText(LOCTEXT("PaletteSearchHint", "Search modules..."))
					.OnTextChanged(this, &SNiagaraStatelessEmitterTemplateModules::OnPaletteSearchTextChanged)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SCheckBox)
					.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
					.ToolTipText(LOCTEXT("PaletteCategorizedTip", "Group the palette by module category"))
					.IsChecked(this, &SNiagaraStatelessEmitterTemplateModules::IsPaletteCategorized)
					.OnCheckStateChanged(this, &SNiagaraStatelessEmitterTemplateModules::OnPaletteCategorizedChanged)
					.Padding(FMargin(6.0f, 2.0f))
					[
						SNew(STextBlock).Text(LOCTEXT("PaletteCategorized", "Categories"))
					]
				]
			]
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SAssignNew(PaletteTreeView, STreeView<TSharedPtr<FPaletteEntry>>)
				.TreeItemsSource(&PaletteRoots)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SNiagaraStatelessEmitterTemplateModules::OnGeneratePaletteRow)
				.OnGetChildren(this, &SNiagaraStatelessEmitterTemplateModules::OnGetPaletteChildren)
				.OnMouseButtonDoubleClick(this, &SNiagaraStatelessEmitterTemplateModules::OnPaletteRowDoubleClicked)
			]
		]
	];
}

SNiagaraStatelessEmitterTemplateModules::~SNiagaraStatelessEmitterTemplateModules()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
}

void SNiagaraStatelessEmitterTemplateModules::RefreshList()
{
	Entries.Reset();
	if (UNiagaraStatelessEmitterTemplate* Template = ViewModel->GetTemplateForEdit())
	{
		TConstArrayView<TObjectPtr<UClass>> Modules = Template->GetModules();
		Entries.Reserve(Modules.Num());
		for (int32 Index = 0; Index < Modules.Num(); ++Index)
		{
			TSharedRef<FModuleEntry> Entry = MakeShared<FModuleEntry>();
			Entry->Index = Index;
			Entry->ModuleClass = Modules[Index];
			Entries.Add(Entry);
		}
	}
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}

	RefreshPaletteActiveCounts();
}

FText SNiagaraStatelessEmitterTemplateModules::GetActiveModuleCountText() const
{
	return FText::Format(LOCTEXT("ActiveModuleCountFmt", "Template Modules ({0})"), FText::AsNumber(Entries.Num()));
}

TSharedRef<ITableRow> SNiagaraStatelessEmitterTemplateModules::OnGenerateRow(TSharedPtr<FModuleEntry> Entry, const TSharedRef<STableViewBase>& Owner)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;

	const int32 Index = Entry->Index;

	return
		SNew(STableRow<TSharedPtr<FModuleEntry>>, Owner)
		.OnDragDetected(this, &SNiagaraStatelessEmitterTemplateModules::OnRowDragDetected, Index)
		.OnCanAcceptDrop(this, &SNiagaraStatelessEmitterTemplateModules::OnRowCanAcceptDrop)
		.OnAcceptDrop(this, &SNiagaraStatelessEmitterTemplateModules::OnRowAcceptDrop)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.Padding(8.0f, 4.0f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(GetModuleDisplayName(Entry->ModuleClass.Get()))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(4.0f, 2.0f, 6.0f, 2.0f)
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("RemoveTip", "Remove module"))
					.OnClicked(this, &SNiagaraStatelessEmitterTemplateModules::Remove, Index)
					.ContentPadding(2.0f)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Delete"))
						.ColorAndOpacity(FSlateColor::UseForeground())
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SSeparator)
				.Orientation(Orient_Horizontal)
				.Thickness(1.0f)
				.SeparatorImage(FAppStyle::Get().GetBrush("Menu.Separator"))
			]
		];
}

void SNiagaraStatelessEmitterTemplateModules::BuildPalette()
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;

	const auto SortByDisplayName =
		[](const TSharedPtr<FPaletteEntry>& A, const TSharedPtr<FPaletteEntry>& B)
		{
			return A->DisplayName.CompareTo(B->DisplayName) < 0;
		};

	PaletteModules.Reset();
	PaletteCategories.Reset();
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Candidate = *It;
		if (!Candidate
			|| !Candidate->IsChildOf(UNiagaraStatelessModule::StaticClass())
			|| Candidate->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			continue;
		}

		TSharedRef<FPaletteEntry> Entry = MakeShared<FPaletteEntry>();
		Entry->ModuleClass = Candidate;
		Entry->DisplayName = GetModuleDisplayName(Candidate);
		Entry->ToolTip = Candidate->GetToolTipText();
		PaletteModules.Add(Entry);

		const FText CategoryName = GetModuleCategory(Candidate);
		TSharedPtr<FPaletteEntry>* Category = PaletteCategories.FindByPredicate(
			[&CategoryName](const TSharedPtr<FPaletteEntry>& Existing)
			{
				return Existing->DisplayName.EqualTo(CategoryName);
			}
		);
		if (Category == nullptr)
		{
			TSharedRef<FPaletteEntry> NewCategory = MakeShared<FPaletteEntry>();
			NewCategory->DisplayName = CategoryName;
			NewCategory->bIsCategory = true;
			Category = &PaletteCategories.Add_GetRef(NewCategory);
		}
		(*Category)->Children.Add(Entry);
	}

	PaletteModules.Sort(SortByDisplayName);
	PaletteCategories.Sort(SortByDisplayName);
	for (const TSharedPtr<FPaletteEntry>& Category : PaletteCategories)
	{
		Category->Children.Sort(SortByDisplayName);
	}

	GConfig->GetBool(PaletteConfigSection, PaletteCategorizedConfigKey, bPaletteCategorized, GEditorPerProjectIni);

	RefreshPaletteFiltered();
}

void SNiagaraStatelessEmitterTemplateModules::RefreshPaletteActiveCounts()
{
	for (const TSharedPtr<FPaletteEntry>& Entry : PaletteModules)
	{
		Entry->ActiveCount = 0;
		for (const TSharedPtr<FModuleEntry>& Active : Entries)
		{
			if (Active->ModuleClass.Get() == Entry->ModuleClass.Get())
			{
				++Entry->ActiveCount;
			}
		}
	}
}

void SNiagaraStatelessEmitterTemplateModules::RefreshPaletteFiltered()
{
	const auto PassesFilter =
		[this](const TSharedPtr<FPaletteEntry>& Entry)
		{
			return PaletteFilter.IsEmpty() || Entry->DisplayName.ToString().Contains(PaletteFilter);
		};

	PaletteRoots.Reset();
	if (!bPaletteCategorized)
	{
		PaletteRoots.Reserve(PaletteModules.Num());
		for (const TSharedPtr<FPaletteEntry>& Entry : PaletteModules)
		{
			if (PassesFilter(Entry))
			{
				PaletteRoots.Add(Entry);
			}
		}
		return;
	}

	PaletteRoots.Reserve(PaletteCategories.Num());
	for (const TSharedPtr<FPaletteEntry>& Category : PaletteCategories)
	{
		Category->FilteredChildren.Reset();
		for (const TSharedPtr<FPaletteEntry>& Entry : Category->Children)
		{
			if (PassesFilter(Entry))
			{
				Category->FilteredChildren.Add(Entry);
			}
		}
		if (Category->FilteredChildren.Num() > 0)
		{
			PaletteRoots.Add(Category);
			if (PaletteTreeView.IsValid())
			{
				// Expand only while searching, so matches are never hidden; otherwise return to the collapsed default.
				PaletteTreeView->SetItemExpansion(Category, !PaletteFilter.IsEmpty());
			}
		}
	}
}

void SNiagaraStatelessEmitterTemplateModules::OnGetPaletteChildren(TSharedPtr<FPaletteEntry> Entry, TArray<TSharedPtr<FPaletteEntry>>& OutChildren)
{
	OutChildren = Entry->FilteredChildren;
}

void SNiagaraStatelessEmitterTemplateModules::OnPaletteSearchTextChanged(const FText& InText)
{
	PaletteFilter = InText.ToString();
	RefreshPaletteFiltered();
	if (PaletteTreeView.IsValid())
	{
		PaletteTreeView->RequestTreeRefresh();
	}
}

ECheckBoxState SNiagaraStatelessEmitterTemplateModules::IsPaletteCategorized() const
{
	return bPaletteCategorized ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraStatelessEmitterTemplateModules::OnPaletteCategorizedChanged(ECheckBoxState NewState)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;

	bPaletteCategorized = NewState == ECheckBoxState::Checked;
	GConfig->SetBool(PaletteConfigSection, PaletteCategorizedConfigKey, bPaletteCategorized, GEditorPerProjectIni);

	RefreshPaletteFiltered();
	if (PaletteTreeView.IsValid())
	{
		PaletteTreeView->RequestTreeRefresh();
	}
}

TSharedRef<ITableRow> SNiagaraStatelessEmitterTemplateModules::OnGeneratePaletteRow(TSharedPtr<FPaletteEntry> Entry, const TSharedRef<STableViewBase>& Owner)
{
	const TSharedRef<STableRow<TSharedPtr<FPaletteEntry>>> Row =
		SNew(STableRow<TSharedPtr<FPaletteEntry>>, Owner)
		.ToolTipText(Entry->ToolTip)
		.OnDragDetected(this, &SNiagaraStatelessEmitterTemplateModules::OnPaletteRowDragDetected, Entry);

	if (Entry->bIsCategory)
	{
		const auto GetCategoryCountText = [Entry]()
		{
			return FText::AsNumber(Entry->FilteredChildren.Num());
		};

		Row->SetRowContent(
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SExpanderArrow, Row)
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(2.0f, 3.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Entry->DisplayName)
				.TextStyle(FAppStyle::Get(), "NormalText.Important")
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(6.0f, 3.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda(GetCategoryCountText)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		);
		return Row;
	}

	const auto GetActiveCountText = [Entry]()
	{
		return Entry->ActiveCount > 0 ? FText::Format(LOCTEXT("PaletteActiveCountFmt", "active: {0}"), FText::AsNumber(Entry->ActiveCount)) : FText::GetEmpty();
	};

	Row->SetRowContent(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(SExpanderArrow, Row)
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(2.0f, 3.0f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock).Text(Entry->DisplayName)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(6.0f, 3.0f)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text_Lambda(GetActiveCountText)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(4.0f, 2.0f, 6.0f, 2.0f)
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ToolTipText(LOCTEXT("PaletteAddTip", "Append this module to the template"))
			.OnClicked(this, &SNiagaraStatelessEmitterTemplateModules::OnPaletteAddClicked, Entry)
			.ContentPadding(2.0f)
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.Plus"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
	);
	return Row;
}

FReply SNiagaraStatelessEmitterTemplateModules::OnPaletteAddClicked(TSharedPtr<FPaletteEntry> Entry)
{
	ViewModel->AddModule(Entry->ModuleClass.Get());
	return FReply::Handled();
}

void SNiagaraStatelessEmitterTemplateModules::OnPaletteRowDoubleClicked(TSharedPtr<FPaletteEntry> Entry)
{
	if (!Entry.IsValid())
	{
		return;
	}

	if (Entry->bIsCategory)
	{
		PaletteTreeView->SetItemExpansion(Entry, !PaletteTreeView->IsItemExpanded(Entry));
		return;
	}
	ViewModel->AddModule(Entry->ModuleClass.Get());
}

FReply SNiagaraStatelessEmitterTemplateModules::OnPaletteRowDragDetected(const FGeometry&, const FPointerEvent& Event, TSharedPtr<FPaletteEntry> Entry)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;
	if (!Event.IsMouseButtonDown(EKeys::LeftMouseButton) || !Entry.IsValid() || Entry->bIsCategory || !Entry->ModuleClass.IsValid())
	{
		return FReply::Unhandled();
	}
	return FReply::Handled().BeginDragDrop(FStatelessModuleDragDropOp::New(INDEX_NONE, Entry->ModuleClass.Get(), Entry->DisplayName));
}

FReply SNiagaraStatelessEmitterTemplateModules::Remove(int32 Index)
{
	ViewModel->RemoveModuleAt(Index);
	return FReply::Handled();
}

FReply SNiagaraStatelessEmitterTemplateModules::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Delete && ListView.IsValid())
	{
		TArray<TSharedPtr<FModuleEntry>> Selected = ListView->GetSelectedItems();
		if (Selected.Num() > 0 && Selected[0].IsValid())
		{
			ViewModel->RemoveModuleAt(Selected[0]->Index);
			return FReply::Handled();
		}
	}
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

FReply SNiagaraStatelessEmitterTemplateModules::OnRowDragDetected(const FGeometry&, const FPointerEvent& Event, int32 SourceIndex)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;
	if (!Event.IsMouseButtonDown(EKeys::LeftMouseButton) || !Entries.IsValidIndex(SourceIndex))
	{
		return FReply::Unhandled();
	}
	const FText Label = GetModuleDisplayName(Entries[SourceIndex]->ModuleClass.Get());
	return FReply::Handled().BeginDragDrop(FStatelessModuleDragDropOp::New(SourceIndex, Entries[SourceIndex]->ModuleClass.Get(), Label));
}

TOptional<EItemDropZone> SNiagaraStatelessEmitterTemplateModules::OnRowCanAcceptDrop(const FDragDropEvent& Event, EItemDropZone Zone, TSharedPtr<FModuleEntry> Target)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;
	TSharedPtr<FStatelessModuleDragDropOp> Op = Event.GetOperationAs<FStatelessModuleDragDropOp>();
	if (!Op.IsValid() || !Target.IsValid() || !Op->ModuleClass.IsValid())
	{
		return TOptional<EItemDropZone>();
	}
	if (Op->IsReorder() && Op->SourceIndex == Target->Index)
	{
		return TOptional<EItemDropZone>();
	}
	return Zone == EItemDropZone::OntoItem ? EItemDropZone::BelowItem : Zone;
}

FReply SNiagaraStatelessEmitterTemplateModules::OnRowAcceptDrop(const FDragDropEvent& Event, EItemDropZone Zone, TSharedPtr<FModuleEntry> Target)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;
	TSharedPtr<FStatelessModuleDragDropOp> Op = Event.GetOperationAs<FStatelessModuleDragDropOp>();
	if (!Op.IsValid() || !Target.IsValid())
	{
		return FReply::Unhandled();
	}

	int32 Dest = Target->Index + (Zone == EItemDropZone::BelowItem ? 1 : 0);
	if (!Op->IsReorder())
	{
		ViewModel->InsertModule(Op->ModuleClass.Get(), Dest);
		return FReply::Handled();
	}

	const int32 Source = Op->SourceIndex;
	if (Source < Dest)
	{
		--Dest;
	}
	ViewModel->MoveModule(Source, Dest);
	return FReply::Handled();
}

EVisibility SNiagaraStatelessEmitterTemplateModules::GetEmptyListHintVisibility() const
{
	return Entries.Num() == 0 ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
}

bool SNiagaraStatelessEmitterTemplateModules::IsPointerBelowLastRow(const FVector2f& AbsolutePosition) const
{
	if (Entries.Num() == 0 || !ListView.IsValid())
	{
		return true;
	}

	const TSharedPtr<ITableRow> LastRow = ListView->WidgetFromItem(Entries.Last());
	if (!LastRow.IsValid())
	{
		// The last row is scrolled out of view, so there is no empty space below it.
		return false;
	}

	const FGeometry& RowGeometry = LastRow->AsWidget()->GetTickSpaceGeometry();
	return AbsolutePosition.Y > RowGeometry.GetAbsolutePositionAtCoordinates(FVector2f(0.0f, 1.0f)).Y;
}

bool SNiagaraStatelessEmitterTemplateModules::OnPanelAllowDrop(TSharedPtr<FDragDropOperation> Operation) const
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;
	if (!Operation.IsValid() || !Operation->IsOfType<FStatelessModuleDragDropOp>())
	{
		return false;
	}
	return StaticCastSharedPtr<FStatelessModuleDragDropOp>(Operation)->ModuleClass.IsValid();
}

FReply SNiagaraStatelessEmitterTemplateModules::OnPanelDrop(const FGeometry&, const FDragDropEvent& Event)
{
	using namespace NiagaraStatelessEmitterTemplateModulesPrivate;
	TSharedPtr<FStatelessModuleDragDropOp> Op = Event.GetOperationAs<FStatelessModuleDragDropOp>();
	if (!Op.IsValid() || !Op->ModuleClass.IsValid() || !IsPointerBelowLastRow(Event.GetScreenSpacePosition()))
	{
		return FReply::Unhandled();
	}

	if (Op->IsReorder())
	{
		ViewModel->MoveModule(Op->SourceIndex, Entries.Num() - 1);
	}
	else
	{
		ViewModel->AddModule(Op->ModuleClass.Get());
	}
	return FReply::Handled();
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

void SNiagaraStatelessEmitterTemplateFeatures::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateFeatures::OnRebuildWidget);

	WeakAsset = Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate());
	if (UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get())
	{
		CompileCompleteHandle = Asset->OnKernelCompilationComplete().AddSP(this, &SNiagaraStatelessEmitterTemplateFeatures::OnRebuildWidget);
	}

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NotifyHook = ViewModel.Get();
	DetailsViewArgs.bAllowSearch = false;

	TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda(
		[](const FPropertyAndParent& InPropertyAndParent)
		{
			return InPropertyAndParent.Property.GetFName() != FName(TEXT("Modules"));
		}));
	DetailsView->SetObject(ViewModel->GetTemplateForEdit());

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 2.0f)
		[
			DetailsView
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 8.0f, 0.0f, 0.0f)
		[
			SAssignNew(GridPanel, SGridPanel)
		]
	];

	OnRebuildWidget();
}

SNiagaraStatelessEmitterTemplateFeatures::~SNiagaraStatelessEmitterTemplateFeatures()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
	if (UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get(); Asset && CompileCompleteHandle.IsValid())
	{
		Asset->OnKernelCompilationComplete().Remove(CompileCompleteHandle);
	}
}

void SNiagaraStatelessEmitterTemplateFeatures::OnRebuildWidget()
{
	GridPanel->ClearChildren();

	const TPair<ENiagaraStatelessFeatureMask, ENiagaraStatelessFeatureMask> FeatureMasks = ViewModel->GetFeatureMaskRange();
	const auto GetEnabledText = [](bool bEnabled) { return bEnabled ? LOCTEXT("Enabled", "Enabled") : LOCTEXT("Disabled", "Disabled"); };

	UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get();
	const bool bGpuCompiling = Asset && Asset->IsKernelCompiling();

	UEnum* Enum = StaticEnum<ENiagaraStatelessFeatureMask>();
	int32 iRow = 0;

	// Setup header
	{
		int32 iColumn = 0;
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Feature", "Feature"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("AllModulesEnabled", "All Modules Enabled"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("RequriedModulesEnabled", "Required Modules Enabled"))
		];
		++iRow;
	}

	// Generated rows
	for (int32 i = 0; i < Enum->NumEnums() - 1; ++i)		// Note: -1 to skip the implicit MAX field
	{
		if (Enum->HasMetaData(TEXT("Hidden"), i))
		{
			continue;
		}

		int32 iColumn = 0;

		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(Enum->GetDisplayNameTextByIndex(i))
		];		

		const int32 EnumValue = (int32)Enum->GetValueByIndex(i);
		const bool bMinEnabled = (int32(FeatureMasks.Key) & EnumValue) != 0;
		const bool bMaxEnabled = (int32(FeatureMasks.Value) & EnumValue) != 0;
		const bool bShowCompiling = bGpuCompiling && EnumValue == (int32)ENiagaraStatelessFeatureMask::ExecuteGPU;
		const FText CellText = bShowCompiling ? LOCTEXT("Compiling", "Compiling...") : FText::GetEmpty();

		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(bShowCompiling ? CellText : GetEnabledText(bMinEnabled))
		];

		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(bShowCompiling ? CellText : GetEnabledText(bMaxEnabled))
		];

		++iRow;
	}
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

void SNiagaraStatelessEmitterTemplateOutputVariables::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateOutputVariables::OnRebuildWidget);

	ChildSlot
	[
		SNew(SScrollBox)
		+SScrollBox::Slot().Padding(5)
		[
			SAssignNew(GridPanel, SGridPanel)
		]
	];

	OnRebuildWidget();
}

SNiagaraStatelessEmitterTemplateOutputVariables::~SNiagaraStatelessEmitterTemplateOutputVariables()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
}

void SNiagaraStatelessEmitterTemplateOutputVariables::OnRebuildWidget()
{
	GridPanel->ClearChildren();

	int32 iRow = 0;
	{
		int32 iColumn = 0;
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Variable", "Variable"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Implicit", "Implicit"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Module", "Module"))
		];
		GridPanel->AddSlot(iColumn++, iRow)
		.Padding(5)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("GPU", "GPU"))
		];
	}
	++iRow;

	const FText TextTrue = LOCTEXT("True", "True");
	const FText TextFalse = LOCTEXT("False", "False");

	for (const FNiagaraStatelessEmitterTemplateViewModel::FOutputVariable& OutputVariable : ViewModel->GetOututputVariables())
	{
		int32 iColumn = 0;

		GridPanel->AddSlot(iColumn++, iRow)
		[
			FNiagaraParameterUtilities::GetParameterWidget(FNiagaraVariable(OutputVariable.Variable), true, false)
		];
		GridPanel->AddSlot(iColumn++, iRow)
		[
			SNew(STextBlock).Text(OutputVariable.bIsImplicit ? TextTrue : TextFalse)
		];
		GridPanel->AddSlot(iColumn++, iRow)
		[
			SNew(STextBlock).Text(OutputVariable.bIsModule ? TextTrue : TextFalse)
		];
		GridPanel->AddSlot(iColumn++, iRow)
		[
			SNew(STextBlock).Text(OutputVariable.bIsShader ? TextTrue : TextFalse)
		];
		++iRow;
	}
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////// 

void SNiagaraStatelessEmitterTemplateCodeView::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateCodeView::OnRebuildWidget);

	SyntaxHighlighter = FNiagaraHLSLSyntaxHighlighter::Create();

	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("CopyToClipboard", "Copy To Clipboard"))
				.OnPressed(this, &SNiagaraStatelessEmitterTemplateCodeView::OnCopyToClipboard)
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1)
		[
			SNew(SScrollBox)
			+SScrollBox::Slot().Padding(5)
			[
				SNew(SMultiLineEditableText)
				.Text(this, &SNiagaraStatelessEmitterTemplateCodeView::GetHlslText)
				.TextStyle(FAppStyle::Get(), "MessageLog")
				.IsReadOnly(true)
				.Marshaller(SyntaxHighlighter)
			]
		]
	];

	OnRebuildWidget();
}

SNiagaraStatelessEmitterTemplateCodeView::~SNiagaraStatelessEmitterTemplateCodeView()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
}

void SNiagaraStatelessEmitterTemplateCodeView::OnRebuildWidget()
{
	HlslAsString = ViewModel->GenerateComputeTemplateHLSL();
	HlslAsText = FText::FromString(HlslAsString);
}

FText SNiagaraStatelessEmitterTemplateCodeView::GetHlslText() const
{
	return HlslAsText;
}

void SNiagaraStatelessEmitterTemplateCodeView::OnCopyToClipboard()
{
	FPlatformApplicationMisc::ClipboardCopy(*HlslAsString);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace NiagaraStatelessEmitterTemplateCompilationResultsPrivate
{
	FSlateColor GetMessageColor(FComputeKernelCompileMessage::EMessageType Type)
	{
		switch (Type)
		{
		case FComputeKernelCompileMessage::EMessageType::Error:		return FSlateColor(FLinearColor(1.0f, 0.35f, 0.35f));
		case FComputeKernelCompileMessage::EMessageType::Warning:	return FSlateColor(FLinearColor(1.0f, 0.85f, 0.3f));
		case FComputeKernelCompileMessage::EMessageType::Info:		return FSlateColor::UseForeground();
		default:													return FSlateColor::UseSubduedForeground();
		}
	}

	FText GetMessagePrefix(FComputeKernelCompileMessage::EMessageType Type)
	{
		switch (Type)
		{
		case FComputeKernelCompileMessage::EMessageType::Error:		return LOCTEXT("CompileMsgError",   "Error  ");
		case FComputeKernelCompileMessage::EMessageType::Warning:	return LOCTEXT("CompileMsgWarning", "Warning");
		case FComputeKernelCompileMessage::EMessageType::Info:		return LOCTEXT("CompileMsgInfo",    "Info   ");
		default:													return LOCTEXT("CompileMsgNone",    "       ");
		}
	}

	const FTextBlockStyle& GetMessageTextStyle(FComputeKernelCompileMessage::EMessageType Type)
	{
		auto Make = [](FComputeKernelCompileMessage::EMessageType MsgType)
		{
			FTextBlockStyle Style = FCoreStyle::Get().GetWidgetStyle<FTextBlockStyle>("NormalText");
			Style.SetFont(FCoreStyle::GetDefaultFontStyle("Mono", 9));
			Style.SetColorAndOpacity(GetMessageColor(MsgType));
			return Style;
		};
		static const FTextBlockStyle ErrorStyle   = Make(FComputeKernelCompileMessage::EMessageType::Error);
		static const FTextBlockStyle WarningStyle = Make(FComputeKernelCompileMessage::EMessageType::Warning);
		static const FTextBlockStyle InfoStyle    = Make(FComputeKernelCompileMessage::EMessageType::Info);
		switch (Type)
		{
		case FComputeKernelCompileMessage::EMessageType::Error:   return ErrorStyle;
		case FComputeKernelCompileMessage::EMessageType::Warning: return WarningStyle;
		default:                                                  return InfoStyle;
		}
	}
}

void SNiagaraStatelessEmitterTemplateCompilationResults::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;

	if (UNiagaraStatelessEmitterTemplateAsset* Asset = Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate()))
	{
		CompilationCompleteHandle = Asset->OnKernelCompilationComplete().AddSP(this, &SNiagaraStatelessEmitterTemplateCompilationResults::RefreshMessages);
	}

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(this, &SNiagaraStatelessEmitterTemplateCompilationResults::GetStatusText)
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SAssignNew(ListView, SListView<TSharedPtr<FComputeKernelCompileMessage>>)
			.ListItemsSource(&Messages)
			.OnGenerateRow(this, &SNiagaraStatelessEmitterTemplateCompilationResults::OnGenerateRow)
			.SelectionMode(ESelectionMode::None)
		]
	];

	RefreshMessages();
}

SNiagaraStatelessEmitterTemplateCompilationResults::~SNiagaraStatelessEmitterTemplateCompilationResults()
{
	if (CompilationCompleteHandle.IsValid() && ViewModel.IsValid())
	{
		if (UNiagaraStatelessEmitterTemplateAsset* Asset = Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate()))
		{
			Asset->OnKernelCompilationComplete().Remove(CompilationCompleteHandle);
		}
	}
}

void SNiagaraStatelessEmitterTemplateCompilationResults::RefreshMessages()
{
	Messages.Reset();

	UNiagaraStatelessEmitterTemplateAsset* Asset = ViewModel.IsValid() ? Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate()) : nullptr;
	const FComputeKernelCompileResults* Results = Asset ? Asset->GetCompilationResults() : nullptr;
	if (Results)
	{
		Messages.Reserve(Results->Messages.Num());
		for (const FComputeKernelCompileMessage& Message : Results->Messages)
		{
			Messages.Add(MakeShared<FComputeKernelCompileMessage>(Message));
		}
	}

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SNiagaraStatelessEmitterTemplateCompilationResults::OnGenerateRow(TSharedPtr<FComputeKernelCompileMessage> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	using namespace NiagaraStatelessEmitterTemplateCompilationResultsPrivate;

	const FSlateColor Color = GetMessageColor(Item->Type);
	const FTextBlockStyle& MessageStyle = GetMessageTextStyle(Item->Type);

	return
		SNew(STableRow<TSharedPtr<FComputeKernelCompileMessage>>, OwnerTable)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 2.0f)
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Mono", 9))
				.ColorAndOpacity(Color)
				.Text(GetMessagePrefix(Item->Type))
			]
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(4.0f, 2.0f)
			[
				SNew(SMultiLineEditableText)
				.TextStyle(&MessageStyle)
				.Text(FText::FromString(Item->Text))
				.AutoWrapText(true)
				.IsReadOnly(true)
				.AllowMultiLine(true)
				.SelectAllTextWhenFocused(false)
			]
		];
}

FText SNiagaraStatelessEmitterTemplateCompilationResults::GetStatusText() const
{
	int32 NumErrors = 0;
	int32 NumWarnings = 0;
	for (const TSharedPtr<FComputeKernelCompileMessage>& Message : Messages)
	{
		switch (Message->Type)
		{
		case FComputeKernelCompileMessage::EMessageType::Error:		++NumErrors; break;
		case FComputeKernelCompileMessage::EMessageType::Warning:	++NumWarnings; break;
		default: break;
		}
	}

	return FText::Format(
		LOCTEXT("CompileStatusFmt", "{0} error(s), {1} warning(s), {2} message(s)"),
		NumErrors, NumWarnings, Messages.Num());
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////

void SNiagaraStatelessEmitterTemplateShaderMetrics::Construct(const FArguments& InArgs)
{
	ViewModel = InArgs._ViewModel;
	TemplateChangedHandle = ViewModel->OnTemplateChanged().AddSP(this, &SNiagaraStatelessEmitterTemplateShaderMetrics::Rebuild);

	WeakAsset = Cast<UNiagaraStatelessEmitterTemplateAsset>(ViewModel->GetSourceTemplate());
	if (UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get())
	{
		CompileCompleteHandle = Asset->OnKernelCompilationComplete().AddSP(this, &SNiagaraStatelessEmitterTemplateShaderMetrics::Rebuild);
	}

	ChildSlot
	[
		SNew(SScrollBox)
		+ SScrollBox::Slot()
		.Padding(5)
		[
			SAssignNew(GridPanel, SGridPanel)
		]
	];

	Rebuild();
}

SNiagaraStatelessEmitterTemplateShaderMetrics::~SNiagaraStatelessEmitterTemplateShaderMetrics()
{
	if (ViewModel.IsValid() && TemplateChangedHandle.IsValid())
	{
		ViewModel->OnTemplateChanged().Remove(TemplateChangedHandle);
	}
	if (UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get(); Asset && CompileCompleteHandle.IsValid())
	{
		Asset->OnKernelCompilationComplete().Remove(CompileCompleteHandle);
	}
}

void SNiagaraStatelessEmitterTemplateShaderMetrics::Rebuild()
{
	GridPanel->ClearChildren();

	UNiagaraStatelessEmitterTemplateAsset* Asset = WeakAsset.Get();

	const auto AddRow = [&](int32 Row, const FText& Label, const FText& Value)
	{
		GridPanel->AddSlot(0, Row).Padding(5, 2)
		[
			SNew(STextBlock)
			.Text(Label)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		GridPanel->AddSlot(1, Row).Padding(5, 2)
		[
			SNew(STextBlock).Text(Value)
		];
	};

	const FText Dash = LOCTEXT("MetricsDash", "—");
	FText Status = LOCTEXT("MetricsStatusNoAsset", "No asset");
	FText Instructions = Dash;
	FText Samplers = Dash;
	FText CodeSize = Dash;

	if (Asset)
	{
		if (Asset->IsKernelCompiling())
		{
			Status = LOCTEXT("MetricsStatusCompiling", "Compiling...");
		}
		else
		{
			const TShaderRef<FComputeKernelShader> Shader = Asset->GetKernelShader();
			if (Shader.IsValid())
			{
				Status = LOCTEXT("MetricsStatusReady", "Ready");
#if WITH_EDITORONLY_DATA
				Instructions = FText::AsNumber(Shader->GetNumInstructions());
				Samplers = FText::AsNumber(Shader->GetNumTextureSamplers());
				CodeSize = FText::AsMemory(Shader->GetCodeSize());
#endif
			}
			else
			{
				Status = LOCTEXT("MetricsStatusNoShader", "No shader (disabled or failed)");
			}
		}
	}

	int32 Row = 0;
	AddRow(Row++, LOCTEXT("MetricsStatus",       "Status"),           Status);
	AddRow(Row++, LOCTEXT("MetricsInstructions", "Instructions"),     Instructions);
	AddRow(Row++, LOCTEXT("MetricsSamplers",     "Texture samplers"), Samplers);
	AddRow(Row++, LOCTEXT("MetricsCodeSize",     "Code size"),        CodeSize);
}

#undef LOCTEXT_NAMESPACE
