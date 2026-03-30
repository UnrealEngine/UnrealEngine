// Copyright Epic Games, Inc. All Rights Reserved.

#include "LogCategoryVerbositySelector.h"

#include "Common/ProviderLock.h"
#include "Components/VerticalBox.h"
#include "IRewindDebugger.h"
#include "IVisualLoggerProvider.h"
#include "RemoteSessionsManager.h"
#include "RewindDebuggerEngineEditorBridge.h"
#include "RewindDebuggerVLogRuntimeTypes.h"
#include "SessionInfo.h"
#include "Styling/AppStyle.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Images/SThrobber.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "RewindDebuggerVLog"

namespace UE::RewindDebugger
{

FVLogExtensionSessionData* GetVLogExtensionData()
{
#if WITH_TRACE_BASED_DEBUGGERS
	using namespace UE::TraceBasedDebuggers;
	if (const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance())
	{
		const TSharedPtr<FRemoteSessionsManager> RemoteSessionsManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
		const TSharedPtr<FSessionInfo> SessionInfo = RewindDebugger->GetSelectedDebugSessionInfo();
		if (SessionInfo && RemoteSessionsManager)
		{
			FVLogExtensionSessionData* DebuggerData = SessionInfo->GetDebuggerData<FVLogExtensionSessionData>();

			// Create if missing
			if (DebuggerData == nullptr)
			{
				SessionInfo->SetDebuggerData(FVLogExtensionSessionData{});
				DebuggerData = SessionInfo->GetDebuggerData<FVLogExtensionSessionData>();
			}
			return DebuggerData;
		}
	}
#endif // WITH_TRACE_BASED_DEBUGGERS

	return nullptr;
}

FText GetVerbosityAsText(const ELogVerbosity::Type InVerbosity)
{
	if (InVerbosity == UnknownVerbosity)
	{
		return LOCTEXT("UnknownVerbosity", "(unknown)");
	}

	return FText::FromString(ToString(InVerbosity));
}

FSlateFontInfo GetVerbosityFont(const ELogVerbosity::Type InVerbosity)
{
	if (InVerbosity == UnknownVerbosity)
	{
		return FAppStyle::GetFontStyle("NormalFontItalic");
	}

	return FAppStyle::GetFontStyle("BoldFont");
}

FSlateColor GetVerbosityColor(const ELogVerbosity::Type InVerbosity)
{
	// Using same colors as Unreal Insights (see FTimeMarkerTrackBuilder::GetColorByVerbosity)
	static FLinearColor Colors[] =
	{
		FLinearColor(0.0f, 0.0f, 0.0f, 1.0f), // NoLogging
		FLinearColor(1.0f, 0.0f, 0.0f, 1.0f), // Fatal
		FLinearColor(1.0f, 0.1f, 0.1f, 1.0f), // Error
		FLinearColor(0.7f, 0.5f, 0.0f, 1.0f), // Warning
		FLinearColor(0.0f, 0.7f, 0.0f, 1.0f), // Display
		FLinearColor(0.0f, 0.7f, 1.0f, 1.0f), // Log
		FLinearColor(0.7f, 0.7f, 0.7f, 1.0f), // Verbose
		FLinearColor(1.0f, 1.0f, 1.0f, 1.0f), // VeryVerbose
	};

	// Special case that represents verbosity levels waiting for the response message
	// or for categories that couldn't be found by the remote process
	static FLinearColor UnknownVerbosityColor(0.3f, 0.3f, 0.3f, 1.0f);
	if (InVerbosity == UnknownVerbosity)
	{
		return UnknownVerbosityColor;
	}

	static_assert(sizeof(Colors) / sizeof(FLinearColor) == static_cast<int>(ELogVerbosity::Type::NumVerbosity), "ELogVerbosity::Type has changed!?");
	return Colors[InVerbosity & ELogVerbosity::VerbosityMask];
}

void SLogCategoryFilter::Construct(const FArguments& InArgs)
{
	VerbosityOptions =
	{
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::NoLogging),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Fatal),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Error),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Warning),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Display),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Log),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::Verbose),
		MakeShared<ELogVerbosity::Type>(ELogVerbosity::VeryVerbose),
	};

	ChildSlot
	[
		SNew(SComboButton)
		.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("ComboButton"))
		.OnGetMenuContent(this, &SLogCategoryFilter::OnGetMenuContent)
		.ButtonContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ManageRecordingVerbosityLevels", "Recording Verbosity Levels"))
		]
	];
}

