// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaInteractiveToolsEdModeToolkit.h"

#include "AvaInteractiveToolsCommands.h"
#include "AvaInteractiveToolsEdMode.h"
#include "AvaInteractiveToolsSettings.h"
#include "AvaInteractiveToolsStyle.h"
#include "IAvalancheInteractiveToolsModule.h"
#include "Tools/UEdMode.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SAvaInteractiveToolsToolbarCategoryButton.h"

#define LOCTEXT_NAMESPACE "AvaInteractiveToolsEdModeToolkit"

FAvaInteractiveToolsEdModeToolkit::FAvaInteractiveToolsEdModeToolkit()
{
	bUsesToolkitBuilder = true;
}

FAvaInteractiveToolsEdModeToolkit::~FAvaInteractiveToolsEdModeToolkit()
{
	if (ToolkitHost.IsValid())
	{
		GetToolkitHost()->RemoveViewportOverlayWidget(ViewportToolbarWidget.ToSharedRef());
	}
}

void FAvaInteractiveToolsEdModeToolkit::SetViewportToolbarVisibility(bool bInShow)
{
	bViewportToolbarVisible = bInShow;
}

FName FAvaInteractiveToolsEdModeToolkit::GetToolkitFName() const
{
	static const FName ToolkitName("ModelingToolsEditorMode");
	return ToolkitName;
}

FText FAvaInteractiveToolsEdModeToolkit::GetBaseToolkitName() const
{
	return LOCTEXT("DisplayName", "AvaInteractiveToolsEdMode Tool");
}

void FAvaInteractiveToolsEdModeToolkit::Init(const TSharedPtr<IToolkitHost>& InitToolkitHost, TWeakObjectPtr<UEdMode> InOwningMode)
{
	FModeToolkit::Init(InitToolkitHost, InOwningMode);

	MakeViewportOverlayToolbar();
}

void FAvaInteractiveToolsEdModeToolkit::OnToolStarted(UInteractiveToolManager* InManager, UInteractiveTool* InTool)
{
	// Nothing
}

void FAvaInteractiveToolsEdModeToolkit::OnToolEnded(UInteractiveToolManager* InManager, UInteractiveTool* InTool)
{
	// Nothing
}

void FAvaInteractiveToolsEdModeToolkit::InvokeUI()
{
	// Nothing
}

void FAvaInteractiveToolsEdModeToolkit::RequestModeUITabs()
{
	// Nothing
}

