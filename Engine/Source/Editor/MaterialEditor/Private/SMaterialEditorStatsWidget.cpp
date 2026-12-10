// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SMaterialEditorStatsWidget.h"
#include "MaterialQualityLevel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Images/SImage.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Fonts/FontMeasure.h"
#include "Styling/AppStyle.h"
#include "MaterialStatsGrid.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/StyleColors.h"
#include "HAL/PlatformApplicationMisc.h"

#define LOCTEXT_NAMESPACE "MaterialEditorStatsWidget"

const float SMaterialEditorStatsWidget::ColumnSizeSmall = 100.0f;
const float SMaterialEditorStatsWidget::ColumnSizeMedium = 150.0f;
const float SMaterialEditorStatsWidget::ColumnSizeLarge = 200.0f;
const float SMaterialEditorStatsWidget::ColumnSizeExtraLarge = 400.0f;

const FName SMaterialEditorStatsWidget::RegularFontStyle = TEXT("DataTableEditor.CellText");
const FName SMaterialEditorStatsWidget::BoldFontStyle = TEXT("RichTextBlock.Bold");

class SMaterialStatsViewRow : public SMultiColumnTableRow<TSharedPtr<int32>>
{
public:
	SLATE_BEGIN_ARGS(SMaterialStatsViewRow) {}
		/** The list item for this row */
		SLATE_ARGUMENT(TSharedPtr<int32>, PtrRowID)
		SLATE_ARGUMENT(TWeakPtr<FMaterialStats>, MaterialStatsWPtr)
	SLATE_END_ARGS()

	/** Construct function for this widget */
	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
	{
		PtrRowID = InArgs._PtrRowID;
		MaterialStatsWPtr = InArgs._MaterialStatsWPtr;

		SMultiColumnTableRow<TSharedPtr<int32>>::Construct(
			FSuperRowType::FArguments()
			.Style(FAppStyle::Get(), "TableView.Row"),
			InOwnerTableView
		);
	}

	/** Overridden from SMultiColumnTableRow.  Generates a widget for this column of the list view. */
	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override;

	FText GetTextForCell(const FName Name, const bool bToolTip) const;
	static const FSlateBrush* GetIconForCell(const FGridCell::EIcon Icon);
	const FSlateBrush* GetIconForCell(const FName Name) const;
	FSlateColor GetColorForCell(const FName Name) const;
	EHorizontalAlignment GetHAlignForCell(const FName Name) const;
	EVerticalAlignment GetVAlignForCell(const FName Name) const;

private:
	/** The item associated with this row of data */
	TSharedPtr<int32> PtrRowID;

	TWeakPtr<FMaterialStats> MaterialStatsWPtr;
};

/** A statistics cell: one hoverable text line per statistic, each with its own tooltip and colour.
 *  Rebuilds when the content revision moves rather than binding attributes, since the number of lines is
 *  itself content and the list view reuses a row's widgets for as long as the row exists. */
class SMaterialStatsLinesCell : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMaterialStatsLinesCell) {}
		SLATE_ARGUMENT(TWeakPtr<FMaterialStats>, MaterialStatsWPtr)
		SLATE_ARGUMENT(TSharedPtr<int32>, PtrRowID)
		SLATE_ARGUMENT(FName, ColumnName)
		SLATE_ARGUMENT(FName, FontStyle)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		MaterialStatsWPtr = InArgs._MaterialStatsWPtr;
		PtrRowID = InArgs._PtrRowID;
		ColumnName = InArgs._ColumnName;
		FontStyle = InArgs._FontStyle;

		ChildSlot
		[
			SAssignNew(LineBox, SVerticalBox)
		];

		Rebuild();
		BuiltRevision = GetContentRevision();
		BuiltContentHash = ComputeContentHash();
	}

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override
	{
		const uint32 Revision = GetContentRevision();
		if (Revision == BuiltRevision)
		{
			return;
		}

		// The revision is one counter for the whole grid, so it moves for every visible cell whenever
		// anything refreshes, which during a compile is several times a second. Hashing what this cell
		// would draw keeps the widget rebuild to the cells whose content actually changed.
		BuiltRevision = Revision;

		const uint32 ContentHash = ComputeContentHash();
		if (ContentHash != BuiltContentHash)
		{
			BuiltContentHash = ContentHash;
			Rebuild();
		}
	}

