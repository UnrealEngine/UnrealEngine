// Copyright Epic Games, Inc. All Rights Reserved.
#include "Views/SignalFlowDashboardViewFactory.h"

#include "AudioInsightsModule.h"
#include "AudioInsightsStyle.h"
#include "AudioInsightsTimingViewExtender.h"
#include "Cache/AudioInsightsCacheManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAudioInsightsModule.h"
#include "Internationalization/Text.h"
#include "Providers/SignalFlowTraceProvider.h"
#include "SignalFlowEditorCommands.h"
#include "Styling/StyleColors.h"
#include "Views/SignalFlowNodes.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SSeparator.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#else
#include "AudioInsightsComponent.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	namespace FSignalFlowDashboardViewFactoryPrivate
	{
		const FName ButtonStyleName = "SimpleButton";
		const FName ButtonTextStyleName = "SmallButtonText";

		constexpr float GraphWidthProp = 0.8f;
		constexpr float SourcesListHeightProp = 0.5f;
		constexpr float BusListHeightProp = 0.2f;
		constexpr float SubmixesListHeightProp = 0.3f;

		constexpr float ToolbarButtonHeight = 20.0f;
		constexpr float ToolbarButtonPaddingX = 8.0f;
		constexpr float ToolbarButtonPaddingY = 8.0f;

		FText GetParamFilterName(const ESignalFlowNodeDetailParam Param)
		{
			switch (Param)
			{
				case ESignalFlowNodeDetailParam::Amplitude:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_Amplitude", "Amplitude");

				case ESignalFlowNodeDetailParam::Volume:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_Volume", "Volume");

				case ESignalFlowNodeDetailParam::Pitch:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_Pitch", "Pitch");

				case ESignalFlowNodeDetailParam::LPFFreq:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_LPFFreq", "LPF Freq");

				case ESignalFlowNodeDetailParam::HPFFreq:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_HPFFreq", "HPF Freq");

				case ESignalFlowNodeDetailParam::Priority:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_Priority", "Priority");

				case ESignalFlowNodeDetailParam::Distance:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_Distance", "Distance");

				case ESignalFlowNodeDetailParam::Attenuation:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_Attenuation", "Distance/Occlusion Attenuation");

				case ESignalFlowNodeDetailParam::RelativeRenderCost:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_RelativeRanderCost", "Rel. Render Cost");

				case ESignalFlowNodeDetailParam::SendOutputVolume:
					return LOCTEXT("AudioDashboard_SignalFlow_Param_SendOutputVolume", "Send Output Vol.");

				default:
					ensureMsgf(false, TEXT("Unrecognized ESignalFlowNodeDetailParam value"));
					break;
			}

			return FText::GetEmpty();
		}

		const FSlateRoundedBoxBrush& GetRoundedBoxBrush()
		{
			static const FSlateRoundedBoxBrush RoundedBoxBrush(FLinearColor::White, 8.0f);
			return RoundedBoxBrush;
		}
	}

	FReply SSignalFlowDashboard::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
	{
		if (OnKeyDownHandler.IsBound())
		{
			return OnKeyDownHandler.Execute(MyGeometry, InKeyEvent);
		}

		return FReply::Unhandled();
	}

	FSignalFlowDashboardViewFactory::FSignalFlowDashboardViewFactory()
	{
		IAudioInsightsTraceModule& AudioInsightsTraceModule = IAudioInsightsModule::GetChecked().GetTraceModule();

		SignalFlowProvider = MakeShared<FSignalFlowTraceProvider>();

		AudioInsightsTraceModule.AddTraceProvider(SignalFlowProvider);

		Providers = TArray<TSharedPtr<FTraceProviderBase>>
		{
			SignalFlowProvider
		};

		FSignalFlowEditorCommands::Register();
		BindCommands();

		SignalFlowProvider->OnRequestGraphRefresh.AddRaw(this, &FSignalFlowDashboardViewFactory::OnRequestGraphRefresh);
		SignalFlowProvider->OnResetGraph.AddRaw(this, &FSignalFlowDashboardViewFactory::Reset);

#if WITH_EDITOR
		FSignalFlowSettings::OnReadSettings.AddRaw(this, &FSignalFlowDashboardViewFactory::OnReadEditorSettings);
		FSignalFlowSettings::OnWriteSettings.AddRaw(this, &FSignalFlowDashboardViewFactory::OnWriteEditorSettings);
#endif // WITH_EDITOR
	}

	FSignalFlowDashboardViewFactory::~FSignalFlowDashboardViewFactory()
	{
		const TSharedPtr<FSignalFlowTraceProvider> Provider = FindProvider<FSignalFlowTraceProvider>();
		if (Provider.IsValid())
		{
			Provider->OnRequestGraphRefresh.RemoveAll(this);
			Provider->OnResetGraph.RemoveAll(this);
		}

#if WITH_EDITOR
		FSignalFlowSettings::OnReadSettings.RemoveAll(this);
		FSignalFlowSettings::OnWriteSettings.RemoveAll(this);
#endif // WITH_EDITOR

		FSignalFlowEditorCommands::Unregister();
	}

	FName FSignalFlowDashboardViewFactory::GetName() const
	{
		return "SignalFlow";
	}

	FText FSignalFlowDashboardViewFactory::GetDisplayName() const
	{
		return LOCTEXT("AudioDashboard_SignalFlow_DisplayName", "Signal Flow");
	}
	
	FSlateIcon FSignalFlowDashboardViewFactory::GetIcon() const
	{
		return FSlateStyle::Get().CreateIcon("AudioInsights.Icon.Submix"); // TODO: we should request a unique icon for this dashboard
	}

	EDefaultDashboardTabStack FSignalFlowDashboardViewFactory::GetDefaultTabStack() const
	{
		return EDefaultDashboardTabStack::Analysis;
	}

	TSharedRef<SWidget> FSignalFlowDashboardViewFactory::MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs)
	{
		using namespace FSignalFlowDashboardViewFactoryPrivate;

		if (!DashboardWidget.IsValid())
		{
			SAssignNew(DashboardWidget, SSignalFlowDashboard)

			+ SSignalFlowDashboard::Slot()
			.AutoHeight()
			[
				CreateToolbar()
			]

			+ SSignalFlowDashboard::Slot()
			.FillHeight(1.0f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f - GraphWidthProp)
				[
					CreateSelectionPanel()
				]
				
				+ SHorizontalBox::Slot()
				.FillWidth(GraphWidthProp)
				[
					CreateGraphSection()
				]
			];

			DashboardWidget->SetOnKeyDownHandler(FOnKeyDown::CreateSP(this, &FSignalFlowDashboardViewFactory::OnKeyDown));
		}

#if WITH_EDITOR
		// Read the editor settings after the widget has been created
		FSignalFlowSettings::OnRequestReadSettings.Broadcast();
