// Copyright Epic Games, Inc. All Rights Reserved.

#include "SequencerToolbarExtension.h"
#include "DetailLayoutBuilder.h"
#include "ISequencer.h"
#include "LevelSequence.h"
#include "Menus/SequencerToolbarUtils.h"
#include "Sequencer.h"
#include "SimpleView/SimpleViewCommands.h"
#include "SimpleView/SimpleViewTimeline.h"
#include "SimpleView/SimpleViewUtils.h"
#include "SimpleView/Widgets/SValueStepper.h"
#include "SSequencer.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "ToolableTimeline/Menus/ToolableTimelineMenuContext.h"
#include "ToolableTimeline/ToolableTimelineCommands.h"
#include "ToolableTimeline/Tools/ToolableTimelineBaseTool.h"

#define LOCTEXT_NAMESPACE "SequencerToolbarExtension"

namespace UE::Sequencer::SimpleView
{

const FName FSequencerToolbarExtension::SequencerToolbarMenuName = TEXT("Sequencer.MainToolBar");
const FName FSequencerToolbarExtension::SequencerToolbarOwner = TEXT("SimpleViewSequencerToolbar");
const FName FSequencerToolbarExtension::SimpleViewSectionName = TEXT("SimpleView");

void FSequencerToolbarExtension::AddExtension()
{
	UToolMenus* const ToolMenus = Utils::GetToolMenusSafe();
	if (!ToolMenus)
	{
		return;
	}

	FToolMenuOwnerScoped ScopeOwner(SequencerToolbarOwner);

	UToolMenu* const ToolMenu = ToolMenus->ExtendMenu(SequencerToolbarMenuName);
	if (!ToolMenu)
	{
		return;
	}

	FToolMenuSection& Section = ToolMenu->FindOrAddSection(SimpleViewSectionName, LOCTEXT("SimpleViewSection", "Simple View"));

	Section.AddDynamicEntry(TEXT("SimpleViewToolbarEntries"),
		FNewToolMenuSectionDelegate::CreateStatic(&FSequencerToolbarExtension::BuildSimpleViewSection));
}

void FSequencerToolbarExtension::RemoveExtension()
{
	UToolMenus* const ToolMenus = Utils::GetToolMenusSafe();
	if (!ToolMenus)
	{
		return;
	}

	ToolMenus->UnregisterOwnerByName(SequencerToolbarOwner);
}
	
void FSequencerToolbarExtension::BuildSimpleViewSection(FToolMenuSection& InSection)
{
	UToolableTimelineMenuContext* const SimpleViewContext = InSection.FindContext<UToolableTimelineMenuContext>();
	if (!SimpleViewContext)
	{
		return;
	}

	CreateKeyTranslateSection(InSection, *SimpleViewContext);
	CreateKeyScaleSection(InSection, *SimpleViewContext);
}

void FSequencerToolbarExtension::CreateKeyTranslateSection(FToolMenuSection& InSection, const UToolableTimelineMenuContext& InContext)
{
	const TSharedPtr<FSimpleViewTimeline> Timeline = StaticCastSharedPtr<FSimpleViewTimeline>(InContext.WeakTimeline.Pin());
	if (!Timeline.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencer> Sequencer = Timeline->GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const TWeakPtr<FSimpleViewTimeline> WeakTimeline = Timeline;

	const FSimpleViewCommands& SimpleViewCommands = FSimpleViewCommands::Get();

	const TSharedRef<SValueStepper> ValueWidget = SNew(SValueStepper)
		.NumericTypeInterface(Sequencer->GetNumericTypeInterface())
		.MinFractionalDigits(0)
		.IsEnabled_Lambda([WeakTimeline]()
			{
				const TSharedPtr<FSimpleViewTimeline> Timeline = WeakTimeline.Pin();
				return Timeline.IsValid() && Utils::IsSimpleViewToolMenuVisible(WeakTimeline);
			})
		.IsVisible_Lambda([WeakTimeline]()
			{
				const TSharedPtr<FSimpleViewTimeline> Timeline = WeakTimeline.Pin();
				return Timeline.IsValid() && Utils::IsInSimpleView(WeakTimeline);
			})
		.ValueTooltipText(LOCTEXT("KeyTranslate_Tooltip", "Frame offset for translating selected keys"))
		.LeftButtonIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.ArrowLeft")))
		.LeftButtonTooltipText(SimpleViewCommands.TranslateKeyLeft->GetDescription())
		.OnLeftButtonClick(FSimpleDelegate::CreateStatic(&FSequencerToolbarExtension::ExecuteSimpleViewAction
			, WeakTimeline, SimpleViewCommands.TranslateKeyLeft.ToSharedRef()))
		.RightButtonIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.ArrowRight")))
		.RightButtonTooltipText(SimpleViewCommands.TranslateKeyRight->GetDescription())
		.OnRightButtonClick(FSimpleDelegate::CreateStatic(&FSequencerToolbarExtension::ExecuteSimpleViewAction
			, WeakTimeline, SimpleViewCommands.TranslateKeyRight.ToSharedRef()))
		.InitialValue(Timeline->GetKeyTranslateDelta())
		.OnValueCommitted_Lambda([WeakTimeline](const double InValue)
			{
				if (const TSharedPtr<FSimpleViewTimeline> Timeline = WeakTimeline.Pin())
				{
					Timeline->SetKeyTranslateDelta(InValue);
				}
			});

	FToolMenuEntry ValueEntry = FToolMenuEntry::InitWidget(TEXT("TranslateDelta")
			, ValueWidget, LOCTEXT("KeyTranslate_Label", "Key Translate"));
	ValueEntry.StyleNameOverride = GSequencerToolbarStyleName;
	ValueEntry.InsertPosition = FToolMenuInsert(NAME_None, EToolMenuInsertType::First);
	ValueEntry.Visibility = TAttribute<EVisibility>::CreateStatic(&Utils::GetSimpleViewVisibility, WeakTimeline);
	InSection.AddEntry(ValueEntry);
}

void FSequencerToolbarExtension::CreateKeyScaleSection(FToolMenuSection& InSection, const UToolableTimelineMenuContext& InContext)
{
	const TSharedPtr<FSimpleViewTimeline> Timeline = StaticCastSharedPtr<FSimpleViewTimeline>(InContext.WeakTimeline.Pin());
	if (!Timeline.IsValid())
	{
		return;
	}

	const TWeakPtr<FSimpleViewTimeline> WeakTimeline = Timeline;

	const FSimpleViewCommands& SimpleViewCommands = FSimpleViewCommands::Get();

	const TSharedRef<SValueStepper> ValueWidget = SNew(SValueStepper)
		.MinFractionalDigits(2)
		.IsEnabled_Lambda([WeakTimeline]()
			{
				const TSharedPtr<FSimpleViewTimeline> Timeline = WeakTimeline.Pin();
				return Timeline.IsValid() && Utils::IsSimpleViewToolMenuVisible(WeakTimeline);
			})
		.IsVisible_Lambda([WeakTimeline]()
			{
				const TSharedPtr<FSimpleViewTimeline> Timeline = WeakTimeline.Pin();
				return Timeline.IsValid() && Utils::IsInSimpleView(WeakTimeline);
			})
		.ValueTooltipText(LOCTEXT("KeyScaleValue_Tooltip", "Scale factor for scaling selected keys"))
		.LeftButtonIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Minus")))
		.LeftButtonTooltipText(SimpleViewCommands.ScaleKeyMultiply->GetDescription())
		.OnLeftButtonClick(FSimpleDelegate::CreateStatic(&FSequencerToolbarExtension::ExecuteSimpleViewAction
			, WeakTimeline, SimpleViewCommands.ScaleKeyMultiply.ToSharedRef()))
		.RightButtonIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("EditableComboBox.Delete")))
		.RightButtonTooltipText(SimpleViewCommands.ScaleKeyDivide->GetDescription())
		.OnRightButtonClick(FSimpleDelegate::CreateStatic(&FSequencerToolbarExtension::ExecuteSimpleViewAction
			, WeakTimeline, SimpleViewCommands.ScaleKeyDivide.ToSharedRef()))
		.InitialValue(Timeline->GetKeyScaleFactor())
		.OnValueCommitted_Lambda([WeakTimeline](const double InValue)
			{
				if (const TSharedPtr<FSimpleViewTimeline> Timeline = WeakTimeline.Pin())
				{
					Timeline->SetKeyScaleFactor(InValue);
				}
			});