void SLogCategoryFilter::OnSearchTextChanged(const FText& InText)
{
	SearchText = InText;
	FilteredCategories.Empty(AllCategories.Num());

	if (SearchText.IsEmpty())
	{
		FilteredCategories = AllCategories;
	}
	else
	{
		for (const TSharedPtr<FLogCategoryVerbosity>& Item : AllCategories)
		{
			if (Item->CategoryName.ToString().Contains(SearchText.ToString()))
			{
				FilteredCategories.Add(Item);
			}
		}
	}

	if (ListView)
	{
		ListView->RequestListRefresh();
	}
}

TSharedRef<SWidget> SLogCategoryFilter::OnGetMenuContent()
{
	// Create switcher widget first since RefreshCategoryList will set the active slot
	SAssignNew(Switcher, SWidgetSwitcher)
		// Slot 0: waiting state (throbber while fetching verbosity levels from the remote process)
		+ SWidgetSwitcher::Slot()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SCircularThrobber)
			]
		]
		// Slot 1: ready state (verbosity filter checkbox + category list)
		+ SWidgetSwitcher::Slot()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(FMargin(5, 2))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Right)
				.Padding(FMargin(5, 2))
				[
					SNew(SCheckBox)
					.ToolTipText(LOCTEXT("VerbosityFilteringTooltip", "Whether logging functions based on LogCategories should record an entry based on the category active verbosity level."))
					.IsChecked_Lambda([this]()
						{
							return bUsingVerbosityFilterWhenRecording ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
						})
					.OnCheckStateChanged_Lambda([this](ECheckBoxState InCheckBoxState)
						{
							SetUseVerbosityLevelFiltering(InCheckBoxState == ECheckBoxState::Checked);
						})
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Right)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("FilteringEnabled", "Use verbosity level filtering"))
				]
			]
			+ SVerticalBox::Slot()
			[
				SAssignNew(ListView, SListView<TSharedPtr<FLogCategoryVerbosity>>)
				.ListItemsSource(&FilteredCategories)
				.OnGenerateRow(this, &SLogCategoryFilter::OnGenerateRow)
				.IsEnabled_Lambda([this]
					{
						return bUsingVerbosityFilterWhenRecording;
					})
			]
		]
		// Slot 2: no-connection state (shown when no remote session is established)
		+ SWidgetSwitcher::Slot()
		[
			SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Padding(FMargin(10.0f))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NoRemoteSessionConnected", "No remote session connected.\nConnect to a remote session to manage verbosity filters."))
				.AutoWrapText(true)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		];

	RefreshCategoryList();

	return SNew(SBox)
	.WidthOverride(400.0f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SAssignNew(SearchBox, SSearchBox)
			.OnTextChanged(this, &SLogCategoryFilter::OnSearchTextChanged)
			.InitialText(SearchText)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SImage).Image(FAppStyle::GetBrush("Menu.Separator"))
		]
		+ SVerticalBox::Slot()
		[
			Switcher.ToSharedRef()
		]
	];
}

TSharedRef<ITableRow> SLogCategoryFilter::OnGenerateRow(TSharedPtr<FLogCategoryVerbosity> InItem, const TSharedRef<STableViewBase>& InTable)
{
	return SNew(STableRow<TSharedPtr<UE::RewindDebugger::FLogCategoryVerbosity>>, InTable)
		.Padding(FMargin(5, 2))
		.Style(&FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("ComboBox.Row"))
		[
			SNew(SHorizontalBox)
			// Category name
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.MinWidth(40.f)
			[
				SNew(STextBlock)
				.Text(FText::FromName(InItem->CategoryName))
				.ToolTipText(FText::FromName(InItem->CategoryName))
				.Font(FAppStyle::GetFontStyle("NormalFont"))
			]
			// Verbosity combo selector
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SBox)
				.WidthOverride(150.0f)
				[
					SNew(SComboBox<TSharedPtr<ELogVerbosity::Type>>)
					.OptionsSource(&VerbosityOptions)
					.OnGenerateWidget_Lambda([](TSharedPtr<ELogVerbosity::Type> InOption)
						{
							return SNew(STextBlock)
							.Text(GetVerbosityAsText(*InOption))
							.ColorAndOpacity(GetVerbosityColor(*InOption))
							.Font(GetVerbosityFont(*InOption));
						})
					.OnSelectionChanged_Lambda([this, InItem](TSharedPtr<ELogVerbosity::Type> InNewValue, ESelectInfo::Type InSelectInfo)
						{
							if (InNewValue)
							{
								SetCategoryVerbosity(InItem->CategoryName, *InNewValue);

								// Set the verbosity for proper UI feedback but the value will be updated by the response message
								InItem->Verbosity = *InNewValue;
							}
						})
					[
						SNew(STextBlock)
						.Text_Lambda([InItem]()
							{
								return GetVerbosityAsText(InItem->GetVerbosity());
							})
						.ColorAndOpacity_Lambda([InItem]()
							{
								return GetVerbosityColor(InItem->GetVerbosity());
							})
						.Font(GetVerbosityFont(InItem->GetVerbosity()))
					]
				]
			]
		];
}

