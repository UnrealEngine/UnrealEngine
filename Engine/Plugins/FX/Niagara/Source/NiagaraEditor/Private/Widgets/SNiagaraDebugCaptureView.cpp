// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraDebugCaptureView.h"

#include "NiagaraComponent.h"
#include "Config/NiagaraEditorConfig.h"
#include "NiagaraEditorStyle.h"
#include "NiagaraEditorUtilities.h"
#include "PropertyEditorModule.h"
#include "ToolBuilderUtil.h"
#include "UObject/UObjectIterator.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemSelectionViewModel.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"

#define LOCTEXT_NAMESPACE "NiagaraDebugCaptureView"

void SNiagaraDebugCaptureView::OnNumFramesChanged(int32 InNumFrames)
{
	NumFrames = FMath::Max(1, InNumFrames);

	UNiagaraEditorConfig::Get()->GetSimCacheConfig().CaptureFrameCount = NumFrames;
	UNiagaraEditorConfig::Get()->SaveSimCacheConfig();
}

void SNiagaraDebugCaptureView::RefreshComponentItems()
{
	ComponentItems.Reset();
	for(TObjectIterator<UNiagaraComponent> NiagaraComponentIt; NiagaraComponentIt; ++NiagaraComponentIt)
	{
		UNiagaraComponent* NiagaraComponent = *NiagaraComponentIt;

		// Ignore dying or CDO versions of data..
		// No need to check the unreachable flag here as TObjectIterator already does that
		if(!IsValid(NiagaraComponent) || NiagaraComponent->HasAnyFlags(RF_ClassDefaultObject))
		{
			continue;
		}

		// Ignore any component not referencing this system.
		if (NiagaraComponent->GetAsset() != &SystemViewModel->GetSystem())
		{
			continue;
		}

		UWorld* World = NiagaraComponent->GetWorld();
		if(!World)
		{
			continue;
		}

		// Only allow the component from our preview world to exist in the component list
		// Without this test things like sim cache previews, or the baker's component will show up in the capture list which is confusing
		if (World->IsPreviewWorld() && NiagaraComponent != SystemViewModel->GetPreviewComponent())
		{
			continue;
		}

		ComponentItems.Emplace(NiagaraComponent);
	}

	if (ComponentComboBox.IsValid())
	{
		ComponentComboBox->RefreshOptions();
		ComponentComboBox->SetSelectedItem(ResolveTargetComponent());
	}
}

TSharedRef<SWidget> SNiagaraDebugCaptureView::GenerateComponentComboItem(TWeakObjectPtr<UNiagaraComponent> Item) const
{
	FText ComponentName;
	FText ComponentTooltip;
	GetComponentNameAndTooltip(Item.Get(), ComponentName, ComponentTooltip);

	return SNew(STextBlock)
		.Text(ComponentName)
		.ToolTipText(ComponentTooltip);
}

void SNiagaraDebugCaptureView::OnComponentSelectionChanged(TWeakObjectPtr<UNiagaraComponent> NewSelection, ESelectInfo::Type SelectInfo)
{
	if (NewSelection.IsValid())
	{
		WeakTargetComponent = NewSelection;
	}
}

void SNiagaraDebugCaptureView::GetComponentNameAndTooltip(const UNiagaraComponent* InComponent, FText& OutName, FText& OutTooltip) const
{
	const UNiagaraComponent* PreviewComponent = SystemViewModel->GetPreviewComponent();

    if (InComponent == nullptr)
    {
    	OutName = LOCTEXT("NullComponentLabel", "Unknown");
    	OutTooltip = LOCTEXT("NullComponentTooltip", "Unknown");
    }
    else if (PreviewComponent == InComponent)
    {
    	OutName = LOCTEXT("PreviewComponentLabel", "Editor Viewport");
    	OutTooltip = LOCTEXT("PreviewComponentTooltip", "The instance of the Niagara Component in the Niagara editor viewport.");
    }
    else
    {
	    const UWorld* World = InComponent->GetWorld();
		const EWorldType::Type WorldType = World ? EWorldType::Type(World->WorldType) : EWorldType::None;
    	const AActor* Actor = InComponent->GetOwner();
    	OutName = FText::Format(LOCTEXT("SourceComponentLabel","World: \"{0} - {1}\" Actor: \"{2}\""), World ? FText::FromString(World->GetName()) : FText::GetEmpty(), FText::FromString(LexToString(WorldType)), Actor ? FText::FromString(Actor->GetActorNameOrLabel()) : FText::GetEmpty());
    	OutTooltip = OutName;
    }
}

