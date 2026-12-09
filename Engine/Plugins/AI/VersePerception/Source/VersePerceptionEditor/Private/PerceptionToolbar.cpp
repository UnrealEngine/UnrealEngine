// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionToolbar.h"

#include "Common/ProviderLock.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "IGameplayProvider.h"
#include "IRewindDebugger.h"
#include "IRewindDebuggerModule.h"
#include "Modules/ModuleManager.h"
#include "PerceptionDetails.h"
#include "PerceptionTraceNames.h"
#include "PerceptionTraceProvider.h"
#include "PerceptionTraceTimeline.h"
#include "RewindDebuggerTypes.h"
#include "Styling/AppStyle.h"
#include "Styling/ToolBarStyle.h"
#include "ToolMenus.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "PerceptionToolbar"

namespace UE::VersePerception::Editor
{

namespace PerceptionToolbarLocals
{
	/** Whether the Rewind Debugger toolbar shows the Perception dropdown when the session has perception data. */
	bool GRewindToolbar = true;
	FAutoConsoleVariableRef CVarRewindToolbar(
		TEXT("ai.debug.VersePerception.RewindToolbar"),
		GRewindToolbar,
		TEXT("Shows the Perception dropdown on the Rewind Debugger toolbar when the session recorded Verse perception."),
		ECVF_Default);

	/** Owner the toolbar entry is registered under. */
	const FName ToolbarOwnerName("VersePerceptionToolbar");

	/** Detectors above which the dropdown shows a search box. */
	constexpr int32 SearchThreshold = 10;

	/** Pixel size of a detector row's sense swatch. */
	constexpr float SwatchSize = 10.f;

	/** Handle of the tool menus startup callback. */
	FDelegateHandle StartupCallbackHandle;

	/** Handle of the module manager callback that waits for the Rewind Debugger module to load. */
	FDelegateHandle ModulesChangedHandle;

	/** Name of the Rewind Debugger editor module. */
	const FName RewindDebuggerModuleName("RewindDebugger");

	/** The perception provider of the Rewind Debugger's session, or null. */
	const FPerceptionTraceProvider* GetPerceptionProvider()
	{
		const IRewindDebugger* Debugger = IRewindDebugger::Instance();
		const TraceServices::IAnalysisSession* Session = Debugger != nullptr ? Debugger->GetAnalysisSession() : nullptr;
		return Session != nullptr ? Session->ReadProvider<FPerceptionTraceProvider>(FPerceptionTraceProvider::ProviderName) : nullptr;
	}

	/** Whether the dropdown is shown now. */
	bool IsToolbarEntryVisible()
	{
		return IsPerceptionToolbarVisible(GetPerceptionProvider(), GRewindToolbar);
	}

	/** Name of a dropdown row: the detector's sense, or Awareness. */
	FText GetRowName(const FDetectorSummary& Summary)
	{
		return Summary.bAwareness ? LOCTEXT("AwarenessRow", "Awareness") : GetSenseDisplayName(Summary.Sense);
	}

	/** Makes the Rewind Debugger debug the entity of the row's object and selects its track; an awareness row's object is the entity. */
	void DebugRow(const FDetectorSummary& Summary)
	{
		const uint64 DetectorId = Summary.DetectorId;
		IRewindDebugger* Debugger = IRewindDebugger::Instance();
		const TraceServices::IAnalysisSession* Session = Debugger != nullptr ? Debugger->GetAnalysisSession() : nullptr;
		if (Session == nullptr)
		{
			return;
		}

		uint64 EntityId = DetectorId;
		if (const IGameplayProvider* GameplayProvider = Summary.bAwareness ? nullptr : FindGameplayProvider(Session))
		{
			TraceServices::FProviderReadScopeLock ReadScope(*GameplayProvider);
			if (const FObjectInfo* Info = GameplayProvider->FindObjectInfo(DetectorId); Info != nullptr && Info->GetOuterUObjectId() != 0)
			{
				EntityId = Info->GetOuterUObjectId();
			}
		}
		Debugger->SetObjectToDebug(RewindDebugger::FObjectId(EntityId));
		Debugger->SelectTrack(RewindDebugger::FObjectId(DetectorId));
	}

	/** A subject heading or a detector in the dropdown. */
	struct FPickerRow
	{
		/** Whether the row is a subject heading. */
		bool bHeading = false;

		/** The detector, or on a heading only its label. */
		FDetectorSummary Summary;
	};

	/** Lists every recorded detector grouped by subject, one row per sense; clicking one debugs it. */
	class SPerceptionDetectorPicker : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SPerceptionDetectorPicker) {}
		SLATE_END_ARGS()

