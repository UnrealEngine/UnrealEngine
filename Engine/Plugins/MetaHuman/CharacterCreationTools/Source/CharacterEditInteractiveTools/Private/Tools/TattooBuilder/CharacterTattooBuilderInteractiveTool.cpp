// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/CharacterTattooBuilderInteractiveTool.h"

#include "BaseBehaviors/ClickDragBehavior.h"
#include "BaseBehaviors/KeyInputBehavior.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "ContextObjectStore.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UICommandList.h"
#include "IDetailsView.h"
#include "InteractiveToolManager.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "TattooBuilder/CharacterTattooBuilderUIFactory.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "Templates/UnrealTemplate.h"
#include "Tools/CharacterEditToolRegistry.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderViewportGestures.h"
#include "Tools/TattooBuilder/Viewport/CharacterTattooBuilderViewportKeys.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterTattooBuilderInteractiveTool)

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderInteractiveTool"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderInteractiveTool, Log, All);

namespace UE::CharacterEditInteractiveTools::Tattoo::Private
{
	/** Click-drag modifier id of the gesture-cancelling modifiers (the gestures' CancelModifierId). */
	static constexpr int32 TattooCancelModifierId = 3;

	/** Where this tool shows its panel; the tool decides, not the config. */
	static constexpr ECharacterTattooBuilderCanvasPlacement TattooCanvasPlacement = ECharacterTattooBuilderCanvasPlacement::LeftPanel;

	/**
	 * The registered commands. TCommands<>::Get() reads a per-module static, and CharacterEditToolsEditor registers them, so this module
	 * finds the instance through the binding manager (the binding context is the commands object).
	 */
	static const FCharacterTattooBuilderCommands* GetToolTattooCommands()
	{
		const TSharedPtr<FBindingContext> Context = FInputBindingManager::Get().GetContextByName(FCharacterTattooBuilderCommands::ContextName);
		return static_cast<const FCharacterTattooBuilderCommands*>(Context.Get());
	}

	static bool IsTattooModifierDown(ECharacterTattooBuilderModifierKey InModifier, const FInputDeviceState& InInput)
	{
		switch (InModifier)
		{
			case ECharacterTattooBuilderModifierKey::Shift:
				return InInput.bShiftKeyDown;
			case ECharacterTattooBuilderModifierKey::Control:
				return InInput.bCtrlKeyDown;
			case ECharacterTattooBuilderModifierKey::Alt:
				return InInput.bAltKeyDown;
			case ECharacterTattooBuilderModifierKey::Command:
				return InInput.bCmdKeyDown;
			default:
				return false;
		}
	}
}

bool UCharacterTattooBuilderInteractiveToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	const UCharacterEditToolRegistry* Registry = SceneState.ToolManager->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>();
	return Registry && Registry->Find<UCharacterEditTattooBuilderTool>(ToolName) != nullptr;
}

UInteractiveTool* UCharacterTattooBuilderInteractiveToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UCharacterTattooBuilderInteractiveTool* Tool = NewObject<UCharacterTattooBuilderInteractiveTool>(SceneState.ToolManager);
	Tool->ToolName = ToolName;
	Tool->DisplayName = DisplayName;
	return Tool;
}

void UCharacterTattooBuilderLayerProperties::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	// Capture the edit kind before the base broadcasts OnModified (which carries no change type), so the tool's
	// OnPropertyModified previews interactive drags and commits finished edits.
	bLastEditWasInteractive = (PropertyChangedEvent.ChangeType == EPropertyChangeType::Interactive);

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

void UCharacterTattooBuilderInteractiveTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(DisplayName);

	// Resolve the host-owned model from the context object store's tool registry by ToolName.
	if (const UCharacterEditToolRegistry* Registry = GetToolManager()->GetContextObjectStore()->FindContext<UCharacterEditToolRegistry>())
	{
		HostTool = Registry->Find<UCharacterEditTattooBuilderTool>(ToolName);
	}
	if (!IsValid(HostTool))
	{
		UE_LOGF(LogCharacterTattooBuilderInteractiveTool, Warning, "Tattoo tool '%ls' could not resolve its model from the tool registry; the panel will be empty.",
			*ToolName.ToString());
		HostTool = nullptr;
		return;
	}

	ViewModel = MakeShared<FCharacterTattooBuilderViewModel>(HostTool.Get());

	// The selected layer as a property set. AddToolPropertySource routes its OnModified (interactive edits included) to
	// OnPropertyModified; the panel embeds its own details view bound to it (MakeLayerDetailsView in CreateToolPanel).
	LayerProperties = NewObject<UCharacterTattooBuilderLayerProperties>(this);
	AddToolPropertySource(LayerProperties);

	// The model's OnChanged covers edits, previews and undo/redo; its selection delegate is dynamic, so selection changes
	// arrive through the view-model's native mirror (polled every editor tick).
	ModelChangedHandle = HostTool->OnChanged.AddWeakLambda(this, [this](FConstStructView)
	{
		HandleModelChanged();
	});
	ViewModel->OnModelSelectionChanged().AddWeakLambda(this, [this](const FGuid&, FName)
	{
		HandleModelChanged();
	});

	HandleModelChanged();

	// ---------------- Viewport: behaviours, keys, drop handler ----------------
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;
	const UCharacterTattooBuilderConfig* Config = HostTool->GetConfig();
	const FCharacterTattooBuilderInputSettings Input = Config ? Config->Input : FCharacterTattooBuilderInputSettings();
	bWardrobeHiddenByToolAtStart = HostTool->IsWardrobeHiddenByTool();
	Gestures = MakeShared<FCharacterTattooBuilderViewportGestures>(this);

	// Select button and gesture modifiers from Config->Input (nothing literal here).
	UClickDragInputBehavior* ClickDrag = NewObject<UClickDragInputBehavior>(this);
	ClickDrag->Initialize(this);
	const FKey SelectButton = Input.SelectButton;
	ClickDrag->SetUseCustomMouseButton([SelectButton](const FInputDeviceState& InInput)
	{
		return InInput.GetButtonState(SelectButton);
	});
	const ECharacterTattooBuilderModifierKey RotateSnapModifier = Input.RotateSnapModifier;
	const ECharacterTattooBuilderModifierKey AspectLockInvertModifier = Input.AspectLockInvertModifier;
	ClickDrag->Modifiers.RegisterModifier(FCharacterTattooBuilderViewportGestures::RotateSnapModifierId,
		[RotateSnapModifier](const FInputDeviceState& InInput)
		{
			return IsTattooModifierDown(RotateSnapModifier, InInput);
		});
	ClickDrag->Modifiers.RegisterModifier(FCharacterTattooBuilderViewportGestures::AspectLockInvertModifierId,
		[AspectLockInvertModifier](const FInputDeviceState& InInput)
		{
			return IsTattooModifierDown(AspectLockInvertModifier, InInput);
		});
	// Alt/Ctrl/Cmd that are not a configured gesture modifier belong to the camera and selection: no capture, and a live gesture cancels.
	auto IsCancelModifierDown = [RotateSnapModifier, AspectLockInvertModifier](const FInputDeviceState& InInput)
	{
		for (const ECharacterTattooBuilderModifierKey Modifier : { ECharacterTattooBuilderModifierKey::Alt, ECharacterTattooBuilderModifierKey::Control, ECharacterTattooBuilderModifierKey::Command })
		{
			if (Modifier != RotateSnapModifier && Modifier != AspectLockInvertModifier && IsTattooModifierDown(Modifier, InInput))
			{
				return true;
			}
		}
		return false;
	};
	ClickDrag->Modifiers.RegisterModifier(TattooCancelModifierId, IsCancelModifierDown);
	ClickDrag->ModifierCheckFunc = [IsCancelModifierDown](const FInputDeviceState& InInput)
	{
		return !IsCancelModifierDown(InInput);
	};
	ClickDrag->bUpdateModifiersDuringDrag = true;
	AddInputBehavior(ClickDrag);

	UMouseHoverBehavior* Hover = NewObject<UMouseHoverBehavior>(this);
	Hover->Initialize(this);
	AddInputBehavior(Hover);

	// Viewport commands: the layer and transform commands of the view-model (same chords as the canvas), then whatever is still
	// unmapped (MapTransformCommands may already map Grow/Shrink/Rotate/Hide outfit).
	ViewportCommands = MakeShared<FUICommandList>();
	ViewModel->MapLayerCommands(ViewportCommands.ToSharedRef());
	ViewModel->MapTransformCommands(ViewportCommands.ToSharedRef());
	auto MapIfUnmapped = [this](const TSharedPtr<FUICommandInfo>& InCommand, FExecuteAction InExecute, FCanExecuteAction InCanExecute, FIsActionChecked InIsChecked = FIsActionChecked())
	{
		if (InCommand.IsValid() && !ViewportCommands->IsActionMapped(InCommand))
		{
			ViewportCommands->MapAction(InCommand, InExecute, InCanExecute, InIsChecked);
		}
	};
	const FCanExecuteAction CanTransformSelected = FCanExecuteAction::CreateWeakLambda(this, [this]()
	{
		return IsValid(HostTool) && HostTool->GetSelectedLayer().IsValid() && ViewModel.IsValid() && ViewModel->CanRunLayerCommands()
			&& Gestures.IsValid() && !Gestures->IsGestureActive();
	});
	auto ScaleSelected = [this](bool bInGrow)
	{
		const UCharacterTattooBuilderConfig* CurrentConfig = HostTool->GetConfig();
		const float Factor = CurrentConfig ? CurrentConfig->Viewport.KeyboardResizeFactor : FCharacterTattooBuilderViewportSettings().KeyboardResizeFactor;
		FText Error;
		if (Factor > 0.f && !HostTool->ScaleLayer(HostTool->GetSelectedLayer(), bInGrow ? Factor : 1.f / Factor, Error) && ViewModel.IsValid())
		{
			ViewModel->ReportError(Error);
		}
	};
	auto RotateSelected = [this](float InSign)
	{
		const UCharacterTattooBuilderConfig* CurrentConfig = HostTool->GetConfig();
		const float Step = CurrentConfig ? CurrentConfig->Viewport.KeyboardRotateDegrees : FCharacterTattooBuilderViewportSettings().KeyboardRotateDegrees;
		// Left (InSign > 0) turns the layer left as seen: stamps +step (CCW in the projector frame), UV layers -step
		// (their degrees are clockwise on the canvas).
		FCharacterTattooBuilderLayer Layer;
		const bool bUV = HostTool->GetLayer(HostTool->GetSelectedLayer(), Layer) && Layer.Kind == ECharacterTattooBuilderLayerKind::UV;
		FText Error;
		if (!HostTool->RotateLayer(HostTool->GetSelectedLayer(), (bUV ? -InSign : InSign) * Step, Error) && ViewModel.IsValid())
		{
			ViewModel->ReportError(Error);
		}
	};
	auto MoveSelected = [this](const FVector2D& InDirection)
	{
		FCharacterTattooBuilderLayer Layer;
		if (!HostTool->GetLayer(HostTool->GetSelectedLayer(), Layer))
		{
			return;
		}
		// The step follows the layer kind: atlas units for UV layers, cm on the skin for stamps.
		const UCharacterTattooBuilderConfig* CurrentConfig = HostTool->GetConfig();
		const FCharacterTattooBuilderViewportSettings Settings = CurrentConfig ? CurrentConfig->Viewport : FCharacterTattooBuilderViewportSettings();
		const float Step = Layer.Kind == ECharacterTattooBuilderLayerKind::UV ? Settings.KeyboardMoveUVStep : Settings.KeyboardMoveStampCm;
		FText Error;
		if (Step > 0.f && !HostTool->NudgeLayer(Layer.Id, InDirection * Step, Error) && ViewModel.IsValid())
		{
			ViewModel->ReportError(Error);
		}
	};
	if (const FCharacterTattooBuilderCommands* TattooCommands = GetToolTattooCommands())
	{
		const FCharacterTattooBuilderCommands& Commands = *TattooCommands;
		// The view-model command lists do not know about viewport gestures. Rebind viewport layer actions with the gesture-aware gate.
		for (const TSharedPtr<FUICommandInfo>& Command : { Commands.DeleteLayer, Commands.DuplicateLayer, Commands.GrowLayer, Commands.ShrinkLayer,
			Commands.RotateLayerLeft, Commands.RotateLayerRight })
		{
			ViewportCommands->UnmapAction(Command);
		}
		MapIfUnmapped(Commands.DeleteLayer,
			FExecuteAction::CreateWeakLambda(this, [this]()
			{
				if (ViewModel.IsValid())
				{
					ViewModel->DeleteSelectedLayer();
				}
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.DuplicateLayer,
			FExecuteAction::CreateWeakLambda(this, [this]()
			{
				if (ViewModel.IsValid())
				{
					ViewModel->DuplicateSelectedLayer();
				}
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.MoveLayerUp,
			FExecuteAction::CreateWeakLambda(this, [MoveSelected]()
			{
				MoveSelected(FVector2D(0.0, 1.0));
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.MoveLayerDown,
			FExecuteAction::CreateWeakLambda(this, [MoveSelected]()
			{
				MoveSelected(FVector2D(0.0, -1.0));
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.MoveLayerLeft,
			FExecuteAction::CreateWeakLambda(this, [MoveSelected]()
			{
				MoveSelected(FVector2D(-1.0, 0.0));
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.MoveLayerRight,
			FExecuteAction::CreateWeakLambda(this, [MoveSelected]()
			{
				MoveSelected(FVector2D(1.0, 0.0));
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.GrowLayer,
			FExecuteAction::CreateWeakLambda(this, [ScaleSelected]()
			{
				ScaleSelected(true);
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.ShrinkLayer,
			FExecuteAction::CreateWeakLambda(this, [ScaleSelected]()
			{
				ScaleSelected(false);
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.RotateLayerLeft,
			FExecuteAction::CreateWeakLambda(this, [RotateSelected]()
			{
				RotateSelected(1.f);
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.RotateLayerRight,
			FExecuteAction::CreateWeakLambda(this, [RotateSelected]()
			{
				RotateSelected(-1.f);
			}),
			CanTransformSelected);
		MapIfUnmapped(Commands.ToggleHideOutfit,
			FExecuteAction::CreateWeakLambda(this, [this]()
			{
				FText Error;
				// Toggles the tool's own request (another requester's hide is neither released nor doubled).
				if (!HostTool->SetWardrobeHidden(!HostTool->IsWardrobeHiddenByTool(), Error) && ViewModel.IsValid())
				{
					ViewModel->ReportError(Error);
				}
			}),
			FCanExecuteAction::CreateWeakLambda(this, [this]()
			{
				return IsValid(HostTool) && HostTool->CanHideWardrobe();
			}),
			FIsActionChecked::CreateWeakLambda(this, [this]()
			{
				return IsValid(HostTool) && HostTool->IsWardrobeHiddenByTool();
			}));
		// Esc in the viewport: the gesture, else the armed artwork, else the selection. Always ours (overrides a canvas mapping).
		ViewportCommands->UnmapAction(Commands.CancelGesture);
		ViewportCommands->MapAction(Commands.CancelGesture,
			FExecuteAction::CreateWeakLambda(this, [this]()
			{
				if (Gestures.IsValid())
				{
					Gestures->Cancel();
				}
			}),
			FCanExecuteAction::CreateWeakLambda(this, [this]()
			{
				return Gestures.IsValid() && IsValid(HostTool) && (Gestures->IsGestureActive() || (ViewModel.IsValid() && ViewModel->GetArmedArtwork()) || HostTool->GetSelectedLayer().IsValid());
			}));
	}
	else
	{
		UE_LOGF(LogCharacterTattooBuilderInteractiveTool, Warning, "The Tattoo Builder commands are not registered; the viewport keys only run the view-model's layer commands.");
	}

	// Keys = the active chords of the viewport commands, rebuilt when the user remaps one. The chord subscription owns the key target.
	KeyBehavior = NewObject<UKeyInputBehavior>(this);
	const TSharedRef<FCharacterTattooBuilderViewportKeys> Keys = MakeShared<FCharacterTattooBuilderViewportKeys>(ViewportCommands.ToSharedRef());
	Keys->InitializeBehavior(KeyBehavior);
	AddInputBehavior(KeyBehavior);
	ChordChangedHandle = FInputBindingManager::Get().RegisterUserDefinedChordChanged(FOnUserDefinedChordChanged::FDelegate::CreateWeakLambda(this,
		[this, Keys](const FUICommandInfo& InCommand)
		{
			if (InCommand.GetBindingContext() == FCharacterTattooBuilderCommands::ContextName && IsValid(KeyBehavior))
			{
				Keys->InitializeBehavior(KeyBehavior);
			}
		}));

	// Gallery drag onto the viewport (the gallery's drag source).
	const TWeakPtr<FCharacterTattooBuilderViewportGestures> WeakGestures = Gestures;
	ViewModel->SetViewportDropHandler([WeakGestures](const FVector2D& InScreenPosition, UTexture2D* InArtwork, FName InPresetId, bool bInCommit)
	{
		const TSharedPtr<FCharacterTattooBuilderViewportGestures> Pinned = WeakGestures.Pin();
		return Pinned.IsValid() && Pinned->HandleViewportDrop(InScreenPosition, InArtwork, InPresetId, bInCommit);
	});
}

void UCharacterTattooBuilderInteractiveTool::Shutdown(EToolShutdownType ShutdownType)
{
	// Viewport: cancel the gesture, restore overlay/LOD/outfit, drop the key target and the drop handler.
	if (Gestures.IsValid())
	{
		Gestures->Shutdown();
	}
	if (ChordChangedHandle.IsValid())
	{
		FInputBindingManager::Get().UnregisterUserDefinedChordChanged(ChordChangedHandle);
		ChordChangedHandle.Reset();
	}
	if (IsValid(KeyBehavior))
	{
		KeyBehavior->Initialize(nullptr, TArray<FKey>());
		KeyBehavior->ModifierCheckFunc = nullptr;
	}
	if (ViewModel.IsValid())
	{
		ViewModel->SetViewportDropHandler(nullptr);
	}
	if (IsValid(HostTool) && Gestures.IsValid() && HostTool->IsWardrobeHiddenByTool() != bWardrobeHiddenByToolAtStart)
	{
		FText Error;
		HostTool->SetWardrobeHidden(bWardrobeHiddenByToolAtStart, Error);
	}
	Gestures.Reset();
	ViewportCommands.Reset();

	if (IsValid(HostTool))
	{
		// A details-view drag that never finished: keep it (the canvas cancels its own gestures).
		if (HostTool->HasUncommittedChanges())
		{
			HostTool->Commit(LOCTEXT("EditTattooLayer", "Edit Tattoo Layer"));
		}
		HostTool->OnChanged.Remove(ModelChangedHandle);
	}
	ModelChangedHandle.Reset();
	if (ViewModel.IsValid())
	{
		ViewModel->OnModelSelectionChanged().RemoveAll(this);
		ViewModel.Reset();
	}
	HostTool = nullptr;

	Super::Shutdown(ShutdownType);
}

void UCharacterTattooBuilderInteractiveTool::OnPropertyModified(UObject* PropertySet, FProperty* Property)
{
	if (!IsValid(HostTool) || !IsValid(LayerProperties) || PropertySet != LayerProperties || !LayerProperties->Layer.Id.IsValid())
	{
		return;
	}

	// Guard so the model's OnChanged/OnCommitted broadcasts from the calls below don't bounce back into
	// HandleModelChanged and refresh the details view mid-edit.
	TGuardValue<bool> ApplyingPanelEditGuard(bApplyingPanelEdit, true);

	FText Error;
	FCharacterTattooBuilderLayer Committed;
	if (HostTool->GetLayer(LayerProperties->Layer.Id, Committed) && Committed.Kind != LayerProperties->Layer.Kind)
	{
		// A kind change rebuilds the placement of the other kind (ConvertLayer, its own undo entry); the rows change with the kind.
		if (!HostTool->ConvertLayer(Committed.Id, LayerProperties->Layer.Kind, Error) && ViewModel.IsValid())
		{
			ViewModel->ReportError(Error);
		}
		HostTool->GetLayer(Committed.Id, Committed);
		LayerProperties->Layer = MoveTemp(Committed);
		OnPropertyModifiedDirectlyByTool.Broadcast(LayerProperties);
		return;
	}

	if (!HostTool->PreviewLayer(LayerProperties->Layer, Error))
	{
		if (ViewModel.IsValid())
		{
			ViewModel->ReportError(Error);
		}
		// Refused final value of a spin drag: the interactive steps previewed into the working state, so drop them and show the
		// committed layer (otherwise the dangling preview folds into the next unrelated commit). Refused interactive steps keep the
		// last accepted preview, which the final value commits or cancels.
		if (!LayerProperties->bLastEditWasInteractive && HostTool->HasUncommittedChanges())
		{
			HostTool->CancelPreview();
		}
		// Refused value: show the model's layer again.
		FCharacterTattooBuilderLayer Current;
		if (HostTool->GetLayer(LayerProperties->Layer.Id, Current))
		{
			LayerProperties->Layer = MoveTemp(Current);
			if (!LayerProperties->bLastEditWasInteractive)
			{
				OnPropertyModifiedDirectlyByTool.Broadcast(LayerProperties);
			}
		}
		return;
	}

	if (!LayerProperties->bLastEditWasInteractive)
	{
		HostTool->Commit(LOCTEXT("EditTattooLayer", "Edit Tattoo Layer"));
	}
}

TSharedRef<SWidget> UCharacterTattooBuilderInteractiveTool::CreateToolPanel()
{
	if (!IsValid(HostTool) || !ViewModel.IsValid())
	{
		return SNew(STextBlock).Margin(8.f).AutoWrapText(true).Text(LOCTEXT("NoModel", "The tattoo tool is not available for this character."));
	}

	UE::CharacterEditToolsEditor::Tattoo::UIFactory::FUIContext Context;
	Context.Model = HostTool;
	Context.ViewModel = ViewModel;
	Context.CanvasPlacement = UE::CharacterEditInteractiveTools::Tattoo::Private::TattooCanvasPlacement;

	if (IsValid(LayerProperties))
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		FDetailsViewArgs Args;
		Args.bAllowSearch = false;
		Args.bHideSelectionTip = true;
		Args.bShowOptions = false;
		Args.bShowPropertyMatrixButton = false;
		Args.bShowObjectLabel = false;
		Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		Args.bShowScrollBar = false;
		const TSharedRef<IDetailsView> DetailsView = PropertyModule.CreateDetailView(Args);
		DetailsView->SetObject(LayerProperties);
		DetailsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateWeakLambda(this, [this](const FPropertyAndParent&)
		{
			return IsValid(LayerProperties) && LayerProperties->Layer.Id.IsValid();
		}));

		// Refresh the embedded view whenever the tool mirrors a model change into the property set.
		const TWeakPtr<IDetailsView> WeakDetails = DetailsView;
		OnPropertyModifiedDirectlyByTool.AddWeakLambda(this, [WeakDetails](UObject*)
		{
			if (const TSharedPtr<IDetailsView> Details = WeakDetails.Pin())
			{
				Details->ForceRefresh();
			}
		});
		Context.LayerDetails = DetailsView;
	}

	return UE::CharacterEditToolsEditor::Tattoo::UIFactory::MakePanel(Context);
}

void UCharacterTattooBuilderInteractiveTool::HandleModelChanged()
{
	// Ignore broadcasts caused by this tool's own details edits (the view is already current, and a refresh mid-drag
	// would tear down the active spin box). React to canvas/stack/script edits, selection changes and undo/redo.
	if (bApplyingPanelEdit || !IsValid(HostTool) || !IsValid(LayerProperties))
	{
		return;
	}

	FCharacterTattooBuilderLayer Selected;
	if (!HostTool->GetLayer(HostTool->GetSelectedLayer(), Selected))
	{
		// No selection: an empty layer (invalid Id) hides the details rows.
		Selected = FCharacterTattooBuilderLayer();
	}
	if (Selected == LayerProperties->Layer)
	{
		return;
	}
	// The details rows read their values live through property handles, so a value change (a viewport drag preview, a canvas
	// move) only needs the mirror. The rebuild (ForceRefresh of the panel's details view and of the mode toolkit's, ~6 ms each
	// update in the host) is for a change of rows: another layer, no layer, or another kind.
	const bool bRowsChange = Selected.Id != LayerProperties->Layer.Id || Selected.Kind != LayerProperties->Layer.Kind;
	LayerProperties->Layer = MoveTemp(Selected);
	if (bRowsChange)
	{
		OnPropertyModifiedDirectlyByTool.Broadcast(LayerProperties);
	}
}

// ---------------- Viewport: forwarded to the gestures ----------------

void UCharacterTattooBuilderInteractiveTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	Super::Render(RenderAPI);
	if (Gestures.IsValid())
	{
		Gestures->Render(RenderAPI);
	}
}

void UCharacterTattooBuilderInteractiveTool::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
{
	Super::DrawHUD(Canvas, RenderAPI);
	if (Gestures.IsValid())
	{
		Gestures->DrawHUD(Canvas, RenderAPI);
	}
}

void UCharacterTattooBuilderInteractiveTool::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);
	if (Gestures.IsValid())
	{
		Gestures->Tick(DeltaTime);
	}
}

FInputRayHit UCharacterTattooBuilderInteractiveTool::CanBeginClickDragSequence(const FInputDeviceRay& PressPos)
{
	return Gestures.IsValid() ? Gestures->CanBeginClickDrag(PressPos) : FInputRayHit();
}

void UCharacterTattooBuilderInteractiveTool::OnClickPress(const FInputDeviceRay& PressPos)
{
	if (Gestures.IsValid())
	{
		Gestures->OnPress(PressPos);
	}
}

void UCharacterTattooBuilderInteractiveTool::OnClickDrag(const FInputDeviceRay& DragPos)
{
	if (Gestures.IsValid())
	{
		Gestures->OnDrag(DragPos);
	}
}

void UCharacterTattooBuilderInteractiveTool::OnClickRelease(const FInputDeviceRay& ReleasePos)
{
	if (Gestures.IsValid())
	{
		Gestures->OnRelease(ReleasePos);
	}
}

void UCharacterTattooBuilderInteractiveTool::OnTerminateDragSequence()
{
	if (Gestures.IsValid())
	{
		Gestures->OnTerminate();
	}
}

FInputRayHit UCharacterTattooBuilderInteractiveTool::BeginHoverSequenceHitTest(const FInputDeviceRay& PressPos)
{
	return Gestures.IsValid() ? Gestures->BeginHoverHitTest(PressPos) : FInputRayHit();
}

void UCharacterTattooBuilderInteractiveTool::OnBeginHover(const FInputDeviceRay& DevicePos)
{
	if (Gestures.IsValid())
	{
		Gestures->OnBeginHover(DevicePos);
	}
}

bool UCharacterTattooBuilderInteractiveTool::OnUpdateHover(const FInputDeviceRay& DevicePos)
{
	return Gestures.IsValid() && Gestures->OnUpdateHover(DevicePos);
}

void UCharacterTattooBuilderInteractiveTool::OnEndHover()
{
	if (Gestures.IsValid())
	{
		Gestures->OnEndHover();
	}
}

void UCharacterTattooBuilderInteractiveTool::OnUpdateModifierState(int ModifierID, bool bIsOn)
{
	if (Gestures.IsValid())
	{
		Gestures->OnModifier(ModifierID, bIsOn);
	}
}

UCharacterEditTattooBuilderTool* UCharacterTattooBuilderInteractiveTool::GetHostTool() const
{
	return HostTool;
}

#undef LOCTEXT_NAMESPACE