private:
	uint32 GetContentRevision() const
	{
		const TSharedPtr<FMaterialStats> StatsPtr = MaterialStatsWPtr.Pin();
		if (!StatsPtr.IsValid())
		{
			return BuiltRevision;
		}

		const TSharedPtr<SMaterialEditorStatsWidget> GridWidget = StatsPtr->GetGridStatsWidget();
		return GridWidget.IsValid() ? GridWidget->GetContentRevision() : BuiltRevision;
	}

	/** Distinguishes the two branches of Rebuild so an empty line list does not hash the same as no cell. */
	uint32 ComputeContentHash() const
	{
		const TSharedPtr<FMaterialStats> StatsPtr = MaterialStatsWPtr.Pin();
		if (!StatsPtr.IsValid() || !PtrRowID.IsValid())
		{
			return 0;
		}

		const TSharedPtr<FGridCell> Cell = StatsPtr->GetStatsGrid()->GetCell(*PtrRowID, ColumnName);
		if (!Cell.IsValid())
		{
			return 0;
		}

		if (const TArray<FShaderStatLine>* StatLines = Cell->GetCellStatLines())
		{
			uint32 Hash = 1;
			for (const FShaderStatLine& StatLine : *StatLines)
			{
				Hash = HashCombineFast(Hash, GetTypeHash(StatLine.Entry));
				Hash = HashCombineFast(Hash, GetTypeHash(StatLine.Description.ToString()));
				Hash = HashCombineFast(Hash, (uint32)StatLine.Concern);
			}
			return Hash;
		}

		return HashCombineFast(
			HashCombineFast(2, GetTypeHash(Cell->GetCellContent())),
			GetTypeHash(Cell->GetCellContentLong()));
	}

	void Rebuild()
	{
		LineBox->ClearChildren();

		const TSharedPtr<FMaterialStats> StatsPtr = MaterialStatsWPtr.Pin();
		if (!StatsPtr.IsValid() || !PtrRowID.IsValid())
		{
			return;
		}

		const TSharedPtr<FGridCell> Cell = StatsPtr->GetStatsGrid()->GetCell(*PtrRowID, ColumnName);
		if (!Cell.IsValid())
		{
			return;
		}

		if (const TArray<FShaderStatLine>* StatLines = Cell->GetCellStatLines())
		{
			for (const FShaderStatLine& StatLine : *StatLines)
			{
				// Falls back to the line itself, so the tooltip does not blink in and out along the list.
				AddLine(FText::FromString(StatLine.Entry),
					StatLine.Description.IsEmpty() ? FText::FromString(StatLine.Entry) : StatLine.Description,
					GetConcernColor(StatLine.Concern));
			}
		}
		else
		{
			// Still compiling, or no statistics for this permutation. The cell's own content says which.
			AddLine(FText::FromString(Cell->GetCellContent()), FText::FromString(Cell->GetCellContentLong()), FSlateColor::UseForeground());
		}
	}

	/** A statistic whose platform declares no thresholds renders in the default colour. */
	static FSlateColor GetConcernColor(const UE::ShaderStatDefinitions::EShaderStatConcern Concern)
	{
		switch (Concern)
		{
		case UE::ShaderStatDefinitions::EShaderStatConcern::Critical:	return FStyleColors::Error;
		case UE::ShaderStatDefinitions::EShaderStatConcern::Caution:	return FStyleColors::Warning;
		default:							return FSlateColor::UseForeground();
		}
	}

	void AddLine(const FText& Text, const FText& Tooltip, const FSlateColor& Color)
	{
		LineBox->AddSlot()
			.AutoHeight()
			[
				SNew(STextBlock)
				.TextStyle(FAppStyle::Get(), FontStyle)
				.ColorAndOpacity(Color)
				.Text(Text)
				.ToolTipText(Tooltip)
				.AutoWrapText(true)
			];
	}

	TWeakPtr<FMaterialStats> MaterialStatsWPtr;
	TSharedPtr<int32> PtrRowID;
	FName ColumnName;
	FName FontStyle;

	TSharedPtr<SVerticalBox> LineBox;

	/** The revision the current lines were built from. */
	uint32 BuiltRevision = 0;
	/** What those lines say, so a revision bump that did not change this cell costs nothing. */
	uint32 BuiltContentHash = 0;
};

TSharedRef<SWidget> SMaterialStatsViewRow::GenerateWidgetForColumn(const FName& ColumnName)
{
	EHorizontalAlignment HAlign = EHorizontalAlignment::HAlign_Fill;
	EVerticalAlignment VALign = EVerticalAlignment::VAlign_Top;

	FName UsedFontStyle = SMaterialEditorStatsWidget::GetRegularFontStyleName();
	bool bRendersAsStatLines = false;

	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (StatsPtr.IsValid() && PtrRowID.IsValid())
	{
		const int32 RowID = *PtrRowID;

		// Same reason GetColumnSize checks: a row need not have a cell for every column the header lists.
		if (const TSharedPtr<FGridCell> Cell = StatsPtr->GetStatsGrid()->GetCell(RowID, ColumnName))
		{
			UsedFontStyle = Cell->IsContentBold() ? SMaterialEditorStatsWidget::GetBoldFontStyleName() : SMaterialEditorStatsWidget::GetRegularFontStyleName();
			HAlign = Cell->GetHorizontalAlignment();
			VALign = Cell->GetVerticalAlignment();
			bRendersAsStatLines = Cell->RendersAsStatLines();
		}
	}

	// One widget per line so each can be hovered and coloured; every other cell binds a single attribute.
	TSharedRef<SWidget> ContentWidget = bRendersAsStatLines
		? StaticCastSharedRef<SWidget>(
			SNew(SMaterialStatsLinesCell)
			.MaterialStatsWPtr(MaterialStatsWPtr)
			.PtrRowID(PtrRowID)
			.ColumnName(ColumnName)
			.FontStyle(UsedFontStyle))
		: StaticCastSharedRef<SWidget>(
			SNew(STextBlock)
			.TextStyle(FAppStyle::Get(), UsedFontStyle)
			.Text(this, &SMaterialStatsViewRow::GetTextForCell, ColumnName, false)
			.ToolTipText(this, &SMaterialStatsViewRow::GetTextForCell, ColumnName, true)
			.AutoWrapText(true));

	return SNew(SBox)
		.Padding(FMargin(4, 2, 4, 2))
		.HAlign(HAlign)
		.VAlign(VALign)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(this, &SMaterialStatsViewRow::GetIconForCell, ColumnName)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				ContentWidget
			]
		];
}

FText SMaterialStatsViewRow::GetTextForCell(const FName Name, const bool bToolTip) const
{
	FString CellContent;

	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (StatsPtr.IsValid() && PtrRowID.IsValid())
	{
		const int32 RowID = *PtrRowID;

		auto Cell = StatsPtr->GetStatsGrid()->GetCell(RowID, Name);
		if (Cell.IsValid())
		{
			CellContent = bToolTip ? Cell->GetCellContentLong() : Cell->GetCellContent();
		}
	}

	FText FinalText = CellContent.Len() > 0 ? FText::FromString(CellContent) : FText::FromString(TEXT(""));
	return FinalText;
}