		/** Snapshots the detectors at the scrub time and builds the list. */
		void Construct(const FArguments& InArgs)
		{
			const IRewindDebugger* Debugger = IRewindDebugger::Instance();
			const TraceServices::IAnalysisSession* Session = Debugger != nullptr ? Debugger->GetAnalysisSession() : nullptr;
			if (const FPerceptionTraceProvider* Provider = GetPerceptionProvider())
			{
				const IGameplayProvider* GameplayProvider = FindGameplayProvider(Session);
				TraceServices::FProviderReadScopeLock ReadScope(*Provider);
				TOptional<TraceServices::FProviderReadScopeLock> GameplayReadScope;
				if (GameplayProvider != nullptr)
				{
					GameplayReadScope.Emplace(*GameplayProvider);
				}
				Summaries = GatherDetectorSummaries(*Provider, Debugger->GetScrubTime(), [GameplayProvider](uint64 ObjectId) { return GetTracedObjectName(GameplayProvider, ObjectId); });
			}

			ChildSlot
			[
				SNew(SBox)
				.MinDesiredWidth(320.f)
				.MaxDesiredHeight(480.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(4.f)
					[
						SNew(SSearchBox)
						.Visibility(Summaries.Num() > SearchThreshold ? EVisibility::Visible : EVisibility::Collapsed)
						.HintText(LOCTEXT("SearchHint", "Search detectors"))
						.OnTextChanged(this, &SPerceptionDetectorPicker::OnFilterTextChanged)
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.f)
					[
						SAssignNew(ListView, SListView<TSharedPtr<FPickerRow>>)
						.ListItemsSource(&Rows)
						.OnGenerateRow(this, &SPerceptionDetectorPicker::GenerateRow)
						.OnMouseButtonClick(this, &SPerceptionDetectorPicker::OnRowClicked)
						.OnIsSelectableOrNavigable(this, &SPerceptionDetectorPicker::IsRowSelectable)
						.SelectionMode(ESelectionMode::Single)
					]
				]
			];
			ApplyFilter();
		}

	private:
		/** Rebuilds the rows from the summaries that match the search text. */
		void ApplyFilter()
		{
			Rows.Reset();
			TOptional<FString> LastLabel;
			for (const FDetectorSummary& Summary : Summaries)
			{
				if (!FilterText.IsEmpty() && !Summary.Label.Contains(FilterText) && !GetRowName(Summary).ToString().Contains(FilterText))
				{
					continue;
				}
				if (!LastLabel.IsSet() || LastLabel.GetValue() != Summary.Label)
				{
					LastLabel = Summary.Label;
					TSharedPtr<FPickerRow> Heading = MakeShared<FPickerRow>();
					Heading->bHeading = true;
					Heading->Summary.Label = Summary.Label;
					Rows.Add(MoveTemp(Heading));
				}
				TSharedPtr<FPickerRow> Row = MakeShared<FPickerRow>();
				Row->Summary = Summary;
				Rows.Add(MoveTemp(Row));
			}
			if (ListView.IsValid())
			{
				ListView->RequestListRefresh();
			}
		}

		/** Applies the search box's text. */
		void OnFilterTextChanged(const FText& InText)
		{
			FilterText = InText.ToString().TrimStartAndEnd();
			ApplyFilter();
		}

