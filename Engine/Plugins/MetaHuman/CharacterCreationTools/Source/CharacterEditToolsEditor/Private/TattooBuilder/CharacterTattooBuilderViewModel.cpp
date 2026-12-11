// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderViewModel.h"

#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Input/Events.h"
#include "Misc/ConfigCacheIni.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderViewModel"


namespace UE::CharacterEditToolsEditor::Tattoo::Private
{
	static const TCHAR* const ShowLabelsKey = TEXT("ShowLabels");
	static const TCHAR* const ShowMeshKey = TEXT("ShowMesh");
	static const TCHAR* const SettingsSection = TEXT("TattooBuilder");
}

FCharacterTattooBuilderViewModel::FCharacterTattooBuilderViewModel(TNotNull<UCharacterEditTattooBuilderTool*> InModel)
	: Model(InModel)
	, LastSelection(InModel->GetSelectedLayer())
	, LastActiveSurface(InModel->GetActiveSurface())
{
	// Raw binding (a weak SP binding can't be made in the constructor): the destructor removes it through the stored handle.
	SelectionChangedHandle = InModel->OnSelectionChangedNative.AddRaw(this, &FCharacterTattooBuilderViewModel::HandleModelSelectionChanged);
}

FCharacterTattooBuilderViewModel::~FCharacterTattooBuilderViewModel()
{
	// Remove the raw binding whenever the model object still exists, even if it is already unreachable or being destroyed (Get()
	// returns null then, but its delegate would still call this deleted view-model). Once the object is gone, so is its delegate.
	if (UCharacterEditTattooBuilderTool* Tool = Model.GetEvenIfUnreachable())
	{
		Tool->OnSelectionChangedNative.Remove(SelectionChangedHandle);
	}
	SelectionChangedHandle.Reset();
}

void FCharacterTattooBuilderViewModel::HandleModelSelectionChanged(const FGuid& InLayerId, FName InActiveSurface)
{
	SyncFromModel();
}

UCharacterEditTattooBuilderTool* FCharacterTattooBuilderViewModel::GetModel() const
{
	return Model.Get();
}

const TCHAR* FCharacterTattooBuilderViewModel::GetSettingsSection()
{
	return UE::CharacterEditToolsEditor::Tattoo::Private::SettingsSection;
}

FCharacterTattooBuilderViewModel::EPlacementMode FCharacterTattooBuilderViewModel::GetPlacementMode() const
{
	return PlacementMode;
}

UTexture2D* FCharacterTattooBuilderViewModel::GetArmedArtwork() const
{
	return ArmedArtwork.Get();
}

FName FCharacterTattooBuilderViewModel::GetArmedPreset() const
{
	return ArmedPreset;
}

const FCharacterTattooBuilderViewModel::FViewportDropHandler& FCharacterTattooBuilderViewModel::GetViewportDropHandler() const
{
	return ViewportDropHandler;
}

void FCharacterTattooBuilderViewModel::SetViewportDropHandler(FViewportDropHandler InHandler)
{
	ViewportDropHandler = MoveTemp(InHandler);
}

bool FCharacterTattooBuilderViewModel::IsFootprintsShown() const
{
	return bShowFootprints;
}

void FCharacterTattooBuilderViewModel::SetFootprintsShown(bool bInShown)
{
	SetSessionToggle(bShowFootprints, bInShown);
}

bool FCharacterTattooBuilderViewModel::AreGuidesShown() const
{
	return bShowGuides;
}

void FCharacterTattooBuilderViewModel::SetGuidesShown(bool bInShown)
{
	SetSessionToggle(bShowGuides, bInShown);
}

bool FCharacterTattooBuilderViewModel::IsUVWireframeShown() const
{
	return bShowUVWireframe;
}

void FCharacterTattooBuilderViewModel::SetUVWireframeShown(bool bInShown)
{
	SetSessionToggle(bShowUVWireframe, bInShown);
}

void FCharacterTattooBuilderViewModel::SetSessionToggle(bool& InOutToggle, bool bInValue)
{
	if (InOutToggle == bInValue)
	{
		return;
	}
	InOutToggle = bInValue;
	ViewChangedDelegate.Broadcast();
}