#endif // WITH_EDITOR

		return DashboardWidget->AsShared();
	}

	FReply FSignalFlowDashboardViewFactory::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
	{
		if (GraphWidgetContents.IsValid())
		{
			if (CommandList && CommandList->ProcessCommandBindings(InKeyEvent))
			{
				return FReply::Handled();
			}
#if WITH_EDITOR
			else if (AssetContextMenuHelper.ProcessCommandBindings(InKeyEvent))
			{
				return FReply::Handled();
			}
#endif // WITH_EDITOR
		}

		return FReply::Unhandled();
	}

	void FSignalFlowDashboardViewFactory::Reset()
	{
		if (GraphWidgetContents.IsValid())
		{
			GraphWidgetContents->ResetGraph();
		}

		SetNewSelection(nullptr);
	}

	void FSignalFlowDashboardViewFactory::SRowWidget::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable, TSharedPtr<FSignalFlowDashboardEntry> Entry)
	{
		if (!Entry.IsValid())
		{
			return;
		}

		RowEntry = Entry;

		STableRow<TSharedPtr<FSignalFlowDashboardEntry>>::Construct
		(
			STableRow<TSharedPtr<FSignalFlowDashboardEntry>>::FArguments()
			.Style(InArgs._Style)
			.Padding(4.0f)
			.Content()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SImage)
					.Image(FSlateStyle::Get().CreateIcon(RowEntry->IconName).GetIcon())
					.ColorAndOpacity(SSignalFlowGraphStyle::GetNodeAccentColor(RowEntry->EntryType))
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.Text(RowEntry->GetDisplayName())
				]
			]
			, InOwnerTable
		);
	}

	const FTableRowStyle* FSignalFlowDashboardViewFactory::GetRowStyle() const
	{
		return &FSlateStyle::Get().GetWidgetStyle<FTableRowStyle>("TreeDashboard.TableViewRow");
	}

	void FSignalFlowDashboardViewFactory::BindCommands()
	{
		CommandList = MakeShared<FUICommandList>();

		const FSignalFlowEditorCommands& Commands = FSignalFlowEditorCommands::Get();

		CommandList->MapAction(
			Commands.GetToggleHorizontalViewCommand(),
			FExecuteAction::CreateLambda([this]() { ToggleGraphOrientation(); }),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([this]() { return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == Orient_Horizontal; }));

		CommandList->MapAction(
			Commands.GetJustifyBottomCommand(),
			FExecuteAction::CreateLambda([this]() { SetHorizontalJustification(ESignalFlowHorizontalJustification::Bottom); }),
			FCanExecuteAction::CreateLambda([this](){ return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Horizontal; }),
			FIsActionChecked::CreateLambda([this]() { return HorizontalGraphJustification == ESignalFlowHorizontalJustification::Bottom; }));

		CommandList->MapAction(
			Commands.GetJustifyHorizontalCenterCommand(),
			FExecuteAction::CreateLambda([this]() { SetHorizontalJustification(ESignalFlowHorizontalJustification::Center); }),
			FCanExecuteAction::CreateLambda([this]() { return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Horizontal; }),
			FIsActionChecked::CreateLambda([this]() { return HorizontalGraphJustification == ESignalFlowHorizontalJustification::Center; }));

		CommandList->MapAction(
			Commands.GetJustifyTopCommand(),
			FExecuteAction::CreateLambda([this]() { SetHorizontalJustification(ESignalFlowHorizontalJustification::Top); }),
			FCanExecuteAction::CreateLambda([this]() { return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Horizontal; }),
			FIsActionChecked::CreateLambda([this]() { return HorizontalGraphJustification == ESignalFlowHorizontalJustification::Top; }));

		CommandList->MapAction(
			Commands.GetJustifyLeftCommand(),
			FExecuteAction::CreateLambda([this]() { SetVerticalJustification(ESignalFlowVerticalJustification::Left); }),
			FCanExecuteAction::CreateLambda([this]() { return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Vertical; }),
			FIsActionChecked::CreateLambda([this]() { return VerticalGraphJustification == ESignalFlowVerticalJustification::Left; }));

		CommandList->MapAction(
			Commands.GetJustifyVerticalCenterCommand(),
			FExecuteAction::CreateLambda([this]() { SetVerticalJustification(ESignalFlowVerticalJustification::Center); }),
			FCanExecuteAction::CreateLambda([this]() { return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Vertical; }),
			FIsActionChecked::CreateLambda([this]() { return VerticalGraphJustification == ESignalFlowVerticalJustification::Center; }));

		CommandList->MapAction(
			Commands.GetJustifyRightCommand(),
			FExecuteAction::CreateLambda([this]() { SetVerticalJustification(ESignalFlowVerticalJustification::Right); }),
			FCanExecuteAction::CreateLambda([this]() { return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Vertical; }),
			FIsActionChecked::CreateLambda([this]() { return VerticalGraphJustification == ESignalFlowVerticalJustification::Right; }));

		CommandList->MapAction(
			Commands.GetShowNodeDetailsCommand(),
			FExecuteAction::CreateLambda([this]() { ToggleShowNodeDetails(); }),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([this]() { return bShowNodeDetails; }));

		CommandList->MapAction(
			Commands.GetPauseOnSelectCommand(),
			FExecuteAction::CreateLambda([this]() { TogglePauseGraphEnabled(); }),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([this]() { return bPauseGraphOnSelect; }));

		CommandList->MapAction(
			Commands.GetToggleAnimateWiresCommand(),
			FExecuteAction::CreateLambda([this]() { ToggleAnimateWires(); }),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([this]() { return bAnimateWires; }));

		CommandList->MapAction(
			Commands.GetCenterViewCommand(),
			FExecuteAction::CreateLambda([this]() { ScrollGraphViewToSelectedNode(true /*bResetZoom*/); }));

		CommandList->MapAction(
			Commands.GetResetTimestampPauseCommand(),
			FExecuteAction::CreateLambda([this]() { ResetPauseTimestamp(); }));
	}

	TSharedRef<SWidget> FSignalFlowDashboardViewFactory::CreateToolbar()
	{
		using namespace FSignalFlowDashboardViewFactoryPrivate;

		return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.AutoWidth()
		[
			CreateToolbarToggleControls()
		]
			
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.AutoWidth()
		.Padding(ToolbarButtonPaddingX, 0.0f)
		[
			SNew(SSeparator)
			.Orientation(EOrientation::Orient_Vertical)
		]

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.AutoWidth()
		[
			CreateToolbarButtonActions()
		]

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Left)
		.AutoWidth()
		.Padding(ToolbarButtonPaddingX, 0.0f)
		[
			SNew(SSeparator)
			.Orientation(EOrientation::Orient_Vertical)
		]

		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
			
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Right)
		.AutoWidth()
		[
			CreateToolbarSettingsMenu()
		];
	}

	TSharedRef<SWidget> FSignalFlowDashboardViewFactory::CreateToolbarSettingsMenu()
	{
		using namespace FSignalFlowDashboardViewFactoryPrivate;
		
		return SNew(SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
			.OnGetMenuContent(this, &FSignalFlowDashboardViewFactory::OnGetSettingsMenuContent)
			.MenuPlacement(EMenuPlacement::MenuPlacement_ComboBoxRight)
			.HasDownArrow(false)
			.ToolTipText(LOCTEXT("AudioDashboard_SignalFlow_SettingsTooltip", "Open the settings menu."))
			.ButtonContent()
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(5.0, 0.0f)
				[
					SNew(SImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
					.Image(FSlateStyle::Get().GetBrush("AudioInsights.Icon.Settings"))
				]
			];
	}

	TSharedRef<SWidget> FSignalFlowDashboardViewFactory::CreateToolbarToggleControls()
	{
		using namespace FSignalFlowDashboardViewFactoryPrivate;

		const FSlateStyle& Style = FSlateStyle::Get();

		TFunction<FSlateColor()> HorizontalFlowColorFunc = [this]()
		{ 
			return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == Orient_Horizontal ? FSlateColor(FColor::Green) : FSlateColor::UseForeground();
		};

		TFunction<FSlateColor()> NodeDetailsColorFunc = [this]()
		{ 
			return bShowNodeDetails ? FSlateColor(FColor::Green) : FSlateColor::UseForeground();
		};

		TFunction<FSlateColor()> PauseOnSelectColorFunc = [this]()
		{ 
			return bPauseGraphOnSelect ? FSlateColor(FColor::Green) : FSlateColor::UseForeground();
		};

		return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(ToolbarButtonPaddingX, ToolbarButtonPaddingY)
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(ButtonStyleName))
			.ToolTipText(LOCTEXT("AudioDashboard_SignalFlow_HorizontalFlowTooltip", "Toggles between horizontally/vertically orienting the Signal Flow graph. (Ctrl + h)"))
			.OnClicked_Lambda([this]()
			{
				ToggleGraphOrientation();

				return FReply::Handled();
			})
			[
				Style.CreateToggleButtonContent("AudioInsights.Icon.SignalFlow.HorizontalFlow",
												ButtonTextStyleName,
												HorizontalFlowColorFunc,
												[]() { return LOCTEXT("AudioDashboard_SignalFlow_HorizontalFlow", "Horizontal Flow"); },
												ToolbarButtonHeight)
			]
		]
		
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(ToolbarButtonPaddingX, ToolbarButtonPaddingY)
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(ButtonStyleName))
			.ToolTipText(LOCTEXT("AudioDashboard_SignalFlow_NodeDetailsTooltip", "Toggles visibility of node details. (Ctrl + d)"))
			.OnClicked_Lambda([this]()
			{
				ToggleShowNodeDetails();

				return FReply::Handled();
			})
			[
				Style.CreateToggleButtonContent("AudioInsights.Icon.SignalFlow.NodeDetails",
												ButtonTextStyleName,
												NodeDetailsColorFunc,
												[]() { return LOCTEXT("AudioDashboard_SignalFlow_NodeDetails", "Node Details"); },
												ToolbarButtonHeight)
			]
		]
		
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(ToolbarButtonPaddingX, ToolbarButtonPaddingY)
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(ButtonStyleName))
			.ToolTipText(LOCTEXT("AudioDashboard_SignalFlow_PauseTimestampTooltip", "Toggles pausing the graph at the current timestamp when selecting a node. (Ctrl + p)"))
			.OnClicked_Lambda([this]()
			{
				TogglePauseGraphEnabled();

				return FReply::Handled();
			})
			[
				Style.CreateToggleButtonContent("AudioInsights.Icon.Pause",
												ButtonTextStyleName,
												PauseOnSelectColorFunc,
												[]() { return LOCTEXT("AudioDashboard_SignalFlow_PauseTimestamp", "Pause on Select"); },
												ToolbarButtonHeight)
			]
		];
	}
	
	TSharedRef<SWidget> FSignalFlowDashboardViewFactory::CreateToolbarButtonActions()
	{
		using namespace FSignalFlowDashboardViewFactoryPrivate;

		const FSlateStyle& Style = FSlateStyle::Get();

		// Button actions
		return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(ToolbarButtonPaddingX, ToolbarButtonPaddingY)
		[
			SNew(SButton)
			.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(ButtonStyleName))
			.ToolTipText(LOCTEXT("AudioDashboard_SignalFlow_CenterViewTooltip", "Focus the graph view on the selected node. (Ctrl + f)"))
			.OnClicked_Lambda([this]()
			{
				return ScrollGraphViewToSelectedNode(true /*bResetZoom*/);
			})
			[
				Style.CreateButtonContentWidget("AudioInsights.Icon.SignalFlow.CenterView", FText::GetEmpty(), ButtonTextStyleName)
			]
		]
		
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(ToolbarButtonPaddingX, ToolbarButtonPaddingY)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SSegmentedControl<ESignalFlowHorizontalJustification>)
				.Visibility_Lambda([this]()
				{
					return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Horizontal
																										? EVisibility::Visible
																										: EVisibility::Collapsed;
				})
				.OnValueChanged(this, &FSignalFlowDashboardViewFactory::SetHorizontalJustification)
				.Value_Lambda([this]
				{
					return HorizontalGraphJustification;
				})
					
				+ SSegmentedControl<ESignalFlowHorizontalJustification>::Slot(ESignalFlowHorizontalJustification::Bottom)
				.ToolTip(LOCTEXT("AudioDashboard_SignalFlow_HorizontalJustification_Bottom_Tooltip", "Position nodes towards the bottom."))
				.Icon(FSlateStyle::Get().GetBrush("AudioInsights.Icon.SignalFlow.AlignHorizontalBottom"))
				
				+ SSegmentedControl<ESignalFlowHorizontalJustification>::Slot(ESignalFlowHorizontalJustification::Center)
				.ToolTip(LOCTEXT("AudioDashboard_SignalFlow_HorizontalJustification_Center_Tooltip", "Position nodes around the center."))
				.Icon(FSlateStyle::Get().GetBrush("AudioInsights.Icon.SignalFlow.AlignHorizontalCenter"))

				+ SSegmentedControl<ESignalFlowHorizontalJustification>::Slot(ESignalFlowHorizontalJustification::Top)
				.ToolTip(LOCTEXT("AudioDashboard_SignalFlow_HorizontalJustification_Top_Tooltip", "Position nodes towards the top."))
				.Icon(FSlateStyle::Get().GetBrush("AudioInsights.Icon.SignalFlow.AlignHorizontalTop"))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SSegmentedControl<ESignalFlowVerticalJustification>)
				.Visibility_Lambda([this]()
				{
					return GraphWidgetContents.IsValid() && GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Vertical
																										? EVisibility::Visible
																										: EVisibility::Collapsed;
				})
				.OnValueChanged(this, &FSignalFlowDashboardViewFactory::SetVerticalJustification)
				.Value_Lambda([this]
				{
					return VerticalGraphJustification;
				})
					
				+ SSegmentedControl<ESignalFlowVerticalJustification>::Slot(ESignalFlowVerticalJustification::Left)
				.ToolTip(LOCTEXT("AudioDashboard_SignalFlow_VerticalJustification_Left_Tooltip", "Position nodes towards the left."))
				.Icon(FSlateStyle::Get().GetBrush("AudioInsights.Icon.SignalFlow.AlignVerticalLeft"))
				
				+ SSegmentedControl<ESignalFlowVerticalJustification>::Slot(ESignalFlowVerticalJustification::Center)
				.ToolTip(LOCTEXT("AudioDashboard_SignalFlow_VerticalJustification_Center_Tooltip", "Position nodes around the center."))
				.Icon(FSlateStyle::Get().GetBrush("AudioInsights.Icon.SignalFlow.AlignVerticalCenter"))

				+ SSegmentedControl<ESignalFlowVerticalJustification>::Slot(ESignalFlowVerticalJustification::Right)
				.ToolTip(LOCTEXT("AudioDashboard_SignalFlow_VerticalJustification_Right_Tooltip", "Position nodes towards the right."))
				.Icon(FSlateStyle::Get().GetBrush("AudioInsights.Icon.SignalFlow.AlignVerticalRight"))
			]
		];
	}

	TSharedRef<SWidget> FSignalFlowDashboardViewFactory::OnGetSettingsMenuContent()
	{
		if (!CommandList.IsValid())
		{
			return SNullWidget::NullWidget;
		}

		FMenuBuilder MenuBuilder(false /*bShouldCloseWindowAfterMenuSelection*/, CommandList);

		const FSignalFlowEditorCommands& Commands = FSignalFlowEditorCommands::Get();

		MenuBuilder.BeginSection("SignalFlowSettingActions", LOCTEXT("AudioDashboard_SignalFlow_Settings_HeaderText", "Settings"));
		{
			CreateAmpDisplayModeToggle(MenuBuilder);
			MenuBuilder.AddMenuEntry(Commands.GetToggleAnimateWiresCommand());

			MenuBuilder.AddMenuEntry(Commands.GetToggleHorizontalViewCommand());
			MenuBuilder.AddMenuEntry(Commands.GetPauseOnSelectCommand());
			MenuBuilder.AddSubMenu
			(
				LOCTEXT("AudioDashboard_SignalFlow_Settings_HorizontalJustification", "Horizontal Graph Justification"),
				LOCTEXT("AudioDashboard_SignalFlow_Settings_HorizontalJustificationTooltip", "Choose where nodes are aligned when viewing the signal flow graph in horizontal mode."),
				FNewMenuDelegate::CreateRaw(this, &FSignalFlowDashboardViewFactory::BuildHorizontalJustificationMenuContent)
			);
			MenuBuilder.AddSubMenu
			(
				LOCTEXT("AudioDashboard_SignalFlow_Settings_VerticalJustification", "Vertical Graph Justification"),
				LOCTEXT("AudioDashboard_SignalFlow_Settings_VerticalJustificationTooltip", "Choose where nodes are aligned when viewing the signal flow graph in vertical mode."),
				FNewMenuDelegate::CreateRaw(this, &FSignalFlowDashboardViewFactory::BuildVerticalJustificationMenuContent)
			);

			MenuBuilder.AddMenuEntry(Commands.GetShowNodeDetailsCommand());
			MenuBuilder.AddSubMenu
			(
				LOCTEXT("AudioDashboard_SignalFlow_Settings_NodeDetailFilters", "Node Detail Filters"),
				LOCTEXT("AudioDashboard_SignalFlow_Settings_NodeDetailFiltersTooltip", "Choose which parameters are visible on the Signal Flow graph"),
				FNewMenuDelegate::CreateRaw(this, &FSignalFlowDashboardViewFactory::BuildNodeDetailFiltersMenuContent)
			);
		}

		MenuBuilder.EndSection();

		return MenuBuilder.MakeWidget();
	}

	void FSignalFlowDashboardViewFactory::BuildHorizontalJustificationMenuContent(FMenuBuilder& OutMenuBuilder)
	{
		const FSignalFlowEditorCommands& Commands = FSignalFlowEditorCommands::Get();

		OutMenuBuilder.AddMenuEntry(Commands.GetJustifyBottomCommand());
		OutMenuBuilder.AddMenuEntry(Commands.GetJustifyHorizontalCenterCommand());
		OutMenuBuilder.AddMenuEntry(Commands.GetJustifyTopCommand());
	}

	void FSignalFlowDashboardViewFactory::BuildVerticalJustificationMenuContent(FMenuBuilder& OutMenuBuilder)
	{
		const FSignalFlowEditorCommands& Commands = FSignalFlowEditorCommands::Get();

		OutMenuBuilder.AddMenuEntry(Commands.GetJustifyLeftCommand());
		OutMenuBuilder.AddMenuEntry(Commands.GetJustifyVerticalCenterCommand());
		OutMenuBuilder.AddMenuEntry(Commands.GetJustifyRightCommand());
	}

	void FSignalFlowDashboardViewFactory::BuildNodeDetailFiltersMenuContent(FMenuBuilder& OutMenuBuilder)
	{
		using namespace FSignalFlowDashboardViewFactoryPrivate;

		const FSignalFlowEditorCommands& Commands = FSignalFlowEditorCommands::Get();

		OutMenuBuilder.AddMenuEntry
		(
			LOCTEXT("AudioDashboard_SignalFlow_Settings_ToggleAllNodeDetails", "Show all"),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction
			(
				FExecuteAction::CreateSP(this, &FSignalFlowDashboardViewFactory::ToggleEnableAllNodeDetailFilters),
				FCanExecuteAction::CreateLambda([]() { return true; }),
				FGetActionCheckState::CreateLambda([this]() { return NodeDetailFilters.GetShowAllNodeDetailFiltersCheckboxState(); })
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);

		const uint8 NumFilters = static_cast<uint8>(ESignalFlowNodeDetailParam::MAX);

		for (uint8 FilterID = 0u; FilterID < NumFilters; ++FilterID)
		{
			const ESignalFlowNodeDetailParam ParamType = static_cast<ESignalFlowNodeDetailParam>(FilterID);

			OutMenuBuilder.AddMenuEntry
			(
				GetParamFilterName(ParamType),
				FText::GetEmpty(),
				FSlateIcon(),
				FUIAction
				(
					FExecuteAction::CreateLambda([this, ParamType]()
					{
						const bool bParamIsVisible = NodeDetailFilters.GetParameterIsVisible(ParamType);
						NodeDetailFilters.SetParameterVisibility(ParamType, !bParamIsVisible);

#if WITH_EDITOR
						FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR	
					}),
					FCanExecuteAction::CreateLambda([]() { return true; }),
					FGetActionCheckState::CreateLambda([this, ParamType]()
					{
						return NodeDetailFilters.GetParameterIsVisible(ParamType) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
				),
				NAME_None,
				EUserInterfaceActionType::ToggleButton
			);
		}
	}

	void FSignalFlowDashboardViewFactory::CreateAmpDisplayModeToggle(FMenuBuilder& OutMenuBuilder)
	{
		OutMenuBuilder.AddMenuEntry(
			FUIAction(FExecuteAction::CreateLambda([this]()
			{
				bDisplayAmpPeakInDb = !bDisplayAmpPeakInDb;
#if WITH_EDITOR
				FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR
			})),

			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.Margin(FMargin(0.0, 4.0, 5.0, 0.0))
				.Text(LOCTEXT("AudioDashboard_SignalFlow_Settings_AmpPeakDisplayMode_Text", "Amp (Peak) Display Mode"))
			]

			+ SHorizontalBox::Slot()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			.AutoWidth()
			[
				SNew(SSegmentedControl<bool>)
				.OnValueChanged_Lambda([this](bool bInValue)
				{
					bDisplayAmpPeakInDb = bInValue;
#if WITH_EDITOR
					FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR
				})
				.Value_Lambda([this]
				{
					return bDisplayAmpPeakInDb;
				})
					
				// Decibels mode
				+ SSegmentedControl<bool>::Slot(true)
				.Text(LOCTEXT("AudioDashboard_SignalFlow_Settings_AmpDisplayMode_dB_Text", "dB"))
				.ToolTip(LOCTEXT("AudioDashboard_SignalFlow_Settings_AmpDisplayMode_dB_ToolTipText", "Displays amplitude values in decibels."))
				
				// Linear mode
				+ SSegmentedControl<bool>::Slot(false)
				.Text(LOCTEXT("AudioDashboard_SignalFlow_Settings_AmpDisplayMode_Linear_Text", "Lin"))
				.ToolTip(LOCTEXT("AudioDashboard_SignalFlow_Settings_AmpDisplayMode_Linear_TooltipText", "Displays amplitude values in linear scale."))
			],
			NAME_None /*InExtensionHook*/,
			LOCTEXT("AudioDashboard_SignalFlow_Settings_AmpPeakDisplayMode_ToolTipText", "Switches the amplitude display mode between decibels or linear scale."),
			EUserInterfaceActionType::CollapsedButton
		);
	}

	FReply FSignalFlowDashboardViewFactory::ScrollGraphViewToSelectedNode(const bool bResetZoom)
	{
		if (GraphWidgetContents.IsValid())
		{
			const TSharedPtr<FSignalFlowDashboardEntry> FocusedEntry = SelectedItem.IsValid() ? SelectedItem : GetFilteredAudioDeviceEntry();
			if (FocusedEntry.IsValid())
			{
				const TSharedPtr<SSignalFlowGraphNode> FocusedNodeWidget = GraphWidgetContents->FindNodeWidget(FocusedEntry->GetSignalFlowEntryKey());
				if (FocusedNodeWidget.IsValid())
				{
					if (bResetZoom)
					{
						GraphWidgetContents->ResetZoom();
					}
					else
					{
						if (GraphHorizontalScrollBox.IsValid())
						{
							GraphHorizontalScrollBox->ScrollDescendantIntoView(FocusedNodeWidget, true, EDescendantScrollDestination::Center);
						}

						if (GraphVerticalScrollBox.IsValid())
						{
							GraphVerticalScrollBox->ScrollDescendantIntoView(FocusedNodeWidget, true, EDescendantScrollDestination::Center);
						}
					}

					return FReply::Handled();
				}
			}
		}

		return FReply::Unhandled();
	}

	void FSignalFlowDashboardViewFactory::ToggleGraphOrientation()
	{
		if (GraphWidgetContents.IsValid())
		{
			GraphWidgetContents->ToggleOrientation();
		}

#if WITH_EDITOR
		FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR	

		OnRequestGraphRefresh();
	}

	void FSignalFlowDashboardViewFactory::ToggleShowNodeDetails()
	{
		bShowNodeDetails = !bShowNodeDetails;
		OnRequestGraphRefresh();

#if WITH_EDITOR
		FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR	
	}

	void FSignalFlowDashboardViewFactory::TogglePauseGraphEnabled()
	{
		bPauseGraphOnSelect = !bPauseGraphOnSelect;

#if WITH_EDITOR
		FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR	
	}

	void FSignalFlowDashboardViewFactory::ToggleEnableAllNodeDetailFilters()
	{
		NodeDetailFilters.ToggleEnableAllNodeDetailFilters();

#if WITH_EDITOR
		FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR	
	}

	void FSignalFlowDashboardViewFactory::ToggleAnimateWires()
	{
		bAnimateWires = !bAnimateWires;

#if WITH_EDITOR
		FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR	
	}

	bool FSignalFlowDashboardViewFactory::CanPauseTimestamp() const
	{
		if (!bPauseGraphOnSelect)
		{
			return false;
		}

		FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();

#if !WITH_EDITOR
		const TSharedPtr<const FAudioInsightsComponent> AudioInsightsComponent = AudioInsightsModule.GetAudioInsightsComponent();
		if (AudioInsightsComponent.IsValid() && !AudioInsightsComponent->GetIsLiveSession())
		{
			// Don't update the caching and processing status if the cache isn't limited (i.e. loading in a .urace file)
			return false;
		}
#endif // !WITH_EDITOR

		return AudioInsightsModule.GetTimingViewExtender().GetMessageCacheAndProcessingStatus() == ECacheAndProcess::Latest;
	}

	bool FSignalFlowDashboardViewFactory::IsTimestampPaused() const
	{
		FAudioInsightsTimingViewExtender& TimingViewExtender = FAudioInsightsModule::GetChecked().GetTimingViewExtender();
		return TimingViewExtender.GetMessageCacheAndProcessingStatus() != ECacheAndProcess::Latest;
	}

	void FSignalFlowDashboardViewFactory::ResetPauseTimestamp()
	{
		FAudioInsightsTimingViewExtender& TimingViewExtender = FAudioInsightsModule::GetChecked().GetTimingViewExtender();
		if (TimingViewExtender.GetMessageCacheAndProcessingStatus() == ECacheAndProcess::Latest)
		{
			return;
		}

		TimingViewExtender.ResumeTimeMarker();
	}

	void FSignalFlowDashboardViewFactory::SetHorizontalJustification(const ESignalFlowHorizontalJustification Justification)
	{
		HorizontalGraphJustification = Justification;

#if WITH_EDITOR
		FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR

		OnRequestGraphRefresh();
	}

	void FSignalFlowDashboardViewFactory::SetVerticalJustification(const ESignalFlowVerticalJustification Justification)
	{
		VerticalGraphJustification = Justification;

#if WITH_EDITOR
		FSignalFlowSettings::OnRequestWriteSettings.Broadcast();
#endif // WITH_EDITOR

		OnRequestGraphRefresh();
	}

	TSharedPtr<FSignalFlowDashboardEntry> FSignalFlowDashboardViewFactory::GetFilteredAudioDeviceEntry() const
	{
		const TSharedPtr<const FSignalFlowTraceProvider> Provider = FindProvider<const FSignalFlowTraceProvider>();
		if (!Provider.IsValid())
		{
			return nullptr;
		}

		const FSignalFlowTraceProvider::FDeviceData* DeviceData = Provider->FindFilteredDeviceData();
		if (DeviceData == nullptr || DeviceData->IsEmpty())
		{
			return nullptr;
		}

		const ::Audio::FDeviceId DeviceID = Provider->GetFilteredAudioDeviceID();
		const TSharedPtr<FSignalFlowDashboardEntry>* DeviceEntry = DeviceData->Find({ DeviceID, ESignalFlowEntryType::AudioDevice, DeviceID });

		if (DeviceEntry == nullptr || !DeviceEntry->IsValid())
		{
			return nullptr;
		}

		return *DeviceEntry;
	}

	TSharedRef<SWidget> FSignalFlowDashboardViewFactory::CreateSelectionPanel()
	{
		using namespace FSignalFlowDashboardViewFactoryPrivate;

		ActiveSourcesListView = CreateSelectableList(LOCTEXT("AudioDashboard_SignalFlow_ActiveSourcesTitle", "Active Sources"), ActiveSources);
		ActiveBusesListView = CreateSelectableList(LOCTEXT("AudioDashboard_SignalFlow_ActiveBusesTitle", "Active Buses"), ActiveBuses);
		ActiveSubmixesListView = CreateSelectableList(LOCTEXT("AudioDashboard_SignalFlow_ActiveSubmixesTitle", "Active Submixes"), ActiveSubmixes);

		return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.MaxHeight(FSlateStyle::Get().GetSearchBoxMaxHeight())
		.Padding(0.0f, 4.0f, 0.0f, 6.0f)
		[
			SNew(SSearchBox)
			.SelectAllTextWhenFocused(true)
			.HintText(LOCTEXT("AudioDashboard_SignalFlow_SearchBoxHintText", "Search"))
			.MinDesiredWidth(200.0f)
			.OnTextChanged(this, &FSignalFlowDashboardViewFactory::SetSearchBoxFilterText)
		]

		+ SVerticalBox::Slot()
		.FillHeight(SourcesListHeightProp)
		[
			ActiveSourcesListView.ToSharedRef()
		]
			
		+ SVerticalBox::Slot()
		.FillHeight(BusListHeightProp)
		[
			ActiveBusesListView.ToSharedRef()
		]
		
		+ SVerticalBox::Slot()
		.FillHeight(SubmixesListHeightProp)
		[
			ActiveSubmixesListView.ToSharedRef()
		];
	}

	TSharedRef<SWidget> FSignalFlowDashboardViewFactory::CreateGraphSection()
	{
		using namespace FSignalFlowDashboardViewFactoryPrivate;

		TSharedRef<SOverlay> GraphWidget = SNew(SOverlay)

		+ SOverlay::Slot()
		[
			SAssignNew(GraphVerticalScrollBox, SScrollBox)
			.Orientation(EOrientation::Orient_Vertical)
			.ScrollBarAlwaysVisible(true)

			+ SScrollBox::Slot()
			.FillSize(1.0f)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				SAssignNew(GraphHorizontalScrollBox, SScrollBox)
				.Orientation(EOrientation::Orient_Horizontal)
				.ScrollBarAlwaysVisible(true)

				+ SScrollBox::Slot()
				.FillSize(1.0f)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					SNew(SOverlay)

					// Graph background
					+ SOverlay::Slot()
					[
						SNew(SColorBlock)
						.Color(FStyleColors::Background.GetSpecifiedColor())
					]

					// Graph
					+ SOverlay::Slot()
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SAssignNew(GraphWidgetContents, SSignalFlowGraph)
						.ListSource(&FilteredGraphNodes)
						.NodeDetailFilterSettings(&NodeDetailFilters)
						.SelectedItem_Lambda([this]()
						{
							return SelectedItem;
						})
						.ActiveAudioDeviceEntry_Lambda([this]()
						{
							return GetFilteredAudioDeviceEntry();
						})
						.OnNodeSelected_Lambda([this](TSharedPtr<FSignalFlowDashboardEntry> SelectedNodeEntry)
						{
							if (SelectedNodeEntry.IsValid())
							{
								switch (SelectedNodeEntry->EntryType)
								{
									case ESignalFlowEntryType::SoundSource:
										if (ActiveSourcesListView.IsValid())
										{
											ActiveSourcesListView->SetSelection(SelectedNodeEntry);
										}
										break;

									case ESignalFlowEntryType::AudioBus:
										if (ActiveBusesListView.IsValid())
										{
											ActiveBusesListView->SetSelection(SelectedNodeEntry);
										}
										break;

									case ESignalFlowEntryType::Submix:
										if (ActiveSubmixesListView.IsValid())
										{
											ActiveSubmixesListView->SetSelection(SelectedNodeEntry);
										}
										break;

									default:
										if (ActiveSourcesListView.IsValid())
										{
											ActiveSourcesListView->ClearSelection();
										}
										
										if (ActiveBusesListView.IsValid())
										{
											ActiveBusesListView->ClearSelection();
										}
										
										if (ActiveSubmixesListView.IsValid())
										{
											ActiveSubmixesListView->ClearSelection();
										}
										break;
								}
							}

							OnSelectionChanged(SelectedNodeEntry, ESelectInfo::OnMouseClick);
						})
						.ShowNodeDetails_Lambda([this]()
						{
							return bShowNodeDetails;
						})
						.DisplayAmpPeakInDb_Lambda([this]()
						{
							return bDisplayAmpPeakInDb;
						})
						.AnimateWires_Lambda([this]()
						{
							return bAnimateWires;
						})
					]
				]
			]
		]
		
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(24.0f)
		[
			SNew(SBorder)
			.BorderImage(&GetRoundedBoxBrush())
			.BorderBackgroundColor(FStyleColors::AccentRed.GetSpecifiedColor())
			.Visibility_Lambda([this]() { return IsTimestampPaused() ? EVisibility::Visible : EVisibility::Collapsed; })
			.Padding(8.0f)
			.Content()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("AudioDashboard_SignalFlow_GraphPausedWarning", "Processing is paused! Press Esc to resume."))
				.Font(FCoreStyle::Get().GetFontStyle("BoldFont"))
				.ColorAndOpacity(FStyleColors::White.GetSpecifiedColor())
			]
		];

		if (GraphWidgetContents.IsValid())
		{
			GraphWidgetContents->SetHorizontalScrollBox(GraphHorizontalScrollBox);
			GraphWidgetContents->SetVerticalScrollBox(GraphVerticalScrollBox);
		}

		return GraphWidget;
	}

	TSharedRef<SListView<TSharedPtr<FSignalFlowDashboardEntry>>> FSignalFlowDashboardViewFactory::CreateSelectableList(const FText& HeadingText, const TArray<TSharedPtr<FSignalFlowDashboardEntry>>& ListSource)
	{
		TSharedRef<SHeaderRow> HeaderRowWidget = SNew(SHeaderRow)
												 .CanSelectGeneratedColumn(false);

		static const FLazyName HeadingColumnID("Heading");
		const SHeaderRow::FColumn::FArguments NameColumnArgs = SHeaderRow::Column(HeadingColumnID)
			.DefaultLabel(HeadingText)
			.HAlignCell(HAlign_Left)
			.FillWidth(1.0f)
			.HeaderContentPadding(FMargin(4.0f, 4.0f))
			.HeaderContent()
			[
				SNew(STextBlock)
				.Text(HeadingText)
				.Font(FCoreStyle::Get().GetFontStyle("BoldFont"))
			];

		HeaderRowWidget->AddColumn(NameColumnArgs);

		return SNew(SListView<TSharedPtr<FSignalFlowDashboardEntry>>)
			.ListItemsSource(&ListSource)
			.SelectionMode(ESelectionMode::SingleToggle)
			.OnGenerateRow_Lambda([this](TSharedPtr<FSignalFlowDashboardEntry> Item, const TSharedRef<STableViewBase>& OwnerTable)
			{
				return SNew(SRowWidget, OwnerTable, Item)
					   .Style(GetRowStyle());
			})
			.OnSelectionChanged(this, &FSignalFlowDashboardViewFactory::OnSelectionChanged)
#if WITH_EDITOR
			.OnContextMenuOpening(this, &FSignalFlowDashboardViewFactory::OnConstructContextMenu)
#endif // WITH_EDITOR
			.HeaderRow
			(
				HeaderRowWidget
			);
	}

	void FSignalFlowDashboardViewFactory::SetSearchBoxFilterText(const FText& NewText)
	{
		SearchBoxFilterText = NewText;
		UpdateFilterReason = EProcessReason::FilterUpdated;
	}

	void FSignalFlowDashboardViewFactory::OnSelectionChanged(TSharedPtr<FSignalFlowDashboardEntry> InSelectedItem, ESelectInfo::Type SelectInfo)
	{
		if (SelectInfo == ESelectInfo::Direct)
		{
			return;
		}

		SetNewSelection(InSelectedItem);
	}

	void FSignalFlowDashboardViewFactory::SetNewSelection(const TSharedPtr<FSignalFlowDashboardEntry>& InSelectedItem)
	{
		if (!ActiveSourcesListView.IsValid() || !ActiveBusesListView.IsValid() || !ActiveSubmixesListView.IsValid())
		{
#if WITH_EDITOR
			AssetContextMenuHelper.ResetAssetEntry();
#endif // WITH_EDITOR
			SelectedItem.Reset();
			return;
		}

		FilteredEntries.Reset();

		if (InSelectedItem.IsValid())
		{
			switch (InSelectedItem->EntryType)
			{
				case ESignalFlowEntryType::SoundSource:
				{
					ActiveBusesListView->ClearSelection();
					ActiveSubmixesListView->ClearSelection();
					break;
				}
				case ESignalFlowEntryType::AudioBus:
				{
					ActiveSourcesListView->ClearSelection();
					ActiveSubmixesListView->ClearSelection();
					break;
				}
				case ESignalFlowEntryType::Submix:
				{
					ActiveSourcesListView->ClearSelection();
					ActiveBusesListView->ClearSelection();
					break;
				}
			}

			SelectedItem = InSelectedItem;
			if (SelectedItem.IsValid())
			{
#if WITH_EDITOR
				AssetContextMenuHelper.SetAssetEntry(SelectedItem);
#endif // WITH_EDITOR

				if (CanPauseTimestamp())
				{
					FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();
					const double PauseTime = AudioInsightsModule.GetCacheManager().GetCacheEndTimeStamp();
					AudioInsightsModule.GetTimingViewExtender().PauseTimeMarker(PauseTime, ESystemControllingTimeMarker::SignalFlow);
				}
			}
		}
		else
		{
#if WITH_EDITOR
			AssetContextMenuHelper.ResetAssetEntry();
#endif // WITH_EDITOR

			SelectedItem.Reset();
			ActiveSourcesListView->ClearSelection();
			ActiveBusesListView->ClearSelection();
			ActiveSubmixesListView->ClearSelection();
		}

		OnRequestGraphRefresh();

		if (SelectedItem.IsValid())
		{
			bAutoFocusAfterGraphRefresh = true;
		}
	}

	void FSignalFlowDashboardViewFactory::ProcessEntries(EProcessReason Reason)
	{
		const TSharedPtr<const FSignalFlowTraceProvider> Provider = FindProvider<const FSignalFlowTraceProvider>();
		if (!Provider.IsValid())
		{
			return;
		}

		if (const FSignalFlowTraceProvider::FDeviceData* DeviceData = Provider->FindFilteredDeviceData())
		{
			BuildSelectionMenus(*DeviceData, Reason);
		}
	}

	void FSignalFlowDashboardViewFactory::BuildSelectionMenus(const TSortedMap<FSignalFlowEntryKey, TSharedPtr<FSignalFlowDashboardEntry>>& DeviceData, const EProcessReason Reason)
	{
		ActiveSources.Reset();
		ActiveBuses.Reset();
		ActiveSubmixes.Reset();

		const FString FilterString = SearchBoxFilterText.ToString();

		// Build the left-hand menus of selectable nodes from this device's data
		for (const auto& [Key, Entry] : DeviceData)
		{
			if (!Entry.IsValid())
			{
				continue;
			}

			if (!SearchBoxFilterText.IsEmpty() && !Entry->GetDisplayName().ToString().Contains(FilterString))
			{
				continue;
			}

			switch (Entry->EntryType)
			{
				case ESignalFlowEntryType::SoundSource:
					ActiveSources.Add(Entry);
					break;
				case ESignalFlowEntryType::AudioBus:
					ActiveBuses.Add(Entry);
					break;
				case ESignalFlowEntryType::Submix:
					ActiveSubmixes.Add(Entry);
					break;
				default:
					break;
			}
		}
	}

	void FSignalFlowDashboardViewFactory::RefreshFilteredEntriesListView()
	{
		if (ActiveSourcesListView.IsValid())
		{
			ActiveSourcesListView->RequestListRefresh();
		}

		if (ActiveBusesListView.IsValid())
		{
			ActiveBusesListView->RequestListRefresh();
		}

		if (ActiveSubmixesListView.IsValid())
		{
			ActiveSubmixesListView->RequestListRefresh();
		}

		if (GraphWidgetContents.IsValid() && bGraphRequiresRefresh)
		{
			GraphWidgetContents->RefreshGraph();
			bGraphRequiresRefresh = false;

			if (bAutoFocusAfterGraphRefresh)
			{
				ScrollGraphViewToSelectedNode(false /*bResetZoom*/);
				bAutoFocusAfterGraphRefresh = false;
			}
		}
	}

	void FSignalFlowDashboardViewFactory::OnRequestGraphRefresh()
	{
		const TSharedPtr<const FSignalFlowTraceProvider> Provider = FindProvider<const FSignalFlowTraceProvider>();

		if (!Provider.IsValid())
		{
			return;
		}

		if (SelectedItem.IsValid())
		{
			CreateFilteredNodeGraph(*Provider, SelectedItem);
		}
		else
		{
			AddAllNodesToGraph();
		}
	}

	void FSignalFlowDashboardViewFactory::CreateFilteredNodeGraph(const FSignalFlowTraceProvider& Provider, TSharedPtr<FSignalFlowDashboardEntry> FilterFromEntry)
	{
		if (!FilterFromEntry.IsValid())
		{
			return;
		}

		const FSignalFlowTraceProvider::FDeviceData* DeviceData = Provider.FindFilteredDeviceData();
		if (DeviceData == nullptr)
		{
			return;
		}

		bGraphRequiresRefresh = true;

		TSet<FSignalFlowEntryKey> ExistingEntries;
		ExistingEntries.Reserve(FilteredEntries.Num());
		for (const auto& [EntryKey, Entry] : FilteredEntries)
		{
			ExistingEntries.Add(EntryKey);
		}

		AddFilteredInputsRecursive(*DeviceData, FilterFromEntry, nullptr, 0, ExistingEntries);
		AddFilteredOutputs(*DeviceData, FilterFromEntry, 1, ExistingEntries);
		CleanUpFilteredEntries(ExistingEntries);

		// Gather stats (such as root entry and tree depth structure)
		TOptional<FSignalFlowEntryKey> RootEntryKey;
		TArray<TreeDepthPair> SortedTreeDepths;
		CalculateFilteredGraphDepthStructure(RootEntryKey, SortedTreeDepths);

		if (!RootEntryKey.IsSet())
		{
			return;
		}

		const TSharedPtr<ISignalFlowNode>* RootNode = FilteredEntries.Find(RootEntryKey.GetValue());

		if (RootNode && RootNode->IsValid())
		{
			// Grab a handle to the shared ptr directly - the structure of the FilteredEntries map may change inside CreateDummyInputs
			// so a raw ptr handle may point to a different entry (or garbage) afterwards
			TSharedPtr<ISignalFlowNode> RootNodeSharedPtr = *RootNode;

			// Create dummy nodes in places where a connection between two nodes spans multiple rows.
			// This helps when trying to maintain good X-positioning and ordering
			CreateDummyInputs(SortedTreeDepths);

			// Now start at the root node and iterate upwards via inputs to assign an order to each node
			// This helps keep related nodes together
			int32 NodeProcessingOrder = 0;
			AssignNodeOrderRecursive(RootNodeSharedPtr, 0, NodeProcessingOrder);

			// Run through again and find any nodes that did not get an order assigned
			// This can happen if a node is not the root node but has no outputs
			FixUnassignedNodeOrders();

			// Generate the final node array that will be passed on to the SSignalFlowGraph widget
			FilteredEntries.GenerateValueArray(FilteredGraphNodes);

			// Sort the new array to be in tree depth/node connection order
			SortNodeOrder();

			// Assign X positions based off the new order
			// X positions given in units of 1.0 that will be scaled up by SSignalFlowGraph later
			CalcXPositions();
		}
	}

	void FSignalFlowDashboardViewFactory::AddAllNodesToGraph()
	{
		const TSharedPtr<const FSignalFlowTraceProvider> Provider = FindProvider<const FSignalFlowTraceProvider>();
		if (!Provider.IsValid())
		{
			return;
		}

		const TSharedPtr<FSignalFlowDashboardEntry> DeviceEntry = GetFilteredAudioDeviceEntry();
		if (DeviceEntry.IsValid())
		{
			CreateFilteredNodeGraph(*Provider, DeviceEntry);
		}
	}

	void FSignalFlowDashboardViewFactory::AddFilteredInputsRecursive(const TSortedMap<FSignalFlowEntryKey, TSharedPtr<FSignalFlowDashboardEntry>>& DeviceData, TSharedPtr<FSignalFlowDashboardEntry> Entry, TSharedPtr<FSignalFlowDashboardEntry> ChildEntry, int32 TreeDepth, TSet<FSignalFlowEntryKey>& OutExistingEntryKeys)
	{
		if (!Entry.IsValid())
		{
			return;
		}

		TSharedPtr<ISignalFlowNode> EntryNode = nullptr;

		const FSignalFlowEntryKey EntryKey = Entry->GetSignalFlowEntryKey();
		TSharedPtr<ISignalFlowNode>* FoundNode = FilteredEntries.Find(EntryKey);
		if (FoundNode && FoundNode->IsValid())
		{
			if (OutExistingEntryKeys.Contains(EntryKey))
			{
				// First time we have tried to recreate this node but it was here already
				// Remove from tracking container and make a note of the new tree depth
				OutExistingEntryKeys.Remove(EntryKey);
				(*FoundNode)->GetTreeDepth().TreeDepth = TreeDepth;
			}
			else
			{
				// We have created and assigned assigned this node a tree depth - move it higher in the tree
				const ESignalFlowEntryType EntryType = EntryKey.EntryType;
				const bool bCanBeLayered = EntryType == ESignalFlowEntryType::AudioBus || EntryType == ESignalFlowEntryType::Submix;

				TreeDepthPair& NodeTreeDepth = (*FoundNode)->GetTreeDepth();

				if (bCanBeLayered && NodeTreeDepth.TreeDepth >= TreeDepth)
				{
					NodeTreeDepth.TreeDepth = TreeDepth - 1;
				}
			}

			EntryNode = *FoundNode;
		}
		else
		{
			ensure(!OutExistingEntryKeys.Contains(EntryKey));

			EntryNode = MakeShared<FSignalFlowEntryNode>(Entry, TreeDepth, Entry->EntryType, Entry->Timestamp);

			FilteredEntries.Add(Entry->GetSignalFlowEntryKey(), EntryNode);
		}

		if (EntryNode.IsValid() && ChildEntry.IsValid())
		{
			EntryNode->FilteredOutputs.AddUnique(ChildEntry->GetSignalFlowEntryKey());
		}

		for (const FSignalFlowEntryKey& InputKey : Entry->Inputs)
		{
			const TSharedPtr<FSignalFlowDashboardEntry>* InputEntry = DeviceData.Find(InputKey);

			if (InputEntry && InputEntry->IsValid())
			{
				if (EntryNode.IsValid())
				{
					EntryNode->FilteredInputs.AddUnique((*InputEntry)->GetSignalFlowEntryKey());
				}

				bool bResetTreeDepth = (*InputEntry)->EntryType != Entry->EntryType;
				AddFilteredInputsRecursive(DeviceData, *InputEntry, Entry, bResetTreeDepth ? 0 : TreeDepth - 1, OutExistingEntryKeys);
			}
		}
	}

	void FSignalFlowDashboardViewFactory::AddFilteredOutputs(const TSortedMap<FSignalFlowEntryKey, TSharedPtr<FSignalFlowDashboardEntry>>& DeviceData, TSharedPtr<FSignalFlowDashboardEntry> Entry, int32 TreeDepth, TSet<FSignalFlowEntryKey>& OutExistingEntryKeys)
	{
		for (const auto& [OutputKey, SendInfo] : Entry->Outputs)
		{
			const TSharedPtr<FSignalFlowDashboardEntry>* OutputEntry = DeviceData.Find(OutputKey);
			if (OutputEntry && OutputEntry->IsValid())
			{
				AddFilteredOutputsRecursive(DeviceData, *OutputEntry, Entry, TreeDepth, OutExistingEntryKeys);

				TSharedPtr<ISignalFlowNode>* EntryNode = FilteredEntries.Find(Entry->GetSignalFlowEntryKey());
				TSharedPtr<ISignalFlowNode>* OutputNode = FilteredEntries.Find(OutputKey);
				if (EntryNode && OutputNode && EntryNode->IsValid() && OutputNode->IsValid())
				{
					(*EntryNode)->FilteredOutputs.AddUnique(OutputKey);
				}
			}
		}
	}

	void FSignalFlowDashboardViewFactory::AddFilteredOutputsRecursive(const TSortedMap<FSignalFlowEntryKey, TSharedPtr<FSignalFlowDashboardEntry>>& DeviceData, TSharedPtr<FSignalFlowDashboardEntry> Entry, TSharedPtr<FSignalFlowDashboardEntry> ParentEntry, int32 TreeDepth, TSet<FSignalFlowEntryKey>& OutExistingEntryKeys)
	{
		if (!Entry.IsValid())
		{
			return;
		}

		const FSignalFlowEntryKey& EntryKey = Entry->GetSignalFlowEntryKey();

		TSharedPtr<ISignalFlowNode> Node = nullptr;
		TSharedPtr<ISignalFlowNode>* FoundNode = FilteredEntries.Find(EntryKey);

		if (FoundNode && FoundNode->IsValid())
		{
			if (OutExistingEntryKeys.Contains(EntryKey))
			{
				// First time we have tried to recreate this node but it was here already
				// Remove from tracking container and make a note of the new tree depth
				OutExistingEntryKeys.Remove(EntryKey);
				(*FoundNode)->GetTreeDepth().TreeDepth = TreeDepth;
			}
			else
			{
				// We have created and assigned assigned this node a tree depth - move it lower in the tree
				TreeDepthPair& NodeTreeDepth = (*FoundNode)->GetTreeDepth();
				if (NodeTreeDepth.TreeDepth <= TreeDepth)
				{
					NodeTreeDepth.TreeDepth = TreeDepth + 1;
				}
			}

			Node = (*FoundNode);
		}
		else
		{
			ensure(!OutExistingEntryKeys.Contains(EntryKey));

			Node = MakeShared<FSignalFlowEntryNode>(Entry, TreeDepth, Entry->EntryType, Entry->Timestamp);

			FilteredEntries.Add(EntryKey, Node);
		}

		if (Node.IsValid() && ParentEntry.IsValid())
		{
			Node->FilteredInputs.AddUnique(ParentEntry->GetSignalFlowEntryKey());
		}

		for (const auto& [OutputKey, SendInfo] : Entry->Outputs)
		{
			const TSharedPtr<FSignalFlowDashboardEntry>* OutputEntry = DeviceData.Find(OutputKey);
			if (OutputEntry && OutputEntry->IsValid())
			{
				if (Node.IsValid())
				{
					Node->FilteredOutputs.AddUnique(OutputKey);
				}

				bool bResetTreeDepth = (*OutputEntry)->EntryType != Entry->EntryType;

				AddFilteredOutputsRecursive(DeviceData, *OutputEntry, Entry, bResetTreeDepth ? 0 : TreeDepth + 1, OutExistingEntryKeys);
			}
		}
	}

	void FSignalFlowDashboardViewFactory::CleanUpFilteredEntries(const TSet<FSignalFlowEntryKey>& EntriesToRemove)
	{
		if (EntriesToRemove.IsEmpty())
		{
			return;
		}

		for (const auto& [EntryKey, Entry] : FilteredEntries)
		{
			if (EntriesToRemove.Contains(EntryKey))
			{
				continue;
			}

			Entry->FilteredInputs.RemoveAll([&EntriesToRemove](const FSignalFlowEntryKey& Input) { return EntriesToRemove.Contains(Input); });
			Entry->FilteredOutputs.RemoveAll([&EntriesToRemove](const FSignalFlowEntryKey& Output) { return EntriesToRemove.Contains(Output); });
		}

		for (const FSignalFlowEntryKey& EntryKey : EntriesToRemove)
		{
			FilteredEntries.Remove(EntryKey);
		}
	}

	void FSignalFlowDashboardViewFactory::CalculateFilteredGraphDepthStructure(TOptional<FSignalFlowEntryKey>& OutRootEntryKey, TArray<TreeDepthPair>& OutSortedTreeDepths) const
	{
		OutSortedTreeDepths.Reset();

		TreeDepthPair HighestTreeDepth = { ESignalFlowEntryType::InvalidLow, TNumericLimits<int32>::Lowest() };

		for (auto& [Key, Node] : FilteredEntries)
		{
			if (!Node.IsValid())
			{
				continue;
			}

			Node->ResetOrderID();

			const TreeDepthPair& NodeTreeDepth = Node->GetTreeDepth();
			if (!OutSortedTreeDepths.Contains(NodeTreeDepth))
			{
				OutSortedTreeDepths.Add(NodeTreeDepth);
			}

			if (HighestTreeDepth < NodeTreeDepth)
			{
				OutRootEntryKey = Key;
				HighestTreeDepth = NodeTreeDepth;
			}
		}

		auto SortByTreeDepth = [this](const TreeDepthPair& First, const TreeDepthPair& Second)
		{
			return First < Second;
		};

		if (!OutSortedTreeDepths.IsEmpty())
		{
			OutSortedTreeDepths.Sort(SortByTreeDepth);
		}
	}

	void FSignalFlowDashboardViewFactory::CreateDummyInputs(const TArray<TreeDepthPair>& TreeDepthStructure)
	{
		TArray<TSharedPtr<ISignalFlowNode>> Nodes;
		FilteredEntries.GenerateValueArray(Nodes);

		for (const TSharedPtr<ISignalFlowNode>& Node : Nodes)
		{
			const TreeDepthPair& CurrentTreeDepthPair = Node->GetTreeDepth();

			for (const FSignalFlowEntryKey& InputKey : Node->FilteredInputs)
			{
				const TSharedPtr<ISignalFlowNode>* FoundInput = FilteredEntries.Find(InputKey);
				if (FoundInput && FoundInput->IsValid())
				{
					ensure((*FoundInput)->IsRealNode());

					const TSharedPtr<FSignalFlowEntryNode> FoundInputSharedPtr = StaticCastSharedPtr<FSignalFlowEntryNode>(*FoundInput);
					if (!FoundInputSharedPtr.IsValid())
					{
						continue;
					}

					const TreeDepthPair& TargetTreeDepthPair = (*FoundInput)->GetTreeDepth();

					const int32 TargetTreeDepthIndex = TreeDepthStructure.IndexOfByKey(TargetTreeDepthPair);
					int32 CurrentTreeDepthIndex = TreeDepthStructure.IndexOfByKey(CurrentTreeDepthPair) - 1;

					ensure(CurrentTreeDepthIndex >= TargetTreeDepthIndex);

					const FSignalFlowEntryKey ConnectionOutputKey = Node->GetEntryKey();
					TSharedPtr<ISignalFlowNode> OutputNode = Node;

					// Add invisible "dummy connection" nodes between the input and output for every row between them
					while (CurrentTreeDepthIndex > TargetTreeDepthIndex)
					{
						OutputNode = CreateDummyConnectionNode(FoundInputSharedPtr, OutputNode, TreeDepthStructure[CurrentTreeDepthIndex], ConnectionOutputKey);

						CurrentTreeDepthIndex--;
					}
				}
			}
		}
	}

	TSharedPtr<FDummyConnectionNode> FSignalFlowDashboardViewFactory::CreateDummyConnectionNode(const TSharedPtr<FSignalFlowEntryNode>& InputNode, const TSharedPtr<ISignalFlowNode>& OutputNode, const TreeDepthPair& TreeDepthPair, const FSignalFlowEntryKey& ConnectionOutputNodeKey)
	{
		// Input nodes should only be real nodes in the graph, and should have valid entries
		// Output nodes can be real, or be dummy connections
		if (!InputNode.IsValid() || !InputNode->Entry.IsValid() || !OutputNode.IsValid())
		{
			return nullptr;
		}

		const FSignalFlowEntryKey InputKey = InputNode->GetEntryKey();
		const FSignalFlowEntryKey OutputKey = OutputNode->GetEntryKey();

		// It should be guarenteed for the OutputNode to contain the InputKey in it's filtered inputs
		if (!ensure(OutputNode->FilteredInputs.Contains(InputKey)))
		{
			return nullptr;
		}

		// Create a dummy node in between the input and output nodes
		// We can use these dummy connection nodes to help order and position real nodes in the graph and reduce connections crossing
		const FSignalFlowEntryKey DummyConnectionEntryKey = FSignalFlowEntryKey(InputKey.DeviceID, TreeDepthPair.LayerID, HashCombine(GetTypeHash(InputKey), GetTypeHash(OutputKey), TreeDepthPair.TreeDepth));
		TSharedPtr<FDummyConnectionNode> DummyConnectionNode = MakeShared<FDummyConnectionNode>(DummyConnectionEntryKey, TreeDepthPair.TreeDepth, TreeDepthPair.LayerID, InputNode->Entry->Timestamp);
		
		DummyConnectionNode->ConnectionOutputKey = ConnectionOutputNodeKey;
		DummyConnectionNode->ConnectionInputKey = InputKey;

		// Link the dummy node into the graph
		DummyConnectionNode->FilteredInputs.AddUnique(InputKey);
		DummyConnectionNode->FilteredOutputs.AddUnique(OutputKey);

		// Unlink the original nodes and point them towards the dummy
		InputNode->FilteredOutputs.Remove(OutputKey);
		InputNode->FilteredOutputs.AddUnique(DummyConnectionEntryKey);
		OutputNode->FilteredInputs[OutputNode->FilteredInputs.IndexOfByKey(InputKey)] = DummyConnectionEntryKey;

		// Add the new dummy node to the filtered entries map
		FilteredEntries.Add(DummyConnectionEntryKey, DummyConnectionNode);

		return DummyConnectionNode;
	}

	void FSignalFlowDashboardViewFactory::AssignNodeOrderRecursive(TSharedPtr<ISignalFlowNode> OutNode, const int32 Depth, int32& OutNodeProcessingOrder)
	{
		// Keep track of the order nodes were reached when iterating through tree inputs recursively
		// This helps keep nodes that are linked to the same input together in the graph
		// We sort the inputs before proceeding forward to keep a good order in the graph
		
		// Do not reprocess nodes that have already been processed
		if (OutNode->NodeOrderIsValid())
		{
			return;
		}

		OutNode->SetNodeOrderID(OutNodeProcessingOrder);
		OutNodeProcessingOrder++;

		SortNodeInputs(OutNode);

		for (const FSignalFlowEntryKey InputKey : OutNode->FilteredInputs)
		{
			const TSharedPtr<ISignalFlowNode>* FoundInput = FilteredEntries.Find(InputKey);
		
			if (FoundInput && FoundInput->IsValid())
			{
				AssignNodeOrderRecursive(*FoundInput, Depth + 1, OutNodeProcessingOrder);
			}
		}
	}

	void FSignalFlowDashboardViewFactory::SortNodeInputs(TSharedPtr<ISignalFlowNode> Node)
	{
		if (!Node.IsValid())
		{
			return;
		}

		auto SortInput = [this](const FSignalFlowEntryKey& First, const FSignalFlowEntryKey& Second)
		{
			const TSharedPtr<ISignalFlowNode>* FirstNode = FilteredEntries.Find(First);
			const TSharedPtr<ISignalFlowNode>* SecondNode = FilteredEntries.Find(Second);

			if (FirstNode && SecondNode && FirstNode->IsValid() && SecondNode->IsValid())
			{
				const TreeDepthPair FirstNodeTreeDepth = GetRealTreeDepthForNode((*FirstNode));
				const TreeDepthPair SecondNodeTreeDepth = GetRealTreeDepthForNode((*SecondNode));

				// First, sort by tree depth
				if (FirstNodeTreeDepth != SecondNodeTreeDepth)
				{
					return FirstNodeTreeDepth > SecondNodeTreeDepth;
				}

				// Next, try to order nodes by the minimum timestamp of their parent sound source/owner object nodes (if any exist)
				double FirstBranchMinTimestamp = TNumericLimits<double>::Max();
				TreeDepthPair FirstBranchMinTreeDepth = FirstNodeTreeDepth;
				GetBranchMinTimestampAndTreeDepthRecursive((*FirstNode)->FilteredInputs, FirstBranchMinTreeDepth, FirstBranchMinTimestamp);

				double SecondInputTimestamp = TNumericLimits<double>::Max();
				TreeDepthPair SecondBranchMinTreeDepth = SecondNodeTreeDepth;
				GetBranchMinTimestampAndTreeDepthRecursive((*SecondNode)->FilteredInputs, SecondBranchMinTreeDepth, SecondInputTimestamp);

				// Move branches that are not connected all the way up to the lowest tree depth to one side of the graph
				if (FirstBranchMinTreeDepth != SecondBranchMinTreeDepth)
				{
					return FirstBranchMinTreeDepth > SecondBranchMinTreeDepth;
				}

				// Sort by timestamp of the parent nodes
				if (!FMath::IsNearlyEqual(FirstBranchMinTimestamp, SecondInputTimestamp))
				{
					return FirstBranchMinTimestamp > SecondInputTimestamp;
				}

				// Try timestamp of this node
				if (NodeIsOwnerOrSound(**FirstNode) && NodeIsOwnerOrSound(**SecondNode))
				{
					if (!FMath::IsNearlyEqual((*FirstNode)->GetTimestamp(), (*SecondNode)->GetTimestamp()))
					{
						return (*FirstNode)->GetTimestamp() > (*SecondNode)->GetTimestamp();
					}
				}

				if ((*FirstNode)->GetPreviousNodeOrderID() != (*SecondNode)->GetPreviousNodeOrderID())
				{
					return (*FirstNode)->GetPreviousNodeOrderID() < (*SecondNode)->GetPreviousNodeOrderID();
				}
			}

			// Fallback on entry IDs
			return First.EntryID < Second.EntryID;
		};

		Node->FilteredInputs.Sort(SortInput);
	}

	TreeDepthPair FSignalFlowDashboardViewFactory::GetRealTreeDepthForNode(const TSharedPtr<ISignalFlowNode>& Node) const
	{
		// Either grab the tree depth for this node,
		// or if it's a dummy connection node, grab the tree depth of the original input to the dummy connection
		ensure(Node.IsValid());

		if (!Node->IsRealNode())
		{
			const TSharedPtr<FDummyConnectionNode> DummyNode = StaticCastSharedPtr<FDummyConnectionNode>(Node);
			const TSharedPtr<ISignalFlowNode>* DummyInputNode = FilteredEntries.Find(DummyNode->ConnectionInputKey);
			if (DummyInputNode && DummyInputNode->IsValid())
			{
				return (*DummyInputNode)->GetTreeDepth();
			}
		}

		return Node->GetTreeDepth();
	}

	void FSignalFlowDashboardViewFactory::GetBranchMinTimestampAndTreeDepthRecursive(const TArray<FSignalFlowEntryKey>& NodeKeys, TreeDepthPair& OutMinTreeDepth, double& OutMinTimestamp) const
	{
		for (const FSignalFlowEntryKey& NodeKey : NodeKeys)
		{
			const TSharedPtr<ISignalFlowNode>* Node = FilteredEntries.Find(NodeKey);

			if (Node && Node->IsValid())
			{
				OutMinTreeDepth = FMath::Min(OutMinTreeDepth, (*Node)->GetTreeDepth());

				// Only count entries that are transient when finding the minimum timestamp of a branch
				if (NodeIsOwnerOrSound(**Node))
				{
					OutMinTimestamp = FMath::Min((*Node)->GetTimestamp(), OutMinTimestamp);
				}
				
				GetBranchMinTimestampAndTreeDepthRecursive((*Node)->FilteredInputs, OutMinTreeDepth, OutMinTimestamp);
			}
		}
	}

	bool FSignalFlowDashboardViewFactory::NodeIsOwnerOrSound(const ISignalFlowNode& Node) const
	{
		return Node.GetEntryKey().EntryType == ESignalFlowEntryType::SoundSource || Node.GetEntryKey().EntryType == ESignalFlowEntryType::OwnerObject;
	}

	void FSignalFlowDashboardViewFactory::FixUnassignedNodeOrders()
	{
		// Run through again and find any nodes that did not get an order assigned
		// This can happen if a node is not the root node but has no outputs
		for (auto& [Key, Node] : FilteredEntries)
		{
			if (Node.IsValid() && !Node->NodeOrderIsValid())
			{
				// Force nodes with no outputs to one side of the graph
				Node->SetNodeOrderID(TNumericLimits<int32>::Lowest());
			}
		}
	}

	void FSignalFlowDashboardViewFactory::SortNodeOrder()
	{
		auto SortSignalNodes = [this](const TSharedPtr<ISignalFlowNode>& First, const TSharedPtr<ISignalFlowNode>& Second)
		{
			if (!First.IsValid() || !Second.IsValid())
			{
				return false;
			}

			// Sort by the depth in the signal node tree first
			if (First->GetTreeDepth() != Second->GetTreeDepth())
			{
				return First->GetTreeDepth() < Second->GetTreeDepth();
			}

			// Rows are sorted by the order a node was processed - this groups nodes that output to the same input together where possible
			// Inputs were sorted inside previous step FSignalFlowDashboardViewFactory::CreateFilteredNodeGraph
			if (First->GetNodeOrderID() != Second->GetNodeOrderID())
			{
				return First->GetNodeOrderID() < Second->GetNodeOrderID();
			}

			// Fallback to timestamp
			return First->GetTimestamp() > Second->GetTimestamp();
		};

		FilteredGraphNodes.Sort(SortSignalNodes);
	}

	void FSignalFlowDashboardViewFactory::CalcXPositions()
	{
		if (!GraphWidgetContents.IsValid())
		{
			return;
		}

		const EOrientation GraphOrientation = GraphWidgetContents->GetGraphOrientation();
		int32 GraphWidth = 0;

		TreeDepthPair CurrentTreeDepthPair{ ESignalFlowEntryType::InvalidMax, TNumericLimits<int32>::Max() };

		// Keep track of node indexes that we have processed
		// These are tracked as rows of indexes
		TArray<TArray<int32>> ProcessedNodeRows;
		ProcessedNodeRows.Reserve(FilteredGraphNodes.Num());

		int32 RowIndex = INDEX_NONE;

		// At this point, the nodes should be sorted from lowest to highest tree depth
		// We can iterate backwards (from audio device to source) to calc the positions
		for (int32 RevIndex = FilteredGraphNodes.Num() - 1; RevIndex >= 0; --RevIndex)
		{
			TSharedPtr<ISignalFlowNode> NextNodeToProcess = FilteredGraphNodes[RevIndex];
			if (!NextNodeToProcess.IsValid())
			{
				continue;
			}

			// If we have moved on to a new row, calculate the positions of the current structure
			if (CurrentTreeDepthPair != NextNodeToProcess->GetTreeDepth())
			{
				CalcXPositionsForRows(ProcessedNodeRows, GraphOrientation, GraphWidth);

				// Create the next row
				RowIndex = RowIndex == INDEX_NONE ? 0 : RowIndex + 1;

				TArray<int32> NextRow;
				NextRow.Reserve(FilteredGraphNodes.Num());
				ProcessedNodeRows.Add(NextRow);

				CurrentTreeDepthPair = NextNodeToProcess->GetTreeDepth();
			}

			ensure(ProcessedNodeRows.IsValidIndex(RowIndex));
			ProcessedNodeRows[RowIndex].Add(RevIndex);
		}

		// Do one final positioning process for the final row
		CalcXPositionsForRows(ProcessedNodeRows, GraphOrientation, GraphWidth);
	}

	void FSignalFlowDashboardViewFactory::CalcXPositionsForRows(const TArray<TArray<int32>>& NodeIndexRows, const EOrientation GraphOrientation, int32& OutGraphWidth)
	{
		if (NodeIndexRows.IsEmpty())
		{
			return;
		}

		const int32 RowToProcessIndex = NodeIndexRows.Num() - 1;

		const TArray<int32>& RowToProcess = NodeIndexRows[RowToProcessIndex];
		const int32 RowToProcessNumNodes = RowToProcess.Num();

		if (OutGraphWidth <= RowToProcessNumNodes)
		{
			OutGraphWidth = RowToProcessNumNodes;

			// new largest row, position the nodes with an x position of 1.0 apart
			PositionRowEquidistant(RowToProcess);

			// Propagate change down the hierarchy - moving nodes relative to their inputs
			for (int32 PreviousRowsIndex = RowToProcessIndex - 1; PreviousRowsIndex >= 0; --PreviousRowsIndex)
			{
				const TArray<int32> PrevRowOfIndexes = NodeIndexRows[PreviousRowsIndex];

				TOptional<float> PrevXPos;
				for (int32 NodeIndexInRow = 0; NodeIndexInRow < PrevRowOfIndexes.Num(); ++NodeIndexInRow)
				{
					const TSharedPtr<ISignalFlowNode>& Node = FilteredGraphNodes[PrevRowOfIndexes[NodeIndexInRow]];

					if (Node.IsValid())
					{
						CalcXPositionForNode(Node, Node->FilteredInputs, PrevXPos, GraphOrientation);
						PrevXPos = Node->XPos;
					}
				}
			}
		}
		else
		{
			// Process just this row - moving nodes relative to their outputs
			TOptional<float> PrevXPos;
			for (int32 NodeIndexInRow = 0; NodeIndexInRow < RowToProcess.Num(); ++NodeIndexInRow)
			{
				TSharedPtr<ISignalFlowNode>& Node = FilteredGraphNodes[RowToProcess[NodeIndexInRow]];
				if (Node.IsValid())
				{
					CalcXPositionForNode(Node, Node->FilteredOutputs, PrevXPos, GraphOrientation);
					PrevXPos = Node->XPos;
				}
			}
		}
	}

	void FSignalFlowDashboardViewFactory::PositionRowEquidistant(const TArray<int32>& NodeIndexRow)
	{
		// Space a row of nodes with a X distance of 1.0
		const int32 NumNodes = NodeIndexRow.Num();

		for (int32 NodeIndexInRow = 0; NodeIndexInRow < NodeIndexRow.Num(); ++NodeIndexInRow)
		{
			const TSharedPtr<ISignalFlowNode>& Node = FilteredGraphNodes[NodeIndexRow[NodeIndexInRow]];
			if (!Node.IsValid())
			{
				continue;
			}

			Node->XPos = NodeIndexInRow;
		}
	}

	void FSignalFlowDashboardViewFactory::CalcXPositionForNode(const TSharedPtr<ISignalFlowNode>& Node, const TArray<FSignalFlowEntryKey>& NodesToPositionRelativeTo, const TOptional<float>& PrevXPos, const EOrientation GraphOrientation)
	{
		switch (GraphOrientation)
		{
			case EOrientation::Orient_Horizontal:

				switch (HorizontalGraphJustification)
				{
					case ESignalFlowHorizontalJustification::Bottom:
						AlignNodeTowardsMaxX(Node, NodesToPositionRelativeTo, PrevXPos);
						break;

					case ESignalFlowHorizontalJustification::Center:
						AlignNodeTowardsCenterX(Node, NodesToPositionRelativeTo, PrevXPos);
						break;

					case ESignalFlowHorizontalJustification::Top:
						AlignNodeTowardsLowestX(Node, NodesToPositionRelativeTo, PrevXPos);
						break;
				}

				break;

			case EOrientation::Orient_Vertical:

				switch (VerticalGraphJustification)
				{
				case ESignalFlowVerticalJustification::Left:
					AlignNodeTowardsLowestX(Node, NodesToPositionRelativeTo, PrevXPos);
					break;

				case ESignalFlowVerticalJustification::Center:
					AlignNodeTowardsCenterX(Node, NodesToPositionRelativeTo, PrevXPos);
					break;

				case ESignalFlowVerticalJustification::Right:
					AlignNodeTowardsMaxX(Node, NodesToPositionRelativeTo, PrevXPos);
					break;
				}

				break;
		}
	}

	void FSignalFlowDashboardViewFactory::AlignNodeTowardsCenterX(const TSharedPtr<ISignalFlowNode>& Node, const TArray<FSignalFlowEntryKey>& NodesToPositionRelativeTo, const TOptional<float>& PrevXPos)
	{
		if (!Node.IsValid() || NodesToPositionRelativeTo.IsEmpty())
		{
			return;
		}

		float TotalXPositions = 0.0f;
		for (int32 AligningNodeIndex = 0; AligningNodeIndex < NodesToPositionRelativeTo.Num(); ++AligningNodeIndex)
		{
			TSharedPtr<ISignalFlowNode>* AliningNode = FilteredEntries.Find(NodesToPositionRelativeTo[AligningNodeIndex]);
			if (AliningNode && AliningNode->IsValid())
			{
				TotalXPositions += (*AliningNode)->XPos;
			}
		}

		const float AverageXPosition = TotalXPositions / NodesToPositionRelativeTo.Num();

		if (PrevXPos.IsSet())
		{
			Node->XPos = FMath::Max(AverageXPosition, PrevXPos.GetValue() + 1.0f);
		}
		else
		{
			Node->XPos = AverageXPosition;
		}
	}

	void FSignalFlowDashboardViewFactory::AlignNodeTowardsLowestX(const TSharedPtr<ISignalFlowNode>& Node, const TArray<FSignalFlowEntryKey>& NodesToPositionRelativeTo, const TOptional<float>& PrevXPos)
	{
		if (!Node.IsValid() || NodesToPositionRelativeTo.IsEmpty())
		{
			return;
		}

		TSharedPtr<ISignalFlowNode> NodeToAlignWith = nullptr;
		float MinXPos = TNumericLimits<float>::Max();
		for (int32 AligningNodeIndex = 0; AligningNodeIndex < NodesToPositionRelativeTo.Num(); ++AligningNodeIndex)
		{
			TSharedPtr<ISignalFlowNode>* AliningNode = FilteredEntries.Find(NodesToPositionRelativeTo[AligningNodeIndex]);
			if (AliningNode && AliningNode->IsValid() && (*AliningNode)->XPos < MinXPos)
			{
				NodeToAlignWith = (*AliningNode);
				MinXPos = (*AliningNode)->XPos;
			}
		}

		if (NodeToAlignWith.IsValid())
		{
			if (PrevXPos.IsSet())
			{
				Node->XPos = FMath::Max(NodeToAlignWith->XPos, PrevXPos.GetValue() + 1.0f);
			}
			else
			{
				Node->XPos = NodeToAlignWith->XPos;
			}
		}
	}

	void FSignalFlowDashboardViewFactory::AlignNodeTowardsMaxX(const TSharedPtr<ISignalFlowNode>& Node, const TArray<FSignalFlowEntryKey>& NodesToPositionRelativeTo, const TOptional<float>& PrevXPos)
	{
		if (!Node.IsValid() || NodesToPositionRelativeTo.IsEmpty())
		{
			return;
		}

		TSharedPtr<ISignalFlowNode> NodeToAlignWith = nullptr;
		float MaxXPos = TNumericLimits<float>::Lowest();
		for (int32 AligningNodeIndex = 0; AligningNodeIndex < NodesToPositionRelativeTo.Num(); ++AligningNodeIndex)
		{
			TSharedPtr<ISignalFlowNode>* AliningNode = FilteredEntries.Find(NodesToPositionRelativeTo[AligningNodeIndex]);
			if (AliningNode && AliningNode->IsValid() && (*AliningNode)->XPos > MaxXPos)
			{
				NodeToAlignWith = (*AliningNode);
				MaxXPos = (*AliningNode)->XPos;
			}
		}

		if (NodeToAlignWith.IsValid())
		{
			if (PrevXPos.IsSet())
			{
				Node->XPos = FMath::Max(NodeToAlignWith->XPos, PrevXPos.GetValue() + 1.0f);
			}
			else
			{
				Node->XPos = NodeToAlignWith->XPos;
			}
		}
	}