TSharedRef<SWidget> SNiagaraDebugCaptureView::GenerateCaptureMenuContent()
{
	FMenuBuilder MenuBuilder(true, nullptr);

	MenuBuilder.BeginSection("CaptureFrameMode", LOCTEXT("CaptureModeMenu", "Capture Mode"));
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("SingleFrameCaptureMode", "Single Frame"),
			LOCTEXT("SingleFrameCaptureModeTooltip", "Capture a single frame and display it in the current window."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this](){ SetCaptureFrameMode(ENiagaraDebugCaptureFrameMode::SingleFrame); }),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([&]()
				{
					return FrameMode == ENiagaraDebugCaptureFrameMode::SingleFrame;
				})
			),
			NAME_None,
			EUserInterfaceActionType::Check
		);
		MenuBuilder.AddMenuEntry(
			LOCTEXT("MultiFrameCaptureMode", "Multi Frame (Standalone Editor)"),
			LOCTEXT("MultiFrameCaptureModeTooltip", "Capture the specified number of frames and open the results in the standalone Sim Cache editor."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this](){ SetCaptureFrameMode(ENiagaraDebugCaptureFrameMode::MultiFrame); }),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([&]()
				{
					return FrameMode == ENiagaraDebugCaptureFrameMode::MultiFrame;
				})
			),
			NAME_None,
			EUserInterfaceActionType::Check
		);
		
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void SNiagaraDebugCaptureView::SetCaptureFrameMode(ENiagaraDebugCaptureFrameMode InFrameMode)
{
	FrameMode = InFrameMode;

	UNiagaraEditorConfig::Get()->GetSimCacheConfig().bMultiFrameCapture = FrameMode == ENiagaraDebugCaptureFrameMode::MultiFrame;
	UNiagaraEditorConfig::Get()->SaveSimCacheConfig();
}

FText SNiagaraDebugCaptureView::GetCaptureLabel()
{
	switch(FrameMode)
	{
	case ENiagaraDebugCaptureFrameMode::SingleFrame:
		return LOCTEXT("CaptureSingle", "Capture (Single)");
	case ENiagaraDebugCaptureFrameMode::MultiFrame:
		return LOCTEXT("CaptureMulti", "Capture (Multi)");
	default:
		return FText();
	}
}

FText SNiagaraDebugCaptureView::GetCaptureTooltip()
{
	switch(FrameMode)
	{
	case ENiagaraDebugCaptureFrameMode::SingleFrame:
		return LOCTEXT("CapturSingleToolTip", "Captures a single frame, and displays it in the current window.");
	case ENiagaraDebugCaptureFrameMode::MultiFrame:
		return LOCTEXT("CaptureMultiToolTip", "Captures the specified number of frames, and opens the cache in a standalone editor.");
	default:
		return FText();
	}
}

FSlateIcon SNiagaraDebugCaptureView::GetCaptureIcon()
{
	switch(FrameMode)
	{
	case ENiagaraDebugCaptureFrameMode::SingleFrame:
		return FSlateIcon (FNiagaraEditorStyle::Get().GetStyleSetName(), "NiagaraEditor.SimCache.CaptureSingleIcon");
	case ENiagaraDebugCaptureFrameMode::MultiFrame:
		return FSlateIcon (FNiagaraEditorStyle::Get().GetStyleSetName(), "NiagaraEditor.SimCache.CaptureMultiIcon");
	default:
		return FSlateIcon();
	}
}



FText SNiagaraDebugCaptureView::GetTargetComponentLabel() const
{
	FText Name;
	FText Tooltip;
	GetComponentNameAndTooltip(ResolveTargetComponent(), Name, Tooltip);

	// World/actor targets can be long, so elide for the toolbar and let the tooltip carry the full text.
	constexpr int32 MaxLength = 28;
	FString NameString = Name.ToString();
	if (NameString.Len() > MaxLength)
	{
		NameString.RightChopInline(NameString.Len() - MaxLength, EAllowShrinking::No);
		NameString.InsertAt(0, TEXT("..."));
	}
	return FText::FromString(NameString);
}

FText SNiagaraDebugCaptureView::GetTargetComponentTooltip() const
{
	FText Name;
	FText Tooltip;
	GetComponentNameAndTooltip(ResolveTargetComponent(), Name, Tooltip);
	return FText::Format(LOCTEXT("TargetComponentTooltipFmt", "Capturing from: {0}"), Tooltip);
}