const FSlateBrush* SMaterialStatsViewRow::GetIconForCell(const FGridCell::EIcon Icon)
{
	switch(Icon)
	{
	case FGridCell::EIcon::Error:
		return FAppStyle::GetBrush(TEXT("MessageLog.Error"));
	default:
		return nullptr;
	}
}

const FSlateBrush* SMaterialStatsViewRow::GetIconForCell(const FName Name) const
{
	FGridCell::EIcon CellContent = FGridCell::EIcon::None;

	const auto StatsPtr = MaterialStatsWPtr.Pin();
	if (StatsPtr.IsValid() && PtrRowID.IsValid())
	{
		const int32 RowID = *PtrRowID;

		const auto Cell = StatsPtr->GetStatsGrid()->GetCell(RowID, Name);
		if (Cell.IsValid())
		{
			CellContent = Cell->GetIcon();
		}
	}

	return GetIconForCell(CellContent);
}

FSlateColor SMaterialStatsViewRow::GetColorForCell(const FName Name) const
{
	return FStyleColors::Foreground;
}

EHorizontalAlignment SMaterialStatsViewRow::GetHAlignForCell(const FName Name) const
{
	EHorizontalAlignment Align = HAlign_Center;

	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (StatsPtr.IsValid() && PtrRowID.IsValid())
	{
		const int32 RowID = *PtrRowID;

		const auto Cell = StatsPtr->GetStatsGrid()->GetCell(RowID, Name);

		Align = Cell->GetHorizontalAlignment();
	}

	return Align;
}

EVerticalAlignment SMaterialStatsViewRow::GetVAlignForCell(const FName Name) const
{
	EVerticalAlignment Align = VAlign_Center;

	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (StatsPtr.IsValid() && PtrRowID.IsValid())
	{
		const int32 RowID = *PtrRowID;

		const auto Cell = StatsPtr->GetStatsGrid()->GetCell(RowID, Name);

		Align = Cell->GetVerticalAlignment();
	}

	return Align;
}

void SMaterialEditorStatsWidget::OnColumnWidthChanged(const float NewWidth, const FName ColumnName)
{
	UserColumnWidths.Add(ColumnName, NewWidth);
}

float SMaterialEditorStatsWidget::GetColumnSize(const FName ColumnName) const
{
	// A width the user dragged wins over anything measured, and keeps winning.
	if (const float* UserWidth = UserColumnWidths.Find(ColumnName))
	{
		return *UserWidth;
	}

	float ColumnSize = ColumnSizeSmall;

	if (ColumnName == FMaterialStatsGrid::DescriptorColumnName)
	{
		ColumnSize = ColumnSizeMedium;
	}
	else if (ColumnName == FMaterialStatsGrid::ShaderStatisticColumnName)
	{
		ColumnSize = ColumnSizeMedium;
	}
	else
	{

		auto StatsPtr = MaterialStatsWPtr.Pin();
		if (StatsPtr.IsValid())
		{
			TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			FSlateFontInfo FontInfo = FAppStyle::GetFontStyle(BoldFontStyle);

			auto ArrRowIds = *StatsPtr->GetStatsGrid()->GetGridRowIDs();

			for (int32 i = 0; i < ArrRowIds.Num(); ++i)
			{
				if (ArrRowIds[i].IsValid())
				{
					const TSharedPtr<FGridCell> Cell = StatsPtr->GetStatsGrid()->GetCell(*ArrRowIds[i], ColumnName);

					// A row can legitimately have no cell for this column: sizing runs from a Slate attribute
					// during Prepass, so it observes the grid mid-change. Missing this check asserted.
					if (!Cell.IsValid())
					{
						continue;
					}

					const FString Content = Cell->GetCellContent();

					const FSlateBrush* Icon = SMaterialStatsViewRow::GetIconForCell(Cell->GetIcon());

					FVector2f FontMeasure = FontMeasureService->Measure(Content, FontInfo);
					const float IconSize = Icon != nullptr ? Icon->GetImageSize().X : 0.0f;

					ColumnSize = FMath::Clamp(FontMeasure.X + IconSize, ColumnSize, ColumnSizeExtraLarge);
				}
			}
		}
	}

	return ColumnSize;
}

SHeaderRow::FColumn::FArguments SMaterialEditorStatsWidget::CreateColumnArgs(const FName ColumnName)
{
	FSlateColor Color = FStyleColors::AccentGreen;
	FString Content;
	FString ContentLong;
	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (StatsPtr.IsValid())
	{
		Content = StatsPtr->GetStatsGrid()->GetColumnContent(ColumnName);
		ContentLong = StatsPtr->GetStatsGrid()->GetColumnContentLong(ColumnName);
		Color = StatsPtr->GetStatsGrid()->GetColumnColor(ColumnName);
	}

	const auto ColumnArgs = SHeaderRow::Column(ColumnName)
		.DefaultLabel(FText::FromString(Content))
		.HAlignHeader(EHorizontalAlignment::HAlign_Center)
		.ManualWidth(this, &SMaterialEditorStatsWidget::GetColumnSize, ColumnName)
		.OnWidthChanged(this, &SMaterialEditorStatsWidget::OnColumnWidthChanged, ColumnName)
		.HeaderContent()
		[
			SNew(STextBlock)
			.Margin(4.0f)
			.ColorAndOpacity(Color)
			.Text(FText::FromString(Content))
			.ToolTipText(FText::FromString(ContentLong))
		];

	return ColumnArgs;
}

void SMaterialEditorStatsWidget::InsertColumnAfter(const FName ColumnName, const FName PreviousColumn)
{
	int32 InsertIndex = -1;

	auto& ColumnArray = PlatformColumnHeader->GetColumns();
	auto Iterator = ColumnArray.CreateConstIterator();
	while (Iterator)
	{
		if (Iterator->ColumnId == PreviousColumn)
		{
			InsertIndex = Iterator.GetIndex() + 1;
			break;
		}

		++Iterator;
	}

	if (InsertIndex != -1)
	{
		const auto Column = CreateColumnArgs(ColumnName);
		PlatformColumnHeader->InsertColumn(Column, InsertIndex);
	}
}