bool FCharacterTattooBuilderViewModel::IsDragging() const
{
	return bDragging;
}

const FText& FCharacterTattooBuilderViewModel::GetLastError() const
{
	return LastError;
}

FSimpleMulticastDelegate& FCharacterTattooBuilderViewModel::OnPlacementChanged()
{
	return PlacementChangedDelegate;
}

FSimpleMulticastDelegate& FCharacterTattooBuilderViewModel::OnViewChanged()
{
	return ViewChangedDelegate;
}

FCharacterTattooBuilderViewModel::FOnModelSelectionChanged& FCharacterTattooBuilderViewModel::OnModelSelectionChanged()
{
	return ModelSelectionChangedDelegate;
}

FCharacterTattooBuilderViewModel::FCanvasView FCharacterTattooBuilderViewModel::GetView(FName InSurface) const
{
	const FCanvasView* View = Views.Find(InSurface);
	return View ? *View : FCanvasView();
}

void FCharacterTattooBuilderViewModel::SetView(FName InSurface, const FCanvasView& InView)
{
	const FVector2D Range = GetZoomRange();
	FCanvasView Clamped = InView;
	Clamped.Zoom = FMath::Clamp(Clamped.Zoom, static_cast<float>(Range.X), static_cast<float>(Range.Y));
	if (Clamped.Pan.ContainsNaN())
	{
		Clamped.Pan = FVector2D::ZeroVector;
	}

	FCanvasView& View = Views.FindOrAdd(InSurface);
	if (View == Clamped)
	{
		return;
	}
	View = Clamped;
	ViewChangedDelegate.Broadcast();
}

void FCharacterTattooBuilderViewModel::ResetView(FName InSurface)
{
	SetView(InSurface, FCanvasView());
}

const FCharacterTattooBuilderInputSettings& FCharacterTattooBuilderViewModel::GetInputSettings() const
{
	static const FCharacterTattooBuilderInputSettings Defaults;
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
	return Config ? Config->Input : Defaults;
}

FVector2D FCharacterTattooBuilderViewModel::GetZoomRange() const
{
	const FVector2f Range = GetInputSettings().CanvasZoomRange;
	if (!(Range.X > 0.f) || !(Range.Y >= Range.X) || Range.X > 1.f || Range.Y < 1.f)
	{
		// Unusable config values (IsDataValid reports them): the struct defaults.
		const FVector2f Defaults = FCharacterTattooBuilderInputSettings().CanvasZoomRange;
		return FVector2D(Defaults.X, Defaults.Y);
	}
	return FVector2D(Range.X, Range.Y);
}

double FCharacterTattooBuilderViewModel::GetZoomStep() const
{
	const float Step = GetInputSettings().CanvasZoomStep;
	return Step > 1.f ? Step : FCharacterTattooBuilderInputSettings().CanvasZoomStep;
}

double FCharacterTattooBuilderViewModel::GetRotateSnapDegrees() const
{
	const float Snap = GetInputSettings().RotateSnapDegrees;
	return Snap > 0.f ? Snap : FCharacterTattooBuilderInputSettings().RotateSnapDegrees;
}

bool FCharacterTattooBuilderViewModel::IsRotateSnapDown(const FInputEvent& InEvent) const
{
	return IsModifierDown(GetInputSettings().RotateSnapModifier, InEvent);
}

bool FCharacterTattooBuilderViewModel::IsAspectLockInvertDown(const FInputEvent& InEvent) const
{
	return IsModifierDown(GetInputSettings().AspectLockInvertModifier, InEvent);
}

bool FCharacterTattooBuilderViewModel::IsModifierDown(ECharacterTattooBuilderModifierKey InModifier, const FInputEvent& InEvent)
{
	switch (InModifier)
	{
		case ECharacterTattooBuilderModifierKey::Shift:
			return InEvent.IsShiftDown();
		case ECharacterTattooBuilderModifierKey::Control:
			return InEvent.IsControlDown();
		case ECharacterTattooBuilderModifierKey::Alt:
			return InEvent.IsAltDown();
		case ECharacterTattooBuilderModifierKey::Command:
			return InEvent.IsCommandDown();
		default:
			return false;
	}
}