FName GetTempCacheName(const FString& SystemName)
{
	return FNiagaraEditorUtilities::GetUniqueObjectName<UNiagaraSimCache>(GetTransientPackage(), TEXT("TempCache_") + SystemName);
}

void SNiagaraDebugCaptureView::Construct(const FArguments& InArgs, const TSharedRef<FNiagaraSystemViewModel> InSystemViewModel, const TSharedRef<FNiagaraSimCacheViewModel> InSimCacheViewModel)
{
	NumFrames = FMath::Max(1, UNiagaraEditorConfig::Get()->GetSimCacheConfig().CaptureFrameCount);

	WeakTargetComponent = InSystemViewModel->GetPreviewComponent();
	SimCacheViewModel = InSimCacheViewModel;
	SystemViewModel = InSystemViewModel;

	FrameMode = UNiagaraEditorConfig::Get()->GetSimCacheConfig().bMultiFrameCapture ? ENiagaraDebugCaptureFrameMode::MultiFrame : ENiagaraDebugCaptureFrameMode::SingleFrame;

	// The view model owns the capture cache so it persists across the tab closing and reopening.
	SimCacheViewModel->Initialize(SimCacheViewModel->GetOrCreateCaptureCache());

	// Track cache validity so the rail and its toggle enable/disable as captures come and go.
	SimCacheViewModel->OnViewDataChanged().AddSP(this, &SNiagaraDebugCaptureView::OnViewDataChanged);
	bLastBroadcastSelectionPanelVisible = IsSelectionPanelVisible();

	FSlimHorizontalToolBarBuilder DebugCaptureToolbarBuilder (MakeShareable(new FUICommandList), FMultiBoxCustomization::None);

	DebugCaptureToolbarBuilder.BeginSection("Selection");
	{
		DebugCaptureToolbarBuilder.AddToolBarButton(
			FUIAction(
				FExecuteAction::CreateSP(this, &SNiagaraDebugCaptureView::ToggleSelectionPanel),
				// Disabled until a capture exists; there is nothing to pick or filter beforehand.
				FCanExecuteAction::CreateSP(this, &SNiagaraDebugCaptureView::HasFrameData),
				FIsActionChecked::CreateSP(this, &SNiagaraDebugCaptureView::IsSelectionPanelVisible)
			),
			NAME_None,
			LOCTEXT("ToggleSelectionPanel", "Buffers & Attributes"),
			LOCTEXT("ToggleSelectionPanelTooltip", "Show or hide the buffers & attributes selection panel."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Filter"),
			EUserInterfaceActionType::ToggleButton
		);
	}
	DebugCaptureToolbarBuilder.EndSection();

	DebugCaptureToolbarBuilder.BeginSection("Capture");
	{
		DebugCaptureToolbarBuilder.AddToolBarButton(
			FUIAction(FExecuteAction::CreateSP(this, &SNiagaraDebugCaptureView::OnCaptureSelected)),
			NAME_None,
			TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateRaw(this, &SNiagaraDebugCaptureView::GetCaptureLabel)),
			TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateRaw(this, &SNiagaraDebugCaptureView::GetCaptureTooltip)),
			TAttribute< FSlateIcon >::Create(TAttribute< FSlateIcon >::FGetter::CreateRaw(this, &SNiagaraDebugCaptureView::GetCaptureIcon))
		);
		DebugCaptureToolbarBuilder.AddComboButton(
			FUIAction(),
			FOnGetContent::CreateRaw(this, &SNiagaraDebugCaptureView::GenerateCaptureMenuContent),
			LOCTEXT("CaptureCombo_Label", "Capture Options"),
			LOCTEXT("CaptureCombo_Tooltip", "Capture Options Menu"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(),"LevelEditor.Build"),
			true
		);
	}
	
	DebugCaptureToolbarBuilder.EndSection();

	DebugCaptureToolbarBuilder.BeginSection("Frames");
	{
		DebugCaptureToolbarBuilder.AddWidget(
			SNew(SHorizontalBox)
				+SHorizontalBox::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("NumberOfFrames", "Frames"))
					.IsEnabled_Lambda([this]{return FrameMode == ENiagaraDebugCaptureFrameMode::MultiFrame;})
				]
				+SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SSpinBox<int32>)
					.Value(NumFrames)
					.MinValue(1)
					.OnValueChanged(this, &SNiagaraDebugCaptureView::OnNumFramesChanged)
					.IsEnabled_Lambda([this]{return FrameMode == ENiagaraDebugCaptureFrameMode::MultiFrame;})
				]
		);
	}
	DebugCaptureToolbarBuilder.EndSection();

	DebugCaptureToolbarBuilder.BeginSection("Export");
	{
		TSharedRef<FNiagaraSimCacheViewModel> SimCacheViewModelRef = SimCacheViewModel.ToSharedRef();
		DebugCaptureToolbarBuilder.AddToolBarButton(
			FUIAction(
				FExecuteAction::CreateSP(SimCacheViewModelRef, &FNiagaraSimCacheViewModel::CopyActiveToClipboard),
				FCanExecuteAction::CreateSP(SimCacheViewModelRef, &FNiagaraSimCacheViewModel::CanCopyActiveToClipboard)
			),
			NAME_None,
			LOCTEXT("CopyToCSV", "Copy to CSV"),
			LOCTEXT("CopyToCSVTooltip", "Copies the currently selected view to the clipboard in CSV format."),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy")
		);
	}
	DebugCaptureToolbarBuilder.EndSection();

	RefreshComponentItems();

	ChildSlot
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		[
			DebugCaptureToolbarBuilder.MakeWidget()
		]
		// Filler pushes the target picker to the far right.
		+SHorizontalBox::Slot()
		.FillWidth(1.0f)
		[
			SNullWidget::NullWidget
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(6.0f, 0.0f, 4.0f, 0.0f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("TargetLabel", "Target"))
		]
		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.0f, 0.0f, 6.0f, 0.0f)
		[
			SAssignNew(ComponentComboBox, SComboBox<TWeakObjectPtr<UNiagaraComponent>>)
			.OptionsSource(&ComponentItems)
			.OnGenerateWidget(this, &SNiagaraDebugCaptureView::GenerateComponentComboItem)
			.OnSelectionChanged(this, &SNiagaraDebugCaptureView::OnComponentSelectionChanged)
			.OnComboBoxOpening(this, &SNiagaraDebugCaptureView::RefreshComponentItems)
			.ToolTipText(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateRaw(this, &SNiagaraDebugCaptureView::GetTargetComponentTooltip)))
			.InitiallySelectedItem(ResolveTargetComponent())
			[
				SNew(STextBlock)
				.Text(TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateRaw(this, &SNiagaraDebugCaptureView::GetTargetComponentLabel)))
			]
		]
	];

}