void SMaterialEditorStatsWidget::AddColumn(const FName ColumnName)
{
	const auto Column = CreateColumnArgs(ColumnName);
	PlatformColumnHeader->AddColumn(Column);
}

void SMaterialEditorStatsWidget::RemoveColumn(const FName ColumnName)
{
	PlatformColumnHeader->RemoveColumn(ColumnName);
}

void SMaterialEditorStatsWidget::RebuildColumns()
{
	auto StatsManager = MaterialStatsWPtr.Pin();
	auto Grid = StatsManager.IsValid() ? StatsManager->GetStatsGrid() : nullptr;
	if (!Grid.IsValid())
	{
		return;
	}

	const TArray<FName> ColumnNames = Grid->GetVisibleColumnNames();

	// Bail out when the column set is unchanged. Rebuilding on every refresh destroyed SHeaderRow's own
	// interaction state several times a second, which is why the sizing grip could never be grabbed.
	{
		const TIndirectArray<SHeaderRow::FColumn>& ExistingColumns = PlatformColumnHeader->GetColumns();
		bool bSameColumns = ExistingColumns.Num() == ColumnNames.Num();
		for (int32 Index = 0; bSameColumns && Index < ColumnNames.Num(); ++Index)
		{
			bSameColumns = ExistingColumns[Index].ColumnId == ColumnNames[Index];
		}

		if (bSameColumns)
		{
			return;
		}
	}

	PlatformColumnHeader->ClearColumns();

	for (int32 i = 0; i < ColumnNames.Num(); ++i)
	{
		AddColumn(ColumnNames[i]);
	}
}

uint32 SMaterialEditorStatsWidget::CountSubPlatforms(EPlatformCategoryType Category) const
{
	uint32 PlatformCount = 0;
	const auto StatsPtr = MaterialStatsWPtr.Pin();

	if (!StatsPtr.IsValid())
	{
		return 0;
	}

	auto& PlatformsDB = StatsPtr->GetPlatformsTypeDB();
	auto* ArrPlaformsPtr = PlatformsDB.Find(Category);
	if (ArrPlaformsPtr == nullptr)
	{
		return 0;
	}

	auto& ArrPlatforms = *ArrPlaformsPtr;

	for (int32 i = 0; i < ArrPlatforms.Num(); ++i)
	{
		auto PlatformPtr = ArrPlatforms[i];
		if (!PlatformPtr.IsValid())
		{
			continue;
		}

		PlatformCount++;
	}

	return PlatformCount;

}

void SMaterialEditorStatsWidget::CreatePlatformMenus(FMenuBuilder& Builder, EPlatformCategoryType Category)
{
	const auto StatsPtr = MaterialStatsWPtr.Pin();

	if (!StatsPtr.IsValid())
	{
		return;
	}

	auto& PlatformsDB = StatsPtr->GetPlatformsTypeDB();
	auto* ArrPlaformsPtr = PlatformsDB.Find(Category);
	if (ArrPlaformsPtr == nullptr)
	{
		return;
	}

	auto& ArrPlatforms = *ArrPlaformsPtr;

	for (int32 i = 0; i < ArrPlatforms.Num(); ++i)
	{
		auto PlatformPtr = ArrPlatforms[i];
		if (!PlatformPtr.IsValid())
		{
			continue;
		}

		const FName PlatformName = PlatformPtr->GetPlatformName();

		// lambda function used to determine the check-state for the shader platform checkboxes
		auto Lamda_PlatformCheckState = [PlatformPtr = PlatformPtr]()
		{
			if (PlatformPtr.IsValid())
			{
				return PlatformPtr->IsPresentInGrid() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			}

			return ECheckBoxState::Unchecked;
		};

		// lambda function used to determine the enable state for the shader platform checkboxes
		auto Lamda_PlatformEnableState = [PlatformPtr = PlatformPtr, MaterialStatsWPtr = MaterialStatsWPtr]()
		{
			if (!PlatformPtr.IsValid() || PlatformPtr->IsAlwaysOn() || !PlatformPtr->IsStatsGridPresenceAllowed())
			{
				return false;
			}

			// project-only mode locks out non-targeted variants
			const auto StatsPtr = MaterialStatsWPtr.Pin();
			if (StatsPtr.IsValid() && StatsPtr->IsShowProjectOnly() && !FMaterialStats::IsShaderPlatformTargetedByProject(PlatformPtr->GetPlatformShaderType()))
			{
				return false;
			}

			return true;
		};

		// lambda used with shader platform checkboxes to add or remove selected shader platforms
		auto Lamda_PlatformFlipState = [WidgetPtr = this, PlatformPtr = PlatformPtr](const ECheckBoxState NewState)
		{
			auto MaterialStats = WidgetPtr->MaterialStatsWPtr.Pin();
			if (PlatformPtr.IsValid() && MaterialStats.IsValid())
			{
				MaterialStats->SwitchShaderPlatformUseStats(PlatformPtr->GetPlatformShaderType());
				WidgetPtr->OnColumnNumChanged();
			}

			WidgetPtr->RequestRefresh();
		};

		auto PlatformWidget = SNew(SCheckBox)
			.OnCheckStateChanged_Lambda(Lamda_PlatformFlipState)
			.IsChecked_Lambda(Lamda_PlatformCheckState)
			.IsEnabled_Lambda(Lamda_PlatformEnableState)
			.Content()
			[
				SNew(STextBlock)
				.Text(FText::FromName(PlatformName))
				.Margin(FMargin(2.0f, 2.0f, 4.0f, 2.0f))
			];

		Builder.AddMenuEntry(FUIAction(), PlatformWidget);
	}
}