	FToolMenuEntry ValueEntry = FToolMenuEntry::InitWidget(TEXT("ScaleFactor")
			, ValueWidget, LOCTEXT("KeyScale_Label", "Key Scale"));
	ValueEntry.StyleNameOverride = GSequencerToolbarStyleName;
	ValueEntry.InsertPosition = FToolMenuInsert(TEXT("TranslateDelta"), EToolMenuInsertType::After);
	ValueEntry.Visibility = TAttribute<EVisibility>::CreateStatic(&Utils::GetSimpleViewVisibility, WeakTimeline);
	InSection.AddEntry(ValueEntry);
}

void FSequencerToolbarExtension::ExecuteSimpleViewAction(const TWeakPtr<FSimpleViewTimeline> InWeakTimeline
	, const TSharedRef<FUICommandInfo> InAction)
{
	if (const TSharedPtr<FSimpleViewTimeline> Timeline = InWeakTimeline.Pin())
	{
		Timeline->GetCommandList()->ExecuteAction(InAction);
	}
}

bool FSequencerToolbarExtension::CanExecuteSimpleViewAction(const TWeakPtr<FSimpleViewTimeline> InWeakTimeline
	, const TArray<TSharedPtr<FUICommandInfo>> InActions)
{
	const TSharedPtr<FSequencer> Sequencer = GetSequencerFromTimeline(InWeakTimeline);
	if (!Sequencer.IsValid())
	{
		return false;
	}

	const TSharedPtr<FSimpleViewTimeline> Timeline = InWeakTimeline.Pin();
	if (!Timeline.IsValid())
	{
		return false;
	}

	for (const TSharedPtr<FUICommandInfo>& Action : InActions)
	{
		if (Action.IsValid()
			&& Timeline->GetCommandList()->CanExecuteAction(Action.ToSharedRef()))
		{
			return true;
		}
	}

	return false;
}

TSharedPtr<FSequencer> FSequencerToolbarExtension::GetSequencerFromTimeline(const TWeakPtr<FSimpleViewTimeline>& InWeakTimeline)
{
	const TSharedPtr<FSimpleViewTimeline> Timeline = InWeakTimeline.Pin();
	return Timeline.IsValid() ? Timeline->GetSequencer() : nullptr;
}

void FSequencerToolbarExtension::TransformSelection(const TWeakPtr<FSimpleViewTimeline> InWeakTimeline
	, const FFrameTime& InDeltaTime, const float InScale)
{
	const TSharedPtr<FSimpleViewTimeline> Timeline = InWeakTimeline.Pin();
	if (!Timeline.IsValid())
	{
		return;
	}

	const TSharedPtr<FSequencer> Sequencer = GetSequencerFromTimeline(InWeakTimeline);
	if (!Sequencer.IsValid())
	{
		return;
	}

	Sequencer->TransformSelection(InDeltaTime, InScale);
}

} // namespace UE::Sequencer::SimpleView

#undef LOCTEXT_NAMESPACE
