// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SAvaInteractiveToolsToolbarCategoryButton.h"

#include "Application/ThrottleManager.h"
#include "AvaInteractiveToolsStyle.h"
#include "Framework/Application/IMenu.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAvalancheInteractiveToolsModule.h"

void SAvaInteractiveToolsToolbarCategoryButton::Construct(const FArguments& InArgs)
{
	CommandList = InArgs._CommandList;
	bShowLabel = InArgs._ShowLabel;
	Category = InArgs._Category;

	IAvalancheInteractiveToolsModule& AITModule = IAvalancheInteractiveToolsModule::Get();

	check(CommandList.IsValid() && AITModule.GetCategories().Contains(Category) && !AITModule.GetTools(Category)->IsEmpty())

	ActiveToolIdentifier = (*AITModule.GetTools(Category))[0].ToolIdentifier;

	CreateActiveCommandWidget();

	IAvalancheInteractiveToolsModule::Get().OnToolActivation().AddSP(this, &SAvaInteractiveToolsToolbarCategoryButton::OnToolActivated);
}

SAvaInteractiveToolsToolbarCategoryButton::~SAvaInteractiveToolsToolbarCategoryButton()
{
	IAvalancheInteractiveToolsModule::Get().OnToolActivation().RemoveAll(this);
}

FReply SAvaInteractiveToolsToolbarCategoryButton::OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		ShowCommandsContextMenu();
		return FReply::Handled();
	}

	return SCompoundWidget::OnMouseButtonDown(InGeometry, InMouseEvent);
}

void SAvaInteractiveToolsToolbarCategoryButton::CreateActiveCommandWidget()
{
	IAvalancheInteractiveToolsModule& AITModule = IAvalancheInteractiveToolsModule::Get();
	const FAvaInteractiveToolsToolParameters* Tool = AITModule.GetTool(ActiveToolIdentifier);

	if (Tool && Tool->UICommand.IsValid())
	{
		FVerticalToolBarBuilder CategoryToolbarBuilder(
		CommandList,
		FMultiBoxCustomization::None,
		TSharedPtr<FExtender>()
		, /* ForceSmallIcons */ true);

		CategoryToolbarBuilder.SetStyle(&FAvaInteractiveToolsStyle::Get(), "ViewportToolbar");
		CategoryToolbarBuilder.SetLabelVisibility(bShowLabel ? EVisibility::Visible : EVisibility::Collapsed);

		TAttribute<FText> LabelAttribute = Tool->Label.IsSet() ? Tool->Label.GetValue() : TAttribute<FText>();
		TAttribute<FText> TooltipAttribute = Tool->Tooltip.IsSet() ? Tool->Tooltip.GetValue() : TAttribute<FText>();
		TAttribute<FSlateIcon> IconAttribute = Tool->Icon.IsSet() ? Tool->Icon.GetValue() : TAttribute<FSlateIcon>();
		CategoryToolbarBuilder.AddToolBarButton(Tool->UICommand, NAME_None, LabelAttribute, TooltipAttribute, IconAttribute);

		ChildSlot
		[
			CategoryToolbarBuilder.MakeWidget()
		];
	}
}

void SAvaInteractiveToolsToolbarCategoryButton::ShowCommandsContextMenu()
{
	HideCommandsContextMenu();

	// Needed otherwise cannot select entries in context toolbar below
	FSlateThrottleManager::Get().DisableThrottle(true);

	const FVector2D MousePosition = FSlateApplication::Get().GetLastCursorPos();

	FVerticalToolBarBuilder CategoryToolbarBuilder(
		CommandList,
		FMultiBoxCustomization::None,
		TSharedPtr<FExtender>()
		, /* ForceSmallIcons */ false);

	CategoryToolbarBuilder.SetStyle(&FAvaInteractiveToolsStyle::Get(), "ViewportToolbar");

	IAvalancheInteractiveToolsModule& AITModule = IAvalancheInteractiveToolsModule::Get();
	for (const FAvaInteractiveToolsToolParameters& Tool : (*AITModule.GetTools(Category)))
	{
		if (Tool.UICommand.IsValid())
		{
			TAttribute<FText> LabelAttribute = Tool.Label.IsSet() ? Tool.Label.GetValue() : TAttribute<FText>();
			TAttribute<FText> TooltipAttribute = Tool.Tooltip.IsSet() ? Tool.Tooltip.GetValue() : TAttribute<FText>();
			TAttribute<FSlateIcon> IconAttribute = Tool.Icon.IsSet() ? Tool.Icon.GetValue() : TAttribute<FSlateIcon>();

			CategoryToolbarBuilder.AddToolBarButton(Tool.UICommand, NAME_None, LabelAttribute, TooltipAttribute, IconAttribute);
		}
	}

	ContextMenu = FSlateApplication::Get().PushMenu(
		FSlateApplication::Get().GetActiveTopLevelWindow().ToSharedRef(),
		FWidgetPath(),
		CategoryToolbarBuilder.MakeWidget(),
		MousePosition,
		FPopupTransitionEffect(FPopupTransitionEffect::None)
	);
	
	ContextMenu->GetOnMenuDismissed().AddLambda([this](TSharedRef<IMenu>)
	{
		FSlateThrottleManager::Get().DisableThrottle(false);
		HideCommandsContextMenu();
	});
}

void SAvaInteractiveToolsToolbarCategoryButton::HideCommandsContextMenu()
{
	if (ContextMenu.IsValid())
	{
		ContextMenu->Dismiss();
		ContextMenu.Reset();
	}
}

void SAvaInteractiveToolsToolbarCategoryButton::OnToolActivated(const FString& InToolIdentifier)
{
	const FName ToolCategory = IAvalancheInteractiveToolsModule::Get().GetToolCategory(InToolIdentifier);
	if (ToolCategory.IsEqual(Category))
	{
		ActiveToolIdentifier = InToolIdentifier;
		CreateActiveCommandWidget();
		HideCommandsContextMenu();
	}
}