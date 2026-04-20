// Copyright Epic Games, Inc. All Rights Reserved.

#include "STedsBuildingBlocksTab.h"

#include "DataStorage/CommonTypes.h"
#include "Elements/Framework/TypedElementColumnUtils.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Generated/CapabilitiesInlContent.h"
#include "HAL/PlatformApplicationMisc.h"
#include "UObject/UObjectHash.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STreeView.h"

#define LOCTEXT_NAMESPACE "STedsBuildingBlocksTab"

namespace UE::Editor::DataStorage::Debug
{
	namespace Private
	{
		static const FName ItemNameColumn = TEXT("ItemName");
		static const FName ItemDocColumn = TEXT("Documentation");
		static const FName ItemDetailsColumn = TEXT("Details");
		static const FName ColumnFriendlyNameColumn = TEXT("ColumnFriendlyName");
		static const FName ColumnNameColumn = TEXT("ColumnName");
		static const FName ColumnDocColumn = TEXT("ColumnDoc");
		static const FName ColumnDetailsColumn = TEXT("ColumnDetails");

		static const FMargin TextBlockMargin(4.f, 2.f);

		const FText DocumentationHeaderText = LOCTEXT("DocumentationHeader", "Documentation");
		const FText DetailsHeaderText = LOCTEXT("DetailsHeader", "Details");

		class SCapabilityRow final : public SMultiColumnTableRow<TSharedPtr<FCapabilityTreeItem>>
		{
		public:
			using FSuperRowType = SMultiColumnTableRow<TSharedPtr<FCapabilityTreeItem>>;

			SLATE_BEGIN_ARGS(SCapabilityRow) {}
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs, TSharedPtr<FCapabilityTreeItem> InItem,
				const TSharedRef<STableViewBase>& InOwner)
			{
				Item = InItem;

				FAnsiStringView DocComment;
				if (const FCapabilityItem* const* Capability = Item->Value.TryGet<const FCapabilityItem*>())
				{
					if ((*Capability)->bSupportsSingle && (*Capability)->bSupportsBatch)
					{
						DetailsText = FText::Format(LOCTEXT("ItemBoth", "{0}, {1}"),
							LOCTEXT("ItemSingle", "Single"),
							LOCTEXT("ItemBatch", "Batch"));
					}
					else if ((*Capability)->bSupportsSingle)
					{
						DetailsText = LOCTEXT("ItemSingle", "Single");
					}
					else if ((*Capability)->bSupportsBatch)
					{
						DetailsText = LOCTEXT("ItemBatch", "Batch");
					}
					DocComment = (*Capability)->DocComment;
				}
				else if (const FFunctionItem* const* Function = Item->Value.TryGet<const FFunctionItem*>())
				{
					DocComment = (*Function)->DocComment;
				}

				if (!DocComment.IsEmpty())
				{
					DocText = FText::FromString(FCapabilitiesInlParser::DocCommentToText(DocComment));
					DocTooltip = DocText;
				}

				FSuperRowType::Construct(FSuperRowType::FArguments().Style(FAppStyle::Get(), "TableView.AlternatingRow"), InOwner);
			}

			virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
			{
				if (ColumnName == Private::ItemNameColumn)
				{
					TSharedRef<SWidget> NameContent = Item->Value.IsType<const FCapabilityItem*>()
						? StaticCastSharedRef<SWidget>(SNew(STextBlock)
							.Text(FText::FromString(FString(Item->Value.Get<const FCapabilityItem*>()->Name)))
							.Margin(TextBlockMargin))
						: BuildFunctionSignature();

					return SNew(SHorizontalBox)
						.ToolTipText(DocTooltip)
						+SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SExpanderArrow, SharedThis(this))
						]
						+SHorizontalBox::Slot().FillWidth(1.f)
						[
							NameContent
						];
				}