void SMaterialEditorStatsWidget::CreatePlatformCategoryMenus(FMenuBuilder& Builder)
{
	for (int32 i = 0; i < (int32)EPlatformCategoryType::Num; ++i)
	{
		const EPlatformCategoryType PlatformType = static_cast<EPlatformCategoryType>(i);

		if (CountSubPlatforms(PlatformType) > 0)
		{
			auto PlatformTypeWidget = SNew(STextBlock)
				.Text(FText::FromString(FMaterialStatsUtils::GetPlatformTypeName(PlatformType)));

			Builder.AddSubMenu(PlatformTypeWidget, FNewMenuDelegate::CreateSP(this, &SMaterialEditorStatsWidget::CreatePlatformMenus, PlatformType));
		}
	}
}

void SMaterialEditorStatsWidget::OnFlipQualityState(const ECheckBoxState NewState, const EMaterialQualityLevel::Type QualityLevel)
{
	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (StatsPtr.IsValid())
	{
		StatsPtr->SwitchStatsQualityFlag(QualityLevel);

		StatsPtr->GetStatsGrid()->OnQualitySettingChanged(QualityLevel);

		OnColumnNumChanged();

		RequestRefresh();
	}
}

void SMaterialEditorStatsWidget::CreateQualityMenus(FMenuBuilder& Builder)
{
	for (int32 i = 0; i < EMaterialQualityLevel::Num; ++i)
	{
		auto QualityLevel = static_cast<EMaterialQualityLevel::Type>(i);

		auto Lamda_QualityCheckState = [QualityType = (EMaterialQualityLevel::Type)i, MaterialStatsWPtr = MaterialStatsWPtr]()
		{
			const auto StatsPtr = MaterialStatsWPtr.Pin();
			if (StatsPtr.IsValid())
			{
				// in project-only mode, checked only if some visible platform actually resolved to this quality
				const bool bActive = StatsPtr->IsShowProjectOnly() ? StatsPtr->IsQualityActiveForAnyPresentPlatform(QualityType) : StatsPtr->GetStatsQualityFlag(QualityType);
				return bActive ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			}

			return ECheckBoxState::Unchecked;
		};

		// locked when always-on, or when project-only mode resolves quality automatically
		auto Lamda_QualityCheckEnabled = [QualityType = (EMaterialQualityLevel::Type)i, MaterialStatsWPtr = MaterialStatsWPtr]()
		{
			const auto StatsPtr = MaterialStatsWPtr.Pin();
			return StatsPtr.IsValid() && !StatsPtr->IsShowProjectOnly() && !StatsPtr->GetStatsQualityFlagAlwaysOn(QualityType);
		};

		const FText QualitySettingName = FText::FromString(FMaterialStatsUtils::MaterialQualityToString(QualityLevel));

		auto QualityWidget = SNew(SCheckBox)
			.OnCheckStateChanged(this, &SMaterialEditorStatsWidget::OnFlipQualityState, QualityLevel)
			.IsChecked_Lambda(Lamda_QualityCheckState)
			.IsEnabled_Lambda(Lamda_QualityCheckEnabled)
			.Content()
			[
				SNew(STextBlock)
				.Text(QualitySettingName)
			];

		Builder.AddMenuEntry(FUIAction(), QualityWidget);
	}
}

FText SMaterialEditorStatsWidget::MaterialStatsDerivedMIOptionToDescription(const EMaterialStatsDerivedMIOption Option)
{
	static_assert(static_cast<int32>(EMaterialStatsDerivedMIOption::InvalidOrMax) == 3, "Not all cases are handled in switch below!?");
	switch (Option)
	{
	case EMaterialStatsDerivedMIOption::Ignore:			return LOCTEXT("MaterialPlatformStats_IgnoreMIs", "Ignore derived material instances");
	case EMaterialStatsDerivedMIOption::CompileOnly:	return LOCTEXT("MaterialPlatformStats_CompileMIs", "Compile derived material instances");
	case EMaterialStatsDerivedMIOption::ShowStats:		return LOCTEXT("MaterialPlatformStats_ShowMIs", "Show stats for derived material instances");
	default:											return LOCTEXT("InvalidOrMax", "InvalidOrMax");
	}
}

void SMaterialEditorStatsWidget::CreateDerivedMaterialsMenu(class FMenuBuilder& Builder)
{
	DerivedMaterialInstancesComboBoxItems.SetNum(static_cast<int32>(EMaterialStatsDerivedMIOption::InvalidOrMax));
	auto AddOption = [&](EMaterialStatsDerivedMIOption Option)
	{
		DerivedMaterialInstancesComboBoxItems[static_cast<int32>(Option)] = MakeShared<EMaterialStatsDerivedMIOption>(Option);
	};
	if (bAllowIgnoringCompilationErrors)
	{
		AddOption(EMaterialStatsDerivedMIOption::Ignore);
	}
	AddOption(EMaterialStatsDerivedMIOption::CompileOnly);
	AddOption(EMaterialStatsDerivedMIOption::ShowStats);

	auto PlatformWidget = SNew(SComboBox<TSharedPtr<EMaterialStatsDerivedMIOption>>)
		.OptionsSource(&DerivedMaterialInstancesComboBoxItems)
		.OnGenerateWidget_Lambda([](TSharedPtr<EMaterialStatsDerivedMIOption> Option)
		{
			return SNew(STextBlock)
				.Text(Option.IsValid() ? MaterialStatsDerivedMIOptionToDescription(*Option) : MaterialStatsDerivedMIOptionToDescription(EMaterialStatsDerivedMIOption::InvalidOrMax));
		})
		.OnSelectionChanged_Lambda([WidgetPtr = this](TSharedPtr<EMaterialStatsDerivedMIOption> Option, ESelectInfo::Type InSelectType)
		{
			auto MaterialStats = WidgetPtr->MaterialStatsWPtr.Pin();
			if (MaterialStats.IsValid() && Option.IsValid())
			{
				MaterialStats->SetMaterialStatsDerivedMIOption(*Option);
			}
		})
	[
		SNew(STextBlock)
		.Text_Lambda([WidgetPtr = this]()
		{
			auto MaterialStats = WidgetPtr->MaterialStatsWPtr.Pin();
			if (MaterialStats.IsValid())
			{
				return MaterialStatsDerivedMIOptionToDescription(MaterialStats->GetMaterialStatsDerivedMIOption());
			}
			else
			{
				return MaterialStatsDerivedMIOptionToDescription(EMaterialStatsDerivedMIOption::InvalidOrMax);
			}
		})
	]
	;

	Builder.AddMenuEntry(FUIAction(), PlatformWidget);
}