SNiagaraDebugCaptureView::SNiagaraDebugCaptureView()
{
}

SNiagaraDebugCaptureView::~SNiagaraDebugCaptureView()
{
}

void SNiagaraDebugCaptureView::ToggleSelectionPanel()
{
	bSelectionPanelVisible = !bSelectionPanelVisible;
	RefreshSelectionPanelVisibility();
}

void SNiagaraDebugCaptureView::RefreshSelectionPanelVisibility()
{
	const bool bVisible = IsSelectionPanelVisible();
	if (bVisible != bLastBroadcastSelectionPanelVisible)
	{
		bLastBroadcastSelectionPanelVisible = bVisible;
		SelectionPanelVisibilityChangedDelegate.ExecuteIfBound(bVisible);
	}
}

void SNiagaraDebugCaptureView::OnViewDataChanged(const bool bFullRefresh)
{
	// A capture (or its removal) flips cache validity, which changes effective rail visibility.
	RefreshSelectionPanelVisibility();
}

void SNiagaraDebugCaptureView::OnCaptureSelected()
{
	switch(FrameMode)
	{
	case ENiagaraDebugCaptureFrameMode::SingleFrame:
		OnSingleFrameSelected();
		break;
	case ENiagaraDebugCaptureFrameMode::MultiFrame:
		OnMultiFrameSelected();
		break;
	default:
		break;
	}
}

UNiagaraComponent* SNiagaraDebugCaptureView::ResolveTargetComponent() const
{
	if (UNiagaraComponent* Target = WeakTargetComponent.Get())
	{
		return Target;
	}

	// The chosen target was destroyed (e.g. PIE ended), so fall back to the editor's preview component rather than silently no-op the capture.
	return SystemViewModel.IsValid() ? SystemViewModel->GetPreviewComponent() : nullptr;
}

void SNiagaraDebugCaptureView::EnsureTargetActiveForCapture(UNiagaraComponent* TargetComponent)
{
	if (TargetComponent == nullptr || TargetComponent->IsActive())
	{
		return;
	}

	// The preview component is driven by the view model (Sequencer + DesiredAge), so restart it through ResetSystem to keep that coupling intact; an arbitrary component has no such coupling.
	if (SystemViewModel.IsValid() && TargetComponent == SystemViewModel->GetPreviewComponent())
	{
		SystemViewModel->ResetSystem();
	}
	else
	{
		TargetComponent->Activate(true);
	}
}