void SLogCategoryFilter::RefreshCategoryList()
{
	AllCategories.Empty();

	auto InsertFunc = [&AllCategories = AllCategories](const FName& LogCategory)
		{
			int32 InsertIndex = 0;
			for (InsertIndex = AllCategories.Num() - 1; InsertIndex >= 0; --InsertIndex)
			{
				TSharedPtr<FLogCategoryVerbosity> CheckCategory = AllCategories[InsertIndex];
				// No duplicates
				if (!CheckCategory.IsValid() || CheckCategory->CategoryName == LogCategory)
				{
					return;
				}

				if (CheckCategory->CategoryName.Compare(LogCategory) < 0)
				{
					break;
				}
			}
			AllCategories.Insert(MakeShareable(new FLogCategoryVerbosity{ LogCategory, UnknownVerbosity }), InsertIndex + 1);
		};

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (const TraceServices::IAnalysisSession* Session = RewindDebugger ? RewindDebugger->GetAnalysisSession() : nullptr)
	{
		if (const IVisualLoggerProvider* VisualLoggerProvider = Session->ReadProvider<IVisualLoggerProvider>("VisualLoggerProvider"))
		{
			TraceServices::FProviderReadScopeLock ProviderReadScope(*VisualLoggerProvider);
			VisualLoggerProvider->EnumerateCategories([InsertFunc](const FName& Category)
				{
					InsertFunc(Category);
				});
		}
	}

	// Fetch verbosity levels from the remote process
	SyncVerbosityLevels();

	// Reapply the current search text
	OnSearchTextChanged(SearchText);
}