FText FCharacterTattooBuilderViewModel::GetModifierDisplayName(ECharacterTattooBuilderModifierKey InModifier)
{
	return StaticEnum<ECharacterTattooBuilderModifierKey>()->GetDisplayNameTextByValue(static_cast<int64>(InModifier));
}

FText FCharacterTattooBuilderViewModel::GetCanvasHint() const
{
	const FCharacterTattooBuilderInputSettings& Input = GetInputSettings();
	TArray<FText> Parts;
	Parts.Add(LOCTEXT("HintMove", "Drag to move"));
	Parts.Add(LOCTEXT("HintHandles", "Handles to transform"));
	const ECharacterTattooBuilderModifierKey Lock = Input.AspectLockInvertModifier;
	const ECharacterTattooBuilderModifierKey Snap = Input.RotateSnapModifier;
	if (Lock == Snap && Lock != ECharacterTattooBuilderModifierKey::None)
	{
		Parts.Add(FText::Format(LOCTEXT("HintLockSnap", "{0} flips lock / snaps"), GetModifierDisplayName(Lock)));
	}
	else
	{
		if (Lock != ECharacterTattooBuilderModifierKey::None)
		{
			Parts.Add(FText::Format(LOCTEXT("HintLock", "{0} flips lock"), GetModifierDisplayName(Lock)));
		}
		if (Snap != ECharacterTattooBuilderModifierKey::None)
		{
			Parts.Add(FText::Format(LOCTEXT("HintSnap", "{0} snaps"), GetModifierDisplayName(Snap)));
		}
	}
	if (Input.PanHoldKey.IsValid())
	{
		Parts.Add(FText::Format(LOCTEXT("HintPanHold", "{0} + drag to pan"), Input.PanHoldKey.GetDisplayName(/*bLongDisplayName*/ false)));
	}
	else if (Input.PanButton.IsValid())
	{
		Parts.Add(FText::Format(LOCTEXT("HintPanButton", "{0} to pan"), Input.PanButton.GetDisplayName(/*bLongDisplayName*/ false)));
	}
	return FText::Join(LOCTEXT("HintSeparator", " · "), Parts);
}

void FCharacterTattooBuilderViewModel::MapLayerCommands(const TSharedRef<FUICommandList>& InCommandList)
{
	const FCharacterTattooBuilderCommands& Commands = FCharacterTattooBuilderCommands::Get();
	const FCanExecuteAction CanExecute = FCanExecuteAction::CreateSP(this, &FCharacterTattooBuilderViewModel::CanRunLayerCommands);
	InCommandList->MapAction(Commands.DeleteLayer, FExecuteAction::CreateSP(this, &FCharacterTattooBuilderViewModel::DeleteSelectedLayer), CanExecute);
	InCommandList->MapAction(Commands.DuplicateLayer, FExecuteAction::CreateSP(this, &FCharacterTattooBuilderViewModel::DuplicateSelectedLayer), CanExecute);
}

bool FCharacterTattooBuilderViewModel::CanRunLayerCommands() const
{
	if (!Model.IsValid() || bDragging)
	{
		return false;
	}
	if (FSlateApplication::IsInitialized())
	{
		if (const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget())
		{
			const FName Type = Focused->GetType();
			if (Type == TEXT("SEditableText") || Type == TEXT("SMultiLineEditableText") || Type == TEXT("SEditableTextBox"))
			{
				return false;
			}
		}
	}
	return true;
}

void FCharacterTattooBuilderViewModel::DeleteSelectedLayer()
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return;
	}
	const FGuid Selected = Tool->GetSelectedLayer();
	FText Error;
	if (Selected.IsValid() && !Tool->RemoveLayer(Selected, Error))
	{
		ReportError(Error);
	}
	SyncFromModel();
}