				if (ColumnName == Private::ItemDocColumn)
				{
					return SNew(STextBlock)
						.Text(DocText)
						.ToolTipText(DocTooltip)
						.Margin(TextBlockMargin)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis);
				}

				if (ColumnName == Private::ItemDetailsColumn)
				{
					return SNew(STextBlock)
						.Text(DetailsText)
						.Margin(TextBlockMargin);
				}

				return SNullWidget::NullWidget;
			}

		private:
			/** Builds a colored signature widget for a function node. */
			TSharedRef<SWidget> BuildFunctionSignature() const
			{
				// IDE-inspired color palette
				static const FSlateColor TypeColor(FLinearColor(0.36f, 0.74f, 0.92f)); // light blue — return/param types
				static const FSlateColor FuncColor(FLinearColor(0.97f, 0.82f, 0.27f)); // yellow — function name
				static const FSlateColor ParamColor(FLinearColor(0.74f, 0.92f, 0.62f)); // light green — parameter names
				static const FSlateColor PuncColor(FLinearColor(0.55f, 0.55f, 0.55f)); // gray — punctuation
				static const FSlateColor KeywordColor(FLinearColor(0.64f, 0.44f, 0.94f)); // purple — const / template

				const FFunctionItem& Function = *Item->Value.Get<const FFunctionItem*>();

				TSharedRef<SVerticalBox> VerticalBox = SNew(SVerticalBox);
				TSharedRef<SHorizontalBox> CurrentRow = SNew(SHorizontalBox);
				VerticalBox->AddSlot()
					.AutoHeight()
					[
						CurrentRow
					];

				auto Add = [&](const FString& Text, const FSlateColor& Color)
				{
					if (Text.IsEmpty())
					{
						return;
					}
					CurrentRow->AddSlot()
						.AutoWidth()
						[
							SNew(STextBlock)
							.Text(FText::FromString(Text))
							.ColorAndOpacity(Color)
						];
				};

				if (!Function.TemplateParams.IsEmpty())
				{
					Add(TEXT("template<"), KeywordColor);
					Add(FString(Function.TemplateParams), TypeColor);
					Add(TEXT(">"), KeywordColor);
					CurrentRow = SNew(SHorizontalBox);
					VerticalBox->AddSlot()
						.AutoHeight()
						[
							CurrentRow
						];
				}
				Add(FString(Function.ReturnType) + TEXT(" "), TypeColor);
				Add(FString(Function.Name), FuncColor);
				Add(TEXT("("), PuncColor);
				const int32 ArgCount = Function.Args.Num();
				for (int32 ArgIndex = 0; ArgIndex < ArgCount; ++ArgIndex)
				{
					if (ArgIndex > 0)
					{
						Add(TEXT(", "), PuncColor);
					}
					Add(FString(Function.Args[ArgIndex].Key), TypeColor);
					if (!Function.Args[ArgIndex].Value.IsEmpty())
					{
						Add(TEXT(" ") + FString(Function.Args[ArgIndex].Value), ParamColor);
					}
				}
				Add(TEXT(")"), PuncColor);
				if (Function.bIsConst)
				{
					Add(TEXT(" const"), KeywordColor);
				}

				return SNew(SBox)
					.Padding(FMargin(4.f, 2.f))
					[
						VerticalBox
					];
			}

			TSharedPtr<FCapabilityTreeItem> Item;
			FText DetailsText;
			FText DocText;
			FText DocTooltip;
		};

		/** Sanitizes documentation text by collapsing newlines to spaces so it fits on a single line.
		 *  \r is always dropped. \n is replaced with a space unless the preceding character is already
		 *  a space, in which case it is simply dropped. */
		static FText SanitizeDocumentation(FText InText)
		{
			FString InputText = InText.ToString();
			FString SanitizedText;
			SanitizedText.Reserve(InputText.Len());
			for (const TCHAR Character : InputText)
			{
				if (Character == TEXT('\r'))
				{
					continue;
				}
				if (Character == TEXT('\n'))
				{
					if (!SanitizedText.IsEmpty() && SanitizedText[SanitizedText.Len() - 1] != TEXT(' '))
					{
						SanitizedText += TEXT(' ');
					}
					continue;
				}
				SanitizedText += Character;
			}
			return FText::FromString(MoveTemp(SanitizedText));
		}

		/** Builds the flat list of all registered column and tag types. */
		static TArray<TSharedPtr<FColumnBrowserItem>> BuildColumnList()
		{
			TArray<TSharedPtr<FColumnBrowserItem>> Items;

			const UScriptStruct* ColumnBase = FEditorDataStorageColumn::StaticStruct();
			const UScriptStruct* TagBase = FEditorDataStorageTag::StaticStruct();

			ForEachObjectOfClass(UScriptStruct::StaticClass(),
				[&Items, ColumnBase, TagBase](UObject* Object)
				{
					UScriptStruct* Struct = static_cast<UScriptStruct*>(Object);

					if (Struct == ColumnBase || Struct == TagBase)
					{
						return;
					}

					const bool bIsColumn = Struct->IsChildOf(ColumnBase);
					const bool bIsTag = !bIsColumn && Struct->IsChildOf(TagBase);

					if (!bIsColumn && !bIsTag)
					{
						return;
					}

					const bool bIsDynamic = ColumnUtils::IsDynamicTemplate(Struct);

					const EColumnType ColumnType = bIsDynamic
						? (bIsColumn ? EColumnType::DynamicColumn : EColumnType::DynamicTag)
						: (bIsColumn ? EColumnType::Column : EColumnType::Tag);

					Items.Add(MakeShared<FColumnBrowserItem>(FColumnBrowserItem{
						Struct->GetDisplayNameText(),
						FText::FromString(TEXT("F") + Struct->GetName()),
						FText::FromString(Struct->GetPathName()),
						SanitizeDocumentation(Struct->GetToolTipText()),
						ColumnType
					}));
				});

			Items.Sort([](const TSharedPtr<FColumnBrowserItem>& A, const TSharedPtr<FColumnBrowserItem>& B)
			{
				return A->FriendlyName.CompareTo(B->FriendlyName) < 0;
			});

			return Items;
		}

		class SColumnRow final : public SMultiColumnTableRow<TSharedPtr<FColumnBrowserItem>>
		{
		public:
			using FSuperRowType = SMultiColumnTableRow<TSharedPtr<FColumnBrowserItem>>;

			SLATE_BEGIN_ARGS(SColumnRow) {}
			SLATE_END_ARGS()

			void Construct(const FArguments& InArgs, TSharedPtr<FColumnBrowserItem> InItem,
				const TSharedRef<STableViewBase>& InOwner)
			{
				Item = InItem;
				FSuperRowType::Construct(FSuperRowType::FArguments().Style(FAppStyle::Get(), "TableView.AlternatingRow"), InOwner);
			}

			virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
			{
				if (ColumnName == ColumnFriendlyNameColumn)
				{
					return SNew(STextBlock)
						.Text(Item->FriendlyName)
						.Margin(TextBlockMargin);
				}

				if (ColumnName == ColumnNameColumn)
				{
					return SNew(STextBlock)
						.Text(Item->Name)
						.ToolTipText(Item->FullPath)
						.Margin(TextBlockMargin);
				}

				if (ColumnName == ColumnDocColumn)
				{
					return SNew(STextBlock)
						.Text(Item->Documentation)
						.ToolTipText(Item->Documentation)
						.Margin(TextBlockMargin)
						.OverflowPolicy(ETextOverflowPolicy::Ellipsis);
				}

				if (ColumnName == ColumnDetailsColumn)
				{
					const FName IconName = [&]() -> FName
					{
						switch (Item->ColumnType)
						{
							case EColumnType::Tag:
								return TEXT("Icons.Tag");
							case EColumnType::DynamicColumn:
								return TEXT("Icons.Blueprint");
							case EColumnType::DynamicTag:
								return TEXT("Icons.TagCollection");
							case EColumnType::Column:
							default:
								return TEXT("Icons.Details");
						}
					}();

					const FText ColumnTypeText = [&]() -> FText
					{
						switch (Item->ColumnType)
						{
							case EColumnType::Column:
								return LOCTEXT("ColumnTypeColumn", "Column");
							case EColumnType::Tag:
								return LOCTEXT("ColumnTypeTag", "Tag");
							case EColumnType::DynamicColumn:
								return LOCTEXT("ColumnTypeDynamicColumn", "Dynamic Column");
							case EColumnType::DynamicTag:
								return LOCTEXT("ColumnTypeDynamicTag", "Dynamic Tag");
							default:
								return FText();
						}
					}();

					return SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
							.Padding(FMargin(4.f, 2.f, 4.f, 2.f))
						[
							SNew(SBox)
								.WidthOverride(16.f)
								.HeightOverride(16.f)
							[
								SNew(SImage)
									.Image(FAppStyle::GetBrush(IconName))
							]
						]
						+ SHorizontalBox::Slot()
							.AutoWidth()
							.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
								.Text(ColumnTypeText)
						];
				}

				return SNullWidget::NullWidget;
			}

		private:
			TSharedPtr<FColumnBrowserItem> Item;
		};
	} // namespace Private

	void SBuildingBlocksTab::Construct(const FArguments& InArgs)
	{
		ParsedDocument = FCapabilitiesInlParser(Private::CapabilitiesInlContent).Parse();
		for (const FCapabilityItem& Capability : ParsedDocument.Capabilities)
		{
			auto Node = MakeShared<FCapabilityTreeItem>();
			Node->Value.Emplace<const FCapabilityItem*>(&Capability);
			for (const FFunctionItem& Function : Capability.Functions)
			{
				auto Child = MakeShared<FCapabilityTreeItem>();
				Child->Value.Emplace<const FFunctionItem*>(&Function);
				Node->Children.Add(Child);
			}
			RootItems.Add(Node);
		}

		ColumnItems = Private::BuildColumnList();

		CapabilityCommandList = MakeShared<FUICommandList>();
		CapabilityCommandList->MapAction(
			FGenericCommands::Get().Copy,
			FExecuteAction::CreateSP(this, &SBuildingBlocksTab::CopySelectedCapabilityItem),
			FCanExecuteAction::CreateSP(this, &SBuildingBlocksTab::CanCopySelectedCapabilityItem)
		);

		ColumnCommandList = MakeShared<FUICommandList>();
		ColumnCommandList->MapAction(
			FGenericCommands::Get().Copy,
			FExecuteAction::CreateSP(this, &SBuildingBlocksTab::CopySelectedColumnItem),
			FCanExecuteAction::CreateSP(this, &SBuildingBlocksTab::CanCopySelectedColumnItem)
		);

		ChildSlot
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Background"))
			[
				SNew(SSplitter)
				.Orientation(Orient_Vertical)
				+ SSplitter::Slot()
				.Value(0.5f)
				[
					SAssignNew(CapabilityTreeView, STreeView<TSharedPtr<FCapabilityTreeItem>>)
						.TreeItemsSource(&RootItems)
						.OnGenerateRow(this, &SBuildingBlocksTab::MakeCapabilityRow)
						.OnGetChildren(this, &SBuildingBlocksTab::OnGetChildren)
						.OnContextMenuOpening(this, &SBuildingBlocksTab::MakeCapabilityContextMenu)
						.OnKeyDownHandler(this, &SBuildingBlocksTab::OnCapabilityKeyDown)
						.HeaderRow(
							SNew(SHeaderRow)
							+SHeaderRow::Column(Private::ItemNameColumn)
								.DefaultLabel(LOCTEXT("CapabilityNameHeader", "Capability / Function"))
								.FillWidth(1.5f)
							+SHeaderRow::Column(Private::ItemDocColumn)
								.DefaultLabel(Private::DocumentationHeaderText)
								.FillWidth(1.0f)
							+SHeaderRow::Column(Private::ItemDetailsColumn)
								.DefaultLabel(Private::DetailsHeaderText)
								.FillWidth(0.5f)
					)
				]
				+SSplitter::Slot()
					.Value(0.5f)
				[
					SAssignNew(ColumnListView, SListView<TSharedPtr<FColumnBrowserItem>>)
						.ListItemsSource(&ColumnItems)
						.OnGenerateRow(this, &SBuildingBlocksTab::MakeColumnRow)
						.OnContextMenuOpening(this, &SBuildingBlocksTab::MakeColumnContextMenu)
						.OnKeyDownHandler(this, &SBuildingBlocksTab::OnColumnKeyDown)
						.HeaderRow(
							SNew(SHeaderRow)
							+SHeaderRow::Column(Private::ColumnFriendlyNameColumn)
								.DefaultLabel(LOCTEXT("ColumnFriendlyNameHeader", "Friendly Name"))
								.FillWidth(1.0f)
							+SHeaderRow::Column(Private::ColumnNameColumn)
								.DefaultLabel(LOCTEXT("ColumnNameHeader", "Name"))
								.FillWidth(1.5f)
							+SHeaderRow::Column(Private::ColumnDocColumn)
								.DefaultLabel(Private::DocumentationHeaderText)
								.FillWidth(1.5f)
							+SHeaderRow::Column(Private::ColumnDetailsColumn)
								.DefaultLabel(Private::DetailsHeaderText)
								.FillWidth(0.5f)
						)
				]
			]
		];

		// Expand all capability nodes by default
		for (const TSharedPtr<FCapabilityTreeItem>& Item : RootItems)
		{
			CapabilityTreeView->SetItemExpansion(Item, true);
		}
	}

	TSharedRef<ITableRow> SBuildingBlocksTab::MakeCapabilityRow(
		TSharedPtr<FCapabilityTreeItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		return SNew(Private::SCapabilityRow, Item, OwnerTable);
	}

	void SBuildingBlocksTab::OnGetChildren(
		TSharedPtr<FCapabilityTreeItem> Item,
		TArray<TSharedPtr<FCapabilityTreeItem>>& OutChildren)
	{
		OutChildren = Item->Children;
	}

	TSharedRef<ITableRow> SBuildingBlocksTab::MakeColumnRow(
		TSharedPtr<FColumnBrowserItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
	{
		return SNew(Private::SColumnRow, Item, OwnerTable);
	}

	FReply SBuildingBlocksTab::OnCapabilityKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
	{
		if (CapabilityCommandList->ProcessCommandBindings(InKeyEvent))
		{
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	FReply SBuildingBlocksTab::OnColumnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
	{
		if (ColumnCommandList->ProcessCommandBindings(InKeyEvent))
		{
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	void SBuildingBlocksTab::CopySelectedCapabilityItem()
	{
		const TArray<TSharedPtr<FCapabilityTreeItem>>& Selected = CapabilityTreeView->GetSelectedItems();
		if (!Selected.IsEmpty() && Selected[0]->Value.IsType<const FFunctionItem*>())
		{
			FString Signature = FCapabilitiesInlParser::BuildSignatureText(*Selected[0]->Value.Get<const FFunctionItem*>());
			FPlatformApplicationMisc::ClipboardCopy(*Signature);
		}
	}

	bool SBuildingBlocksTab::CanCopySelectedCapabilityItem() const
	{
		const TArray<TSharedPtr<FCapabilityTreeItem>>& Selected = CapabilityTreeView->GetSelectedItems();
		return Selected.Num() == 1 && Selected[0]->Value.IsType<const FFunctionItem*>();
	}

	void SBuildingBlocksTab::CopySelectedColumnItem()
	{
		const TArray<TSharedPtr<FColumnBrowserItem>>& Selected = ColumnListView->GetSelectedItems();
		if (!Selected.IsEmpty())
		{
			FPlatformApplicationMisc::ClipboardCopy(*Selected[0]->FullPath.ToString());
		}
	}

	bool SBuildingBlocksTab::CanCopySelectedColumnItem() const
	{
		return ColumnListView->GetSelectedItems().Num() == 1;
	}

	TSharedPtr<SWidget> SBuildingBlocksTab::MakeCapabilityContextMenu()
	{
		const TArray<TSharedPtr<FCapabilityTreeItem>>& Selected = CapabilityTreeView->GetSelectedItems();
		if (Selected.Num() != 1 || !Selected[0]->Value.IsType<const FFunctionItem*>())
		{
			return nullptr;
		}

		TSharedPtr<FUICommandList> MenuCommands = MakeShared<FUICommandList>();
		MenuCommands->MapAction(
			FGenericCommands::Get().Copy,
			FExecuteAction::CreateLambda([Item = Selected[0]]()
			{
				FString Signature = FCapabilitiesInlParser::BuildSignatureText(*Item->Value.Get<const FFunctionItem*>());
				FPlatformApplicationMisc::ClipboardCopy(*Signature);
			})
		);

		FMenuBuilder MenuBuilder(true, MenuCommands);
		MenuBuilder.AddMenuEntry(
			FGenericCommands::Get().Copy,
			NAME_None,
			LOCTEXT("CopySignature", "Copy Signature"),
			LOCTEXT("CopySignatureTooltip", "Copy function signature to clipboard")
		);
		return MenuBuilder.MakeWidget();
	}

	TSharedPtr<SWidget> SBuildingBlocksTab::MakeColumnContextMenu()
	{
		const TArray<TSharedPtr<FColumnBrowserItem>>& Selected = ColumnListView->GetSelectedItems();
		if (Selected.Num() != 1)
		{
			return nullptr;
		}

		TSharedPtr<FUICommandList> MenuCommands = MakeShared<FUICommandList>();
		MenuCommands->MapAction(
			FGenericCommands::Get().Copy,
			FExecuteAction::CreateLambda([Item = Selected[0]]()
			{
				FPlatformApplicationMisc::ClipboardCopy(*Item->FullPath.ToString());
			})
		);

		FMenuBuilder MenuBuilder(true, MenuCommands);
		MenuBuilder.AddMenuEntry(
			FGenericCommands::Get().Copy,
			NAME_None,
			LOCTEXT("CopyPath", "Copy Full Path"),
			LOCTEXT("CopyPathTooltip", "Copy full path to clipboard")
		);
		return MenuBuilder.MakeWidget();
	}

} // namespace UE::Editor::DataStorage::Debug

#undef LOCTEXT_NAMESPACE