void SMaterialEditorStatsWidget::CreateGlobalQualityMenu(class FMenuBuilder& Builder)
{
	auto GlobalQualityWidget = SNew(STextBlock)
		.Text(LOCTEXT("GlobalQualitySettings", "Global Quality Settings"));

	Builder.AddSubMenu(GlobalQualityWidget, FNewMenuDelegate::CreateSP(this, &SMaterialEditorStatsWidget::CreateQualityMenus));
}

void SMaterialEditorStatsWidget::CreateShowProjectOnlyMenu(FMenuBuilder& Builder)
{
	auto Lamda_ShowProjectOnlyCheckState = [MaterialStatsWPtr = MaterialStatsWPtr]()
	{
		const auto StatsPtr = MaterialStatsWPtr.Pin();
		return (StatsPtr.IsValid() && StatsPtr->IsShowProjectOnly()) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	};

	auto Lamda_ShowProjectOnlyFlipState = [WidgetPtr = this](const ECheckBoxState NewState)
	{
		auto MaterialStats = WidgetPtr->MaterialStatsWPtr.Pin();
		if (MaterialStats.IsValid())
		{
			MaterialStats->SetShowProjectOnly(NewState == ECheckBoxState::Checked);
			WidgetPtr->OnColumnNumChanged();
		}

		WidgetPtr->RequestRefresh();
	};

	auto ShowProjectOnlyWidget = SNew(SCheckBox)
		.OnCheckStateChanged_Lambda(Lamda_ShowProjectOnlyFlipState)
		.IsChecked_Lambda(Lamda_ShowProjectOnlyCheckState)
		.Content()
		[
			SNew(STextBlock)
			// Same optional filter as UE::UnrealEd::BuildShaderComplexityStatPlatformMenu; keep in sync.
			.Text(LOCTEXT("ShowProjectOnly", "Project Platforms Only"))
			.Margin(FMargin(2.0f, 2.0f, 4.0f, 2.0f))
		];

	Builder.AddMenuEntry(FUIAction(), ShowProjectOnlyWidget);
}

void SMaterialEditorStatsWidget::CreateShowAllShaderStatisticsMenu(FMenuBuilder& Builder)
{
	auto Lamda_ShowAllCheckState = [MaterialStatsWPtr = MaterialStatsWPtr]()
	{
		const auto StatsPtr = MaterialStatsWPtr.Pin();
		return (StatsPtr.IsValid() && StatsPtr->IsShowAllShaderStatistics()) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	};

	auto Lamda_ShowAllFlipState = [WidgetPtr = this](const ECheckBoxState NewState)
	{
		auto MaterialStats = WidgetPtr->MaterialStatsWPtr.Pin();
		if (MaterialStats.IsValid())
		{
			MaterialStats->SetShowAllShaderStatistics(NewState == ECheckBoxState::Checked);
		}

		WidgetPtr->RequestRefresh();
	};

	auto ShowAllWidget = SNew(SCheckBox)
		.OnCheckStateChanged_Lambda(Lamda_ShowAllFlipState)
		.IsChecked_Lambda(Lamda_ShowAllCheckState)
		.ToolTipText(LOCTEXT("ShowAllShaderStatisticsTooltip", "Also list statistics this shader platform declares no good/bad range for. Off by default: a shader compiler emits a great many numbers, and only the ones with a declared range (authored as [ShaderStatDefinition ...] sections in the platform's own ShaderStatDefinitions.ini) can be judged good or bad, so listing the rest buries them."))
		.Content()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ShowAllShaderStatistics", "All Platform Statistics"))
			.Margin(FMargin(2.0f, 2.0f, 4.0f, 2.0f))
		];

	Builder.AddMenuEntry(FUIAction(), ShowAllWidget);
}