void FCharacterTattooBuilderViewModel::DuplicateSelectedLayer()
{
	UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return;
	}
	const FGuid Selected = Tool->GetSelectedLayer();
	if (Selected.IsValid())
	{
		FText Error;
		const FGuid Copy = Tool->DuplicateLayer(Selected, Error);
		if (!Copy.IsValid())
		{
			ReportError(Error);
		}
		else if (Tool->GetSelectedLayer() != Copy && !Tool->SetSelectedLayer(Copy, Error))
		{
			ReportError(Error);
		}
	}
	SyncFromModel();
}

void FCharacterTattooBuilderViewModel::SetPlacementMode(EPlacementMode InMode)
{
	const bool bDisarm = InMode != EPlacementMode::Viewport && (ArmedArtwork != nullptr || !ArmedPreset.IsNone());
	if (PlacementMode == InMode && !bDisarm)
	{
		return;
	}
	PlacementMode = InMode;
	if (bDisarm)
	{
		ArmedArtwork = nullptr;
		ArmedPreset = NAME_None;
	}
	PlacementChangedDelegate.Broadcast();
}

void FCharacterTattooBuilderViewModel::SetArmedArtwork(UTexture2D* InArtwork, FName InPresetId)
{
	const FName NewPreset = InArtwork ? InPresetId : FName();
	if (ArmedArtwork.Get() == InArtwork && ArmedPreset == NewPreset)
	{
		return;
	}
	ArmedArtwork = InArtwork;
	ArmedPreset = NewPreset;
	PlacementChangedDelegate.Broadcast();
}

void FCharacterTattooBuilderViewModel::MapTransformCommands(const TSharedRef<FUICommandList>& InCommandList)
{
	const FCharacterTattooBuilderCommands& Commands = FCharacterTattooBuilderCommands::Get();

	// W/S/A/D: one ScaleLayer/RotateLayer commit on the selected layer (UV or stamp), steps from the model config's Viewport.
	// The model owns the clamps; A/D turn the layer left/right as seen (UV degrees are clockwise on the canvas, stamp degrees CCW in the projector frame).
	auto Transform = [this](bool bInScale, float InSign)
	{
		UCharacterEditTattooBuilderTool* Tool = Model.Get();
		if (!Tool || !Tool->GetSelectedLayer().IsValid())
		{
			return;
		}
		const UCharacterTattooBuilderConfig* Config = Tool->GetConfig();
		const FCharacterTattooBuilderViewportSettings Defaults;
		const FCharacterTattooBuilderViewportSettings& Viewport = Config ? Config->Viewport : Defaults;
		FText Error;
		bool bDone = false;
		if (bInScale)
		{
			const float Factor = Viewport.KeyboardResizeFactor > 1.f ? Viewport.KeyboardResizeFactor : Defaults.KeyboardResizeFactor;
			bDone = Tool->ScaleLayer(Tool->GetSelectedLayer(), InSign > 0.f ? Factor : 1.f / Factor, Error);
		}
		else
		{
			const float Degrees = Viewport.KeyboardRotateDegrees > 0.f ? Viewport.KeyboardRotateDegrees : Defaults.KeyboardRotateDegrees;
			// Left (InSign > 0) turns the layer left as seen: stamp degrees increase counter-clockwise in the projector frame,
			// while UV degrees decrease for clockwise rotation on the canvas.
			FCharacterTattooBuilderLayer Layer;
			const bool bUV = Tool->GetLayer(Tool->GetSelectedLayer(), Layer) && Layer.Kind == ECharacterTattooBuilderLayerKind::UV;
			bDone = Tool->RotateLayer(Tool->GetSelectedLayer(), (bUV ? -InSign : InSign) * Degrees, Error);
		}
		ReportError(bDone ? FText::GetEmpty() : Error);
	};
	const FCanExecuteAction CanTransform = FCanExecuteAction::CreateSPLambda(this, [this]()
		{
			const UCharacterEditTattooBuilderTool* Tool = Model.Get();
			return Tool && Tool->GetSelectedLayer().IsValid() && CanRunLayerCommands();
		});
	InCommandList->MapAction(Commands.GrowLayer, FExecuteAction::CreateSPLambda(this, [Transform]()
		{
			Transform(true, 1.f);
		}), CanTransform);
	InCommandList->MapAction(Commands.ShrinkLayer, FExecuteAction::CreateSPLambda(this, [Transform]()
		{
			Transform(true, -1.f);
		}), CanTransform);
	InCommandList->MapAction(Commands.RotateLayerLeft, FExecuteAction::CreateSPLambda(this, [Transform]()
		{
			Transform(false, 1.f);
		}), CanTransform);
	InCommandList->MapAction(Commands.RotateLayerRight, FExecuteAction::CreateSPLambda(this, [Transform]()
		{
			Transform(false, -1.f);
		}), CanTransform);

	// Hide outfit: a session request through the model (not saved, not undone); enabled when the config allows it and the host
	// has something to hide, or while the outfit is hidden.
	InCommandList->MapAction(Commands.ToggleHideOutfit,
		FExecuteAction::CreateSPLambda(this, [this]()
			{
				UCharacterEditTattooBuilderTool* Tool = Model.Get();
				FText Error;
				// The tool's own request, never another requester's.
				if (Tool && !Tool->SetWardrobeHidden(!Tool->IsWardrobeHiddenByTool(), Error))
				{
					ReportError(Error);
				}
				ViewChangedDelegate.Broadcast();
			}),
		FCanExecuteAction::CreateSPLambda(this, [this]()
			{
				const UCharacterEditTattooBuilderTool* Tool = Model.Get();
				const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
				// Showing the outfit again is always allowed (the config may forbid hiding while it is hidden).
				return Tool && (Tool->IsWardrobeHiddenByTool() || ((!Config || Config->Viewport.bAllowHideOutfit) && Tool->CanHideWardrobe()));
			}),
		FIsActionChecked::CreateSPLambda(this, [this]()
			{
				const UCharacterEditTattooBuilderTool* Tool = Model.Get();
				return Tool && Tool->IsWardrobeHiddenByTool();
			}));

	InCommandList->MapAction(Commands.ToggleFootprints,
		FExecuteAction::CreateSPLambda(this, [this]()
			{
				SetFootprintsShown(!bShowFootprints);
			}),
		FCanExecuteAction(),
		FIsActionChecked::CreateSPLambda(this, [this]()
			{
				return bShowFootprints;
			}));
}