void SLogCategoryFilter::SyncVerbosityLevels()
{
#if WITH_TRACE_BASED_DEBUGGERS
	int32 SwitcherStateIndex = SwitcherSlotIndexForReadyState;
	ON_SCOPE_EXIT
	{
		if (Switcher)
		{
			Switcher->SetActiveWidgetIndex(SwitcherStateIndex);
		}
	};

	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();

	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FRemoteSessionsManager> RemoteSessionsManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
	const TSharedPtr<FSessionInfo> SessionInfo = RewindDebugger ? RewindDebugger->GetSelectedDebugSessionInfo() : nullptr;
	if (!SessionInfo.IsValid()
		|| !RemoteSessionsManager.IsValid())
	{
		// No active remote session — show the no-connection placeholder instead of the controls
		SwitcherStateIndex = SwitcherSlotIndexForNoConnectionState;
		return;
	}

	// Nothing to sync if the list of known categories is empty
	if (AllCategories.IsEmpty())
	{
		return;
	}

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	if (DebuggerData == nullptr)
	{
		return;
	}

	// Build query message to get the verbosity levels of all discovered log categories
	FLogCategoryStatusQueryMessage Query;
	Query.Categories.Reserve(AllCategories.Num());
	for (const TSharedPtr<FLogCategoryVerbosity>& Item : AllCategories)
	{
		Query.Categories.Push(*Item);

		FLogCategoryVerbosity* CategoryState = DebuggerData->LogCategoriesStatesByName.Find(Item->CategoryName);
		if (CategoryState == nullptr)
		{
			CategoryState = &DebuggerData->LogCategoriesStatesByName.Add(Item->CategoryName);
			CategoryState->CategoryName = Item->CategoryName;
			CategoryState->Verbosity = UnknownVerbosity;
		}
	}

	// Mark session data as pending response
	DebuggerData->bPendingRefresh = true;

	// Hide the categories and display feedback for the waiting state
	SwitcherStateIndex = SwitcherSlotIndexForWaitingState;

	// Register callback when the response is received
	DebuggerData->OnDataUpdated.BindSPLambda(this, [this]()
		{
			// Update our list from the updated session data
			if (FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
			{
				for (const TSharedPtr<FLogCategoryVerbosity>& Item : AllCategories)
				{
					if (const FLogCategoryVerbosity* State = DebuggerData->LogCategoriesStatesByName.Find(Item->CategoryName))
					{
						Item->Verbosity = State->Verbosity;
						continue;
					}

					ensureMsgf(false, TEXT("The response message should contain the verbosity levels for all our current known categories."));
				}
				bUsingVerbosityFilterWhenRecording = DebuggerData->bUsingVerbosityFilterWhenRecording;
			}

			// We can now display the refreshed categories
			if (Switcher)
			{
				Switcher->SetActiveWidgetIndex(SwitcherSlotIndexForReadyState);
			}
		});

	// Send the query
	RemoteSessionsManager->SendCommand(SessionInfo->Address, Query);
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetUseVerbosityLevelFiltering(const bool bEnable)
{
#if WITH_TRACE_BASED_DEBUGGERS
	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (RewindDebugger == nullptr)
	{
		return;
	}

	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FRemoteSessionsManager> RemoteSessionsManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
	const TSharedPtr<FSessionInfo> SessionInfo = RewindDebugger->GetSelectedDebugSessionInfo();
	if (!SessionInfo.IsValid()
		|| !RemoteSessionsManager.IsValid())
	{
		// Can't send request without a valid sessions managers and an active session
		return;
	}

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	if (DebuggerData == nullptr)
	{
		return;
	}

	// Mark session data as pending response
	DebuggerData->bPendingRefresh = true;

	// Hide the categories and display feedback for the waiting state
	if (Switcher)
	{
		Switcher->SetActiveWidgetIndex(SwitcherSlotIndexForWaitingState);
	}

	// Register callback when the response is received
	DebuggerData->OnDataUpdated.BindSPLambda(this, [this]()
		{
			// Update our local flag from the updated session data
			if (FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
			{
				bUsingVerbosityFilterWhenRecording = DebuggerData->bUsingVerbosityFilterWhenRecording;
			}

			// We can now display the refreshed state
			if (Switcher)
			{
				Switcher->SetActiveWidgetIndex(SwitcherSlotIndexForReadyState);
			}
		});

	// Send command to enable/disable the filtering
	RemoteSessionsManager->SendCommand(SessionInfo->Address, FVerbosityFilteringStateChangeCommandMessage{ .bEnableFiltering = bEnable });
#endif // WITH_TRACE_BASED_DEBUGGERS
}

void SLogCategoryFilter::SetCategoryVerbosity(const FName InCategoryName, const ELogVerbosity::Type InVerbosity) const
{
#if WITH_TRACE_BASED_DEBUGGERS
	const IRewindDebugger* RewindDebugger = IRewindDebugger::Instance();
	if (RewindDebugger == nullptr)
	{
		return;
	}

	using namespace UE::TraceBasedDebuggers;
	const TSharedPtr<FRemoteSessionsManager> RemoteSessionsManager = FRewindDebuggerEngineEditorBridge::Get().GetSessionsManager();
	const TSharedPtr<FSessionInfo> SessionInfo = RewindDebugger->GetSelectedDebugSessionInfo();
	if (!SessionInfo.IsValid()
		|| !RemoteSessionsManager.IsValid())
	{
		// Can't send request without a valid sessions managers and an active session
		return;
	}

	FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData();
	if (DebuggerData == nullptr)
	{
		return;
	}

	FLogCategoryVerbosity* CategoryState = DebuggerData->LogCategoriesStatesByName.Find(InCategoryName);
	if (CategoryState == nullptr)
	{
		CategoryState = &DebuggerData->LogCategoriesStatesByName.Add(InCategoryName);
		CategoryState->CategoryName = InCategoryName;
	}

	CategoryState->Verbosity = UnknownVerbosity;

	// Mark session data as pending response
	DebuggerData->bPendingRefresh = true;

	// Hide the categories and display feedback for the waiting state
	if (Switcher)
	{
		Switcher->SetActiveWidgetIndex(SwitcherSlotIndexForWaitingState);
	}

	// Send command to change the verbosity level
	RemoteSessionsManager->SendCommand(SessionInfo->Address, FLogCategoryStateChangeCommandMessage
		{
			FLogCategoryVerbosity{.CategoryName = CategoryState->CategoryName, .Verbosity = InVerbosity}
		});
#endif // WITH_TRACE_BASED_DEBUGGERS
}

ELogVerbosity::Type SLogCategoryFilter::GetCategoryVerbosity(const FName InCategoryName) const
{
	if (FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
	{
		if (const FLogCategoryVerbosity* CategoryState = DebuggerData->LogCategoriesStatesByName.Find(InCategoryName))
		{
			return CategoryState->GetVerbosity();
		}
	}

	return UnknownVerbosity;
}

bool SLogCategoryFilter::CanChangeCategoryVerbosity(const FName InCategoryName) const
{
	// Prevent users from changing again the verbosity while we wait for the confirmation from the remote process.
	if (const FVLogExtensionSessionData* DebuggerData = GetVLogExtensionData())
	{
		if (DebuggerData->bPendingRefresh)
		{
			return false;
		}

		return true;
	}

	return false;
}

} // UE::RewindDebugger
#undef LOCTEXT_NAMESPACE