EVisibility SMaterialEditorStatsWidget::GetGeneratedInstanceDisclaimerVisibility() const
{
	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (!StatsPtr.IsValid())
	{
		return EVisibility::Collapsed;
	}

	// Keyed off the selected vertex factory, not the material: there is no landscape usage flag, and an
	// asset does not know whether a landscape draws with an instance of it. Matched by name because the
	// landscape vertex factories are several and private to the Landscape module.
	const FString VertexFactoryName = StatsPtr->GetSelectedPermutation().VertexFactoryTypeName.ToString();
	return VertexFactoryName.Contains(TEXT("Landscape")) ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SMaterialEditorStatsWidget::GetSelectedPermutationText() const
{
	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (!StatsPtr.IsValid())
	{
		return FText::GetEmpty();
	}

	return FText::FromString(StatsPtr->GetPermutationDisplayName(StatsPtr->GetSelectedPermutation()));
}

TSharedRef<SWidget> SMaterialEditorStatsWidget::GetPermutationPickerContent()
{
	FMenuBuilder Builder(/*bShouldCloseWindowAfterMenuSelection=*/ true, nullptr);

	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (!StatsPtr.IsValid())
	{
		return Builder.MakeWidget();
	}

	const TArray<FMaterialStatsPermutation>& Permutations = StatsPtr->GetAvailablePermutations();
	if (Permutations.Num() == 0)
	{
		// Nothing compiled yet. Saying so beats an empty menu that looks broken.
		Builder.AddWidget(
			SNew(STextBlock)
			.Text(LOCTEXT("NoPermutationsYet", "Compiling shaders..."))
			.Margin(FMargin(8.0f, 4.0f)),
			FText::GetEmpty());

		return Builder.MakeWidget();
	}

	// Grouped, because a flat list runs to hundreds of entries: a vertex factory carries one per light map
	// policy, and a Nanite shader type one per compiled permutation. Permutations arrive sorted by display
	// name, so a group's members are already adjacent.
	// Captures the weak pointer rather than this, since a submenu's delegate runs when that submenu is
	// opened, which need not be while this widget is still alive.
	auto AddPermutationEntry = [WeakStats = MaterialStatsWPtr](FMenuBuilder& MenuBuilder, const FMaterialStatsPermutation& Permutation, const FString& Label)
	{
		MenuBuilder.AddMenuEntry(
			FText::FromString(Label),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([WeakStats, Permutation]
				{
					if (auto Stats = WeakStats.Pin())
					{
						Stats->SetSelectedPermutation(Permutation);
					}
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([WeakStats, Permutation]
				{
					auto Stats = WeakStats.Pin();
					return Stats.IsValid() && Stats->GetSelectedPermutation() == Permutation;
				})
			),
			NAME_None, EUserInterfaceActionType::RadioButton);
	};

	for (int32 Index = 0; Index < Permutations.Num(); )
	{
		const FString GroupName = StatsPtr->GetPermutationGroupName(Permutations[Index]);

		int32 GroupEnd = Index + 1;
		while (GroupEnd < Permutations.Num() && StatsPtr->GetPermutationGroupName(Permutations[GroupEnd]) == GroupName)
		{
			++GroupEnd;
		}

		// A group of one would be a submenu holding a single entry, so it stays at the top level.
		if (GroupEnd - Index == 1)
		{
			AddPermutationEntry(Builder, Permutations[Index], StatsPtr->GetPermutationDisplayName(Permutations[Index]));
		}
		else
		{
			TArray<FMaterialStatsPermutation> Group(Permutations.GetData() + Index, GroupEnd - Index);
			Builder.AddSubMenu(
				FText::FromString(GroupName),
				FText::GetEmpty(),
				FNewMenuDelegate::CreateLambda([StatsPtr, Group, AddPermutationEntry](FMenuBuilder& SubMenuBuilder)
				{
					for (const FMaterialStatsPermutation& Permutation : Group)
					{
						AddPermutationEntry(SubMenuBuilder, Permutation, StatsPtr->GetPermutationVariantName(Permutation));
					}
				}));
		}

		Index = GroupEnd;
	}

	return Builder.MakeWidget();
}

TSharedRef<SWidget> SMaterialEditorStatsWidget::GetSettingsButtonContent()
{
	FMenuBuilder Builder(false, nullptr);

	CreateShowProjectOnlyMenu(Builder);
	CreateShowAllShaderStatisticsMenu(Builder);
	Builder.AddMenuSeparator();

	CreatePlatformCategoryMenus(Builder);
	if (bShowMaterialInstancesMenu)
	{
		Builder.AddMenuSeparator();
		CreateDerivedMaterialsMenu(Builder);
	}
	Builder.AddMenuSeparator();
	CreateGlobalQualityMenu(Builder);

	return Builder.MakeWidget();
}

TSharedPtr<SWidget> SMaterialEditorStatsWidget::BuildMessageArea()
{
	MessageBoxWidget = SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight();

	return MessageBoxWidget;
}

void SMaterialEditorStatsWidget::AddMessage(const FString& Message, const bool bIsError)
{
	MessageBoxWidget->AddSlot()
		.AutoHeight()
		.Padding(2.5, 2.5)
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::Get().GetBrush(TEXT("Brushes.Recessed")))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush(bIsError ? "MessageLog.Error" : "MessageLog.Warning"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SEditableText)
					.Style(FAppStyle::Get(), TEXT("RichTextBlock.Bold"))
					.ColorAndOpacity(bIsError ? FStyleColors::Error : FStyleColors::Warning)
					.Text(FText::FromString(Message))
					.ToolTipText(FText::FromString(Message))
					.IsReadOnly(true)
				]
			]
		];
}

void SMaterialEditorStatsWidget::ClearMessages()
{
	MessageBoxWidget->ClearChildren();
}

FReply SMaterialEditorStatsWidget::OnButtonClick(EAppReturnType::Type ButtonID)
{
	auto MaterialStats = MaterialStatsWPtr.Pin();
	if (!MaterialStats.IsValid())
	{
		return FReply::Handled();
	}

	FString ShadersStats = MaterialStats->GetShadersStats();
	FPlatformApplicationMisc::ClipboardCopy(*ShadersStats);

	return FReply::Handled();
}