void FCharacterTattooBuilderViewModel::MapMoveCommands(const TSharedRef<FUICommandList>& InCommandList)
{
	const FCharacterTattooBuilderCommands& Commands = FCharacterTattooBuilderCommands::Get();

	// Arrows: one NudgeLayer commit on the selected layer as seen; the step follows the layer kind (atlas units or cm on the skin).
	auto Move = [this](const FVector2D& InDirection)
	{
		UCharacterEditTattooBuilderTool* Tool = Model.Get();
		FCharacterTattooBuilderLayer Layer;
		if (!Tool || !Tool->GetLayer(Tool->GetSelectedLayer(), Layer))
		{
			return;
		}
		const UCharacterTattooBuilderConfig* Config = Tool->GetConfig();
		const FCharacterTattooBuilderViewportSettings Defaults;
		const FCharacterTattooBuilderViewportSettings& Viewport = Config ? Config->Viewport : Defaults;
		const bool bUV = Layer.Kind == ECharacterTattooBuilderLayerKind::UV;
		const float Step = bUV ? Viewport.KeyboardMoveUVStep : Viewport.KeyboardMoveStampCm;
		const float DefaultStep = bUV ? Defaults.KeyboardMoveUVStep : Defaults.KeyboardMoveStampCm;
		FText Error;
		const bool bDone = Tool->NudgeLayer(Layer.Id, InDirection * (Step > 0.f ? Step : DefaultStep), Error);
		ReportError(bDone ? FText::GetEmpty() : Error);
	};
	const FCanExecuteAction CanMove = FCanExecuteAction::CreateSPLambda(this, [this]()
		{
			const UCharacterEditTattooBuilderTool* Tool = Model.Get();
			return Tool && Tool->GetSelectedLayer().IsValid() && CanRunLayerCommands();
		});
	InCommandList->MapAction(Commands.MoveLayerUp, FExecuteAction::CreateSPLambda(this, [Move]()
		{
			Move(FVector2D(0.0, 1.0));
		}), CanMove);
	InCommandList->MapAction(Commands.MoveLayerDown, FExecuteAction::CreateSPLambda(this, [Move]()
		{
			Move(FVector2D(0.0, -1.0));
		}), CanMove);
	InCommandList->MapAction(Commands.MoveLayerLeft, FExecuteAction::CreateSPLambda(this, [Move]()
		{
			Move(FVector2D(-1.0, 0.0));
		}), CanMove);
	InCommandList->MapAction(Commands.MoveLayerRight, FExecuteAction::CreateSPLambda(this, [Move]()
		{
			Move(FVector2D(1.0, 0.0));
		}), CanMove);
}