void SNiagaraDebugCaptureView::OnSingleFrameSelected()
{
	UNiagaraComponent* TargetComponent = ResolveTargetComponent();
	if (bIsCaptureActive || TargetComponent == nullptr)
	{
		return;
	}

	EnsureTargetActiveForCapture(TargetComponent);

	// Only the editor preview component is driven by the Sequencer (in DesiredAge mode). An arbitrary level/PIE component is not, so we must not touch the Sequencer or its desired age for those.
	const bool bIsPreviewComponent = SystemViewModel.IsValid() && TargetComponent == SystemViewModel->GetPreviewComponent();
	TSharedPtr<ISequencer> Sequencer = bIsPreviewComponent ? SystemViewModel->GetSequencer() : nullptr;

	FQualifiedFrameTime StartTime;
	float CurrentAge = 0.0f;
	if (Sequencer.IsValid())
	{
		Sequencer->OnPlay(false);
		StartTime = Sequencer->GetGlobalTime();
		CurrentAge = TargetComponent->GetDesiredAge();
	}

	UNiagaraSimCache* CaptureCache = SimCacheViewModel->GetOrCreateCaptureCache();
	UNiagaraSimCache* OutCache = CaptureCache;
	SimCacheCapture.CaptureCurrentFrameImmediate(CaptureCache, FNiagaraSimCacheCreateParameters::CreateForDebugging(), TargetComponent, OutCache, true, 0.01666f);

	if (Sequencer.IsValid())
	{
		// Keep the editor timeline in sync with the frame we just advanced (60fps).
		const FFrameRate SystemFrameRate(60, 1);
		const FFrameTime NewTime = StartTime.ConvertTo(SystemFrameRate) + FQualifiedFrameTime(1, SystemFrameRate).Time;

		TargetComponent->SetDesiredAge(CurrentAge + 0.01666f);
		Sequencer->SetGlobalTime(ConvertFrameTime(NewTime, SystemFrameRate, StartTime.Rate));
	}

	OnCaptureComplete(CaptureCache);
}

void SNiagaraDebugCaptureView::OnMultiFrameSelected()
{
	UNiagaraComponent* TargetComponent = ResolveTargetComponent();
	if (bIsCaptureActive || TargetComponent == nullptr)
	{
		return;
	}

	EnsureTargetActiveForCapture(TargetComponent);

	UNiagaraSimCache* MultiFrameCache = NewObject<UNiagaraSimCache>(GetTransientPackage(), GetTempCacheName(TargetComponent->GetFXSystemAsset()->GetName()));
	MultiFrameCache->SetFlags(RF_Transient);

	FNiagaraSimCacheCaptureParameters CaptureParameters;
	CaptureParameters.NumFrames = NumFrames;
	CaptureParameters.bCaptureAllFramesImmediatly = true;
	CaptureParameters.ImmediateCaptureDeltaTime = 0.01666f;

	bIsCaptureActive = true;

	SimCacheCapture.OnCaptureComplete().AddSP(this, &SNiagaraDebugCaptureView::OnCaptureComplete);
	SimCacheCapture.CaptureNiagaraSimCache(MultiFrameCache, FNiagaraSimCacheCreateParameters::CreateForDebugging(), TargetComponent, CaptureParameters);
}

void SNiagaraDebugCaptureView::OnCaptureComplete(UNiagaraSimCache* CapturedSimCache)
{
	bIsCaptureActive = false;

	// Only the preview component is sequencer-driven; pausing for an arbitrary level/PIE target would wrongly stop the editor preview.
	if (SystemViewModel.IsValid() && ResolveTargetComponent() == SystemViewModel->GetPreviewComponent())
	{
		if (TSharedPtr<ISequencer> Sequencer = SystemViewModel->GetSequencer())
		{
			Sequencer->Pause();
		}
	}

	SimCacheViewModel->RefreshSelection();

	switch(FrameMode)
	{
	case ENiagaraDebugCaptureFrameMode::SingleFrame:
		RequestSpreadsheetTab.ExecuteIfBound();
		break;
	case ENiagaraDebugCaptureFrameMode::MultiFrame:
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(CapturedSimCache, EToolkitMode::Standalone);
		break;
	default:
		break;
	}
}

#undef LOCTEXT_NAMESPACE