void FAvaInteractiveToolsEdModeToolkit::MakeViewportOverlayToolbar()
{
	if (ViewportToolbarWidget.IsValid())
	{
		GetToolkitHost()->RemoveViewportOverlayWidget(ViewportToolbarWidget.ToSharedRef());
		ViewportToolbarWidget.Reset();
	}

	UAvaInteractiveToolsSettings* Settings = UAvaInteractiveToolsSettings::Get();

	if (!Settings)
	{
		return;
	}

	// When switching editor settings, update widget
	Settings->OnSettingChanged().RemoveAll(this);
	Settings->OnSettingChanged().AddSP(this, &FAvaInteractiveToolsEdModeToolkit::OnSettingsChanged);

	if (Settings->ViewportToolbarPosition == EAvaInteractiveToolsViewportToolbarPosition::None)
	{
		return;
	}

	// When switching viewport, overlay is reset
	GetToolkitHost()->OnActiveViewportChanged().RemoveAll(this);
	GetToolkitHost()->OnActiveViewportChanged().AddSP(this, &FAvaInteractiveToolsEdModeToolkit::OnViewportChanged);

	const TSharedRef<FUICommandList> ToolkitCommandList = GetToolkitCommands();

	auto SetupToolbar = [&ToolkitCommandList, &Settings](FToolBarBuilder& InToolbarBuilder)
	{
		InToolbarBuilder.SetLabelVisibility(EVisibility::Collapsed);
		InToolbarBuilder.SetStyle(&FAvaInteractiveToolsStyle::Get(), "ViewportToolbar");
		for (const TPair<FName, TSharedPtr<FUICommandInfo>>& Category : IAvalancheInteractiveToolsModule::Get().GetCategories())
		{
			if (!Category.Value.IsValid())
			{
				continue;
			}

			InToolbarBuilder.AddWidget(
				SNew(SAvaInteractiveToolsToolbarCategoryButton)
				.CommandList(ToolkitCommandList)
				.ShowLabel(Settings->bViewportToolbarLabelEnabled)
				.Category(Category.Key)
			);
		}

		InToolbarBuilder.AddSeparator();
		InToolbarBuilder.AddToolBarButton(FAvaInteractiveToolsCommands::Get().ToggleViewportToolbar);
		InToolbarBuilder.AddToolBarButton(FAvaInteractiveToolsCommands::Get().OpenViewportToolbarSettings);
	};

	TSharedPtr<SWidget> ToolbarWidget;
	EHorizontalAlignment HAlign;
	EVerticalAlignment VAlign;
	if (Settings->ViewportToolbarPosition == EAvaInteractiveToolsViewportToolbarPosition::Bottom
		|| Settings->ViewportToolbarPosition == EAvaInteractiveToolsViewportToolbarPosition::Top)
	{
		FSlimHorizontalToolBarBuilder ToolbarBuilder(
			ToolkitCommandList,
			FMultiBoxCustomization::None,
			TSharedPtr<FExtender>(),
			/** ForceSmallIcon */false);

		SetupToolbar(ToolbarBuilder);
		ToolbarWidget = ToolbarBuilder.MakeWidget();
		
		HAlign = HAlign_Center;
		VAlign = Settings->ViewportToolbarPosition == EAvaInteractiveToolsViewportToolbarPosition::Bottom ? VAlign_Bottom : VAlign_Top;
	}
	else
	{
		FVerticalToolBarBuilder ToolbarBuilder(
			ToolkitCommandList,
			FMultiBoxCustomization::None,
			TSharedPtr<FExtender>(),
			/** ForceSmallIcon */false);

		SetupToolbar(ToolbarBuilder);
		ToolbarWidget = ToolbarBuilder.MakeWidget();

		HAlign = Settings->ViewportToolbarPosition == EAvaInteractiveToolsViewportToolbarPosition::Left ? HAlign_Left : HAlign_Right;
		VAlign = VAlign_Center;
	}

	SAssignNew(ViewportToolbarWidget, SBorder)
		.HAlign(HAlign)
		.VAlign(VAlign)
		.BorderBackgroundColor(FSlateColor(EStyleColor::Panel))
		.Padding(0.f)
		[
			SNew(SBox)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Padding(5.f)
			[
				ToolbarWidget.ToSharedRef()
			]
		];

	ViewportToolbarWidget->SetVisibility(TAttribute<EVisibility>::CreateLambda([this]()
	{
		// Only show when motion design mode is selected
		if (UAvaInteractiveToolsEdMode* AvaMode = Cast<UAvaInteractiveToolsEdMode>(GetScriptableEditorMode()))
		{
			// to avoid affecting other viewport overlay buttons
			return bViewportToolbarVisible ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		}

		return EVisibility::Collapsed;
	}));

	GetToolkitHost()->AddViewportOverlayWidget(ViewportToolbarWidget.ToSharedRef());
}

void FAvaInteractiveToolsEdModeToolkit::OnSettingsChanged(UObject* InSettings, FPropertyChangedEvent& InEvent)
{
	MakeViewportOverlayToolbar();
}

void FAvaInteractiveToolsEdModeToolkit::OnViewportChanged(TSharedPtr<IAssetViewport> InOldViewport, TSharedPtr<IAssetViewport> InNewViewport)
{
	MakeViewportOverlayToolbar();
}

#undef LOCTEXT_NAMESPACE