void FCharacterTattooBuilderViewModel::SetDragging(bool bInDragging)
{
	bDragging = bInDragging;
}

void FCharacterTattooBuilderViewModel::ReportError(const FText& InError)
{
	LastError = InError;
}

void FCharacterTattooBuilderViewModel::SyncFromModel()
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool)
	{
		return;
	}

	const FGuid Selection = Tool->GetSelectedLayer();
	const FName ActiveSurface = Tool->GetActiveSurface();
	if (Selection != LastSelection || ActiveSurface != LastActiveSurface)
	{
		LastSelection = Selection;
		LastActiveSurface = ActiveSurface;
		ModelSelectionChangedDelegate.Broadcast(Selection, ActiveSurface);
	}
}

bool FCharacterTattooBuilderViewModel::GetToggle(const TCHAR* InPrefix, FName InSurface, bool bInDefault) const
{
	const FString Key = FString::Printf(TEXT("%s.%s"), InPrefix, *InSurface.ToString());
	if (const bool* Cached = Toggles.Find(Key))
	{
		return *Cached;
	}
	bool bValue = bInDefault;
	if (GConfig)
	{
		GConfig->GetBool(GetSettingsSection(), *Key, bValue, GEditorPerProjectIni);
	}
	Toggles.Add(Key, bValue);
	return bValue;
}

void FCharacterTattooBuilderViewModel::SetToggle(const TCHAR* InPrefix, FName InSurface, bool bInValue)
{
	const FString Key = FString::Printf(TEXT("%s.%s"), InPrefix, *InSurface.ToString());
	if (const bool* Cached = Toggles.Find(Key); Cached && *Cached == bInValue)
	{
		return;
	}
	Toggles.Add(Key, bInValue);
	if (GConfig)
	{
		GConfig->SetBool(GetSettingsSection(), *Key, bInValue, GEditorPerProjectIni);
	}
	ViewChangedDelegate.Broadcast();
}

bool FCharacterTattooBuilderViewModel::IsLabelsShown(FName InSurface) const
{
	return GetToggle(UE::CharacterEditToolsEditor::Tattoo::Private::ShowLabelsKey, InSurface, /*bInDefault*/ true);
}

void FCharacterTattooBuilderViewModel::SetLabelsShown(FName InSurface, bool bInShown)
{
	SetToggle(UE::CharacterEditToolsEditor::Tattoo::Private::ShowLabelsKey, InSurface, bInShown);
}

bool FCharacterTattooBuilderViewModel::IsMeshShown(FName InSurface) const
{
	return GetToggle(UE::CharacterEditToolsEditor::Tattoo::Private::ShowMeshKey, InSurface, /*bInDefault*/ false);
}

void FCharacterTattooBuilderViewModel::SetMeshShown(FName InSurface, bool bInShown)
{
	SetToggle(UE::CharacterEditToolsEditor::Tattoo::Private::ShowMeshKey, InSurface, bInShown);
}

FName FCharacterTattooBuilderViewModel::GetBodyId() const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	return Tool ? Tool->GetBodyId() : NAME_None;
}