		/** A heading or detector row. */
		TSharedRef<ITableRow> GenerateRow(TSharedPtr<FPickerRow> Row, const TSharedRef<STableViewBase>& OwnerTable)
		{
			const FDetectorSummary& Summary = Row->Summary;
			const FLinearColor SenseColor = Summary.bAwareness ? GetAwarenessColor(TOptional<ESense>()) : Summary.Sense.IsSet() ? GetSenseColor(Summary.Sense.GetValue()) : FLinearColor::Gray;
			if (Row->bHeading)
			{
				return SNew(STableRow<TSharedPtr<FPickerRow>>, OwnerTable)
					.ShowSelection(false)
					[
						SNew(STextBlock)
						.Text(FText::FromString(Summary.Label))
						.Font(FAppStyle::GetFontStyle("BoldFont"))
					];
			}

			return SNew(STableRow<TSharedPtr<FPickerRow>>, OwnerTable)
				.ToolTipText(LOCTEXT("DetectorToolTip", "Debug this detector's entity in the Rewind Debugger."))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(8.f, 0.f, 4.f, 0.f)
					[
						SNew(SBox)
						.WidthOverride(SwatchSize)
						.HeightOverride(SwatchSize)
						[
							SNew(SImage)
							.Image(FAppStyle::GetBrush("WhiteBrush"))
							.ColorAndOpacity(SenseColor)
						]
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(GetRowName(Summary))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(8.f, 0.f, 0.f, 0.f)
					[
						SNew(STextBlock)
						.Text(FText::Format(Summary.bAwareness ? LOCTEXT("RecordCount", "{0} records") : LOCTEXT("DetectionCount", "{0} detections"), FText::AsNumber(Summary.DetectionCount)))
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(8.f, 0.f, 4.f, 0.f)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("DetectingNow", "Detecting"))
						.ColorAndOpacity(SenseColor)
						.Visibility(Summary.bDetectingNow ? EVisibility::Visible : EVisibility::Hidden)
					]
				];
		}

		/** Whether Row can be selected; rows only report clicks when selectable, and headings are not. */
		bool IsRowSelectable(TSharedPtr<FPickerRow> Row) const
		{
			return Row.IsValid() && !Row->bHeading;
		}

		/** Debugs the clicked detector and closes the dropdown. */
		void OnRowClicked(TSharedPtr<FPickerRow> Row)
		{
			if (Row.IsValid() && !Row->bHeading)
			{
				DebugRow(Row->Summary);
				FSlateApplication::Get().DismissAllMenus();
			}
		}

		/** Every recorded detector when the dropdown opened, sorted by sense then label. */
		TArray<FDetectorSummary> Summaries;

		/** Headings and detectors that match the search text. */
		TArray<TSharedPtr<FPickerRow>> Rows;

		/** Search text; empty shows every detector. */
		FString FilterText;

		/** The list widget. */
		TSharedPtr<SListView<TSharedPtr<FPickerRow>>> ListView;
	};

	/** Adds the dropdown to the Rewind Debugger toolbar. */
	void ExtendToolbar()
	{
		const IRewindDebuggerModule* RewindDebuggerModule = FModuleManager::GetModulePtr<IRewindDebuggerModule>(RewindDebuggerModuleName);
		if (RewindDebuggerModule == nullptr)
		{
			return;
		}

		FToolMenuOwnerScoped OwnerScope(ToolbarOwnerName);
		UToolMenu* Menu = UToolMenus::Get()->ExtendMenu(RewindDebuggerModule->GetMainToolbarName());
		// Section separators cannot be hidden. The entry has its own separator that hides with it.
		FToolMenuSection& Section = Menu->FindOrAddSection("CategoriesControls");
		FToolMenuEntry Separator = FToolMenuEntry::InitWidget("VersePerceptionSeparator", SNullWidget::NullWidget, FText::GetEmpty());
		Separator.MakeCustomWidget = FNewToolMenuCustomWidget::CreateLambda([](const FToolMenuContext&, const FToolMenuCustomWidgetContext& WidgetContext) -> TSharedRef<SWidget>
		{
			const FToolBarStyle& ToolBarStyle = WidgetContext.StyleSet->GetWidgetStyle<FToolBarStyle>(WidgetContext.StyleName);
			return SNew(SBox)
				.Padding(ToolBarStyle.SeparatorPadding)
				[
					SNew(SSeparator)
					.Orientation(Orient_Vertical)
					.Thickness(ToolBarStyle.SeparatorThickness)
					.SeparatorImage(&ToolBarStyle.SeparatorBrush)
				];
		});
		Separator.Visibility = FIsActionButtonVisible::CreateStatic(&IsToolbarEntryVisible);
		Separator.InsertPosition = FToolMenuInsert("Categories", EToolMenuInsertType::After);
		Section.AddEntry(Separator);

		FToolMenuEntry Entry = FToolMenuEntry::InitComboButton(
			"VersePerception",
			FUIAction(FExecuteAction(), FCanExecuteAction(), FIsActionChecked(), FIsActionButtonVisible::CreateStatic(&IsToolbarEntryVisible)),
			FNewToolMenuChoice(FNewToolMenuWidget::CreateLambda([](const FToolMenuContext&) -> TSharedRef<SWidget> { return SNew(SPerceptionDetectorPicker); })),
			LOCTEXT("PerceptionLabel", "Perception"),
			LOCTEXT("PerceptionToolTip", "Lists every recorded perception detector; choose one to debug its entity."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Visible"));
		Entry.InsertPosition = FToolMenuInsert("VersePerceptionSeparator", EToolMenuInsertType::After);
		Section.AddEntry(Entry);
	}
}

void RegisterPerceptionToolbar()
{
	using namespace PerceptionToolbarLocals;

	// Do not load RewindDebugger from here. It must start after RewindDebuggerRuntime creates its runtime instance.
	if (FModuleManager::Get().IsModuleLoaded(RewindDebuggerModuleName))
	{
		StartupCallbackHandle = UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateStatic(&ExtendToolbar));
		return;
	}

	ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddLambda([](const FName ModuleName, const EModuleChangeReason Reason)
	{
		if (ModuleName == RewindDebuggerModuleName && Reason == EModuleChangeReason::ModuleLoaded)
		{
			FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
			ModulesChangedHandle.Reset();
			StartupCallbackHandle = UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateStatic(&ExtendToolbar));
		}
	});
}

void UnregisterPerceptionToolbar()
{
	FModuleManager::Get().OnModulesChanged().Remove(PerceptionToolbarLocals::ModulesChangedHandle);
	PerceptionToolbarLocals::ModulesChangedHandle.Reset();
	UToolMenus::UnRegisterStartupCallback(PerceptionToolbarLocals::StartupCallbackHandle);
	UToolMenus::UnregisterOwner(PerceptionToolbarLocals::ToolbarOwnerName);
}

} // namespace UE::VersePerception::Editor

#undef LOCTEXT_NAMESPACE