void SMaterialEditorStatsWidget::Construct(const FArguments& InArgs)
{
	MaterialStatsWPtr = InArgs._MaterialStatsWPtr;
	bShowMaterialInstancesMenu = InArgs._ShowMaterialInstancesMenu;
	bAllowIgnoringCompilationErrors = InArgs._AllowIgnoringCompilationErrors;

	const auto StatsPtr = MaterialStatsWPtr.Pin();

	if (!StatsPtr.IsValid())
	{
		return;
	}

	auto MessageArea = BuildMessageArea();

	SetVisibility(EVisibility::SelfHitTestInvisible);

	// construct default column headers
	PlatformColumnHeader = SNew(SHeaderRow);
	RebuildColumns();

	const auto VerticalScrollbar = SNew(SScrollBar)
		.Orientation(Orient_Vertical)
		.Thickness(FVector2D(11.0f, 11.0f));

	const auto HorizontalScrollbar = SNew(SScrollBar)
		.Orientation(Orient_Horizontal)
		.Thickness(FVector2D(11.0f, 11.0f));

	this->ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot() // this will contain the tool bar
		.Padding(0.0f)
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(4.0f, 0.0f)
			[
				// These numbers describe the asset open here. Landscape and anything else built on a
				// runtime-generated instance draws through an instance with a shader map of its own, which
				// cannot be opened, so the panel measures its parent and the two genuinely differ.
				SNew(STextBlock)
				.Visibility(this, &SMaterialEditorStatsWidget::GetGeneratedInstanceDisclaimerVisibility)
				.Text(LOCTEXT("GeneratedInstanceDisclaimer", "Stats are for this asset. Landscape draws through a generated instance with its own shaders."))
				.ToolTipText(LOCTEXT("GeneratedInstanceDisclaimerTooltip", "Landscape and similar systems render with a material instance generated at runtime, whose static parameters give it its own compiled shaders. That instance is not an asset and cannot be opened here, so these statistics are for its parent. Expect small differences against the Shader Complexity view, which measures what actually draws."))
				.ColorAndOpacity(FStyleColors::Foreground)
				.Font(FAppStyle::GetFontStyle("SmallFont"))
			]
			+SHorizontalBox::Slot()
			.FillWidth(1.0)
			[
				SNullWidget::NullWidget
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.HAlign(HAlign_Center)
				.ContentPadding(0)
				.Text(LOCTEXT("CopyStats", "CopyStats"))
				.ToolTipText(LOCTEXT("CopyStatsTooltip", "Copy all stats to the clipboard"))
				.OnClicked(this, &SMaterialEditorStatsWidget::OnButtonClick, EAppReturnType::Cancel)
			] 
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				// Which shader the numbers below describe.
				SNew(SComboButton)
				.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
				.ForegroundColor(FSlateColor::UseStyle())
				.ContentPadding(0)
				.OnGetMenuContent(this, &SMaterialEditorStatsWidget::GetPermutationPickerContent)
				.HasDownArrow(true)
				.ToolTipText(LOCTEXT("PermutationPickerTooltip", "Which shader permutation the statistics describe: a vertex factory and a light map policy. Each platform column resolves that pair to its own shader type, so the same row stays comparable across platforms."))
				.ButtonContent()
				[
					SNew(STextBlock)
					.Text(this, &SMaterialEditorStatsWidget::GetSelectedPermutationText)
					.Margin(FMargin(4.0f, 2.0f))
				]
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SComboButton)
				.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
				.ForegroundColor(FSlateColor::UseStyle())
				.ContentPadding(0)
				.OnGetMenuContent(this, &SMaterialEditorStatsWidget::GetSettingsButtonContent)
				.HasDownArrow(true)
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					// Icon
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("LevelEditor.GameSettings"))
					]
					// Text
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(2, 0, 2, 0)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("SettingsButton", "Settings"))
					]
				]
			]
		]
		+ SVerticalBox::Slot()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::Get().GetBrush(TEXT("Brushes.Recessed")))
				.Padding(0.0f)
				.HAlign(HAlign_Fill)
				[
					SNew(SScrollBox)
					.Orientation(Orient_Vertical)
					.ExternalScrollbar(VerticalScrollbar)
					+ SScrollBox::Slot()
					[
						SNew(SBorder)
						.Padding(0.0f)
						.HAlign(HAlign_Fill)
						.BorderImage(FAppStyle::Get().GetBrush(TEXT("Brushes.Recessed")))
						[
							MessageArea.ToSharedRef()
						]
					]
					+ SScrollBox::Slot()
					[
						SNew(SScrollBox)
						.Orientation(Orient_Horizontal)
						.ExternalScrollbar(HorizontalScrollbar)
						+ SScrollBox::Slot()
						[
							SAssignNew(MaterialInfoList, SListView<TSharedPtr<int32>>)
							.ExternalScrollbar(VerticalScrollbar)
							.ListItemsSource(StatsPtr->GetStatsGrid()->GetGridRowIDs())
							.OnGenerateRow(this, &SMaterialEditorStatsWidget::MakeMaterialInfoWidget)
							.Visibility(EVisibility::Visible)
							.SelectionMode(ESelectionMode::Single)
							.HeaderRow(PlatformColumnHeader)
						]
					]
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				VerticalScrollbar
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			HorizontalScrollbar
		]
];
}

TSharedRef<ITableRow> SMaterialEditorStatsWidget::MakeMaterialInfoWidget(const TSharedPtr<int32> PtrRowID, const TSharedRef<STableViewBase>& OwnerTable) const
{
	return SNew(SMaterialStatsViewRow, OwnerTable)
		.PtrRowID(PtrRowID)
		.MaterialStatsWPtr(MaterialStatsWPtr);
}

void SMaterialEditorStatsWidget::RequestRefresh()
{
	// Bumped here rather than by whoever changed the data: every such path already comes through here.
	++ContentRevision;

	MaterialInfoList->RequestListRefresh();
}

FName SMaterialEditorStatsWidget::GetRegularFontStyleName()
{
	return RegularFontStyle;
}

FName SMaterialEditorStatsWidget::GetBoldFontStyleName()
{
	return BoldFontStyle;
}

void SMaterialEditorStatsWidget::OnColumnNumChanged()
{
	auto StatsPtr = MaterialStatsWPtr.Pin();
	if (StatsPtr.IsValid() && StatsPtr->GetStatsGrid().IsValid())
	{
		StatsPtr->GetStatsGrid()->OnColumnNumChanged();
		RebuildColumns();
	}
}

#undef LOCTEXT_NAMESPACE