const UCharacterTattooBuilderSurfaceData* FCharacterTattooBuilderViewModel::FindSurfaceData(FName InSurface, FName InBodyKey) const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
	const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(InSurface) : nullptr;
	return Surface ? Surface->SurfaceData.FindRef(InBodyKey).Get() : nullptr;
}

const UCharacterTattooBuilderSurfaceData* FCharacterTattooBuilderViewModel::GetBodySurfaceData(FName InSurface) const
{
	const FName BodyId = GetBodyId();
	if (const UCharacterTattooBuilderSurfaceData* Data = FindSurfaceData(InSurface, BodyId))
	{
		return Data;
	}
	return BodyId.IsNone() ? nullptr : FindSurfaceData(InSurface, NAME_None);
}

const UCharacterTattooBuilderSurfaceData* FCharacterTattooBuilderViewModel::GetSurfaceData(FName InSurface) const
{
	if (const UCharacterTattooBuilderSurfaceData* Data = GetBodySurfaceData(InSurface))
	{
		return Data;
	}
	// Layout-wide data (guide edges, authoring triangles) is the same for every body of a layout: any entry will do.
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
	const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(InSurface) : nullptr;
	if (Surface)
	{
		for (const TPair<FName, TObjectPtr<UCharacterTattooBuilderSurfaceData>>& Pair : Surface->SurfaceData)
		{
			if (Pair.Value)
			{
				return Pair.Value;
			}
		}
	}
	return nullptr;
}

UTexture2D* FCharacterTattooBuilderViewModel::GetGuideTexture(FName InSurface) const
{
	if (const TObjectPtr<UTexture2D>* Cached = GuideTextures.Find(InSurface))
	{
		return Cached->Get();
	}
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const UCharacterTattooBuilderConfig* Config = Tool ? Tool->GetConfig() : nullptr;
	const FCharacterTattooBuilderSurfaceConfig* Surface = Config ? Config->FindSurface(InSurface) : nullptr;
	if (!Surface)
	{
		return nullptr;
	}
	// The canvas shows the first guide. One synchronous load per surface (small editor-only guide textures), held by the view-model.
	const FCharacterTattooBuilderGuideTexture* Guide = Surface->GuideTextures.IsEmpty() ? nullptr : &Surface->GuideTextures[0];
	UTexture2D* Texture = Guide && !Guide->Texture.IsNull() ? Guide->Texture.LoadSynchronous() : nullptr;
	GuideTextures.Add(InSurface, Texture);
	return Texture;
}

FText FCharacterTattooBuilderViewModel::GetLayerIssueText(const FGuid& InLayerId) const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	if (!Tool || !InLayerId.IsValid())
	{
		return FText::GetEmpty();
	}
	const FCharacterTattooBuilderLayerIssue Issue = Tool->GetLayerIssue(InLayerId);
	return Issue.Issue == ECharacterTattooBuilderLayerIssueReason::None ? FText::GetEmpty() : Issue.Message;
}

FText FCharacterTattooBuilderViewModel::GetLayerIssuesStatusText() const
{
	const UCharacterEditTattooBuilderTool* Tool = Model.Get();
	const int32 Count = Tool ? Tool->GetLayerIssues().Num() : 0;
	if (Count == 0)
	{
		return FText::GetEmpty();
	}
	return FText::Format(LOCTEXT("LayersNotShown", "{0} {0}|plural(one=layer,other=layers) not shown on body '{1}' (see layer warnings)"),
		FText::AsNumber(Count), FText::FromName(GetBodyId()));
}

void FCharacterTattooBuilderViewModel::AddReferencedObjects(FReferenceCollector& Collector)
{
	for (TPair<FName, TObjectPtr<UTexture2D>>& Pair : GuideTextures)
	{
		Collector.AddReferencedObject(Pair.Value);
	}
	Collector.AddReferencedObject(ArmedArtwork);
}

FString FCharacterTattooBuilderViewModel::GetReferencerName() const
{
	return TEXT("FCharacterTattooBuilderViewModel");
}

#undef LOCTEXT_NAMESPACE