#if WITH_EDITOR
	void FSignalFlowDashboardViewFactory::OnReadEditorSettings(const FSignalFlowSettings& InSettings)
	{
		if (GraphWidgetContents.IsValid())
		{
			const bool bGraphIsHorizontal = GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Horizontal;
			if (InSettings.bHorizontalFlow != bGraphIsHorizontal)
			{
				GraphWidgetContents->ToggleOrientation();
			}

			GraphWidgetContents->SetWireAnimationSettings(InSettings.WireSplineAmplitudePowerFactor, InSettings.WireSplineMaxThicknessScalar);
		}

		bPauseGraphOnSelect = InSettings.bPauseGraphOnSelect;
		HorizontalGraphJustification = InSettings.HorizontalGraphJustification;
		VerticalGraphJustification = InSettings.VerticalGraphJustification;
		bShowNodeDetails = InSettings.bShowNodeDetails;
		NodeDetailFilters = InSettings.NodeDetailFilters;
		bDisplayAmpPeakInDb = InSettings.AmplitudeDisplayMode == EAudioAmplitudeDisplayMode::Decibels;
		bAnimateWires = InSettings.bAnimateWires;

		const TSharedPtr<FSignalFlowTraceProvider> Provider = FindProvider<FSignalFlowTraceProvider>();
		if (Provider.IsValid())
		{
			Provider->SetConnectionWiresAreAnimated(bAnimateWires);
		}
	}

	void FSignalFlowDashboardViewFactory::OnWriteEditorSettings(FSignalFlowSettings& OutSettings)
	{
		if (GraphWidgetContents.IsValid())
		{
			const bool bGraphIsHorizontal = GraphWidgetContents->GetGraphOrientation() == EOrientation::Orient_Horizontal;
			OutSettings.bHorizontalFlow = bGraphIsHorizontal;
		}

		OutSettings.HorizontalGraphJustification = HorizontalGraphJustification;
		OutSettings.VerticalGraphJustification = VerticalGraphJustification;
		OutSettings.bShowNodeDetails = bShowNodeDetails;
		OutSettings.bPauseGraphOnSelect = bPauseGraphOnSelect;
		OutSettings.NodeDetailFilters = NodeDetailFilters;
		OutSettings.AmplitudeDisplayMode = bDisplayAmpPeakInDb ? EAudioAmplitudeDisplayMode::Decibels : EAudioAmplitudeDisplayMode::Linear;
		OutSettings.bAnimateWires = bAnimateWires;

		const TSharedPtr<FSignalFlowTraceProvider> Provider = FindProvider<FSignalFlowTraceProvider>();
		if (Provider.IsValid())
		{
			Provider->SetConnectionWiresAreAnimated(bAnimateWires);
		}
	}

	TSharedPtr<SWidget> FSignalFlowDashboardViewFactory::OnConstructContextMenu()
	{
		return AssetContextMenuHelper.ContructContextMenuOptions();
	}
#endif // WITH_EDITOR
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
