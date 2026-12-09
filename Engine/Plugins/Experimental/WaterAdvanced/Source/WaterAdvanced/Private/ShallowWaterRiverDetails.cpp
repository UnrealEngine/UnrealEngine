// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR
#include "ShallowWaterRiverDetails.h"
#include "PropertyHandle.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyCustomizationHelpers.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Misc/MessageDialog.h"
#include "PropertyEditorModule.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "GameDelegates.h"
#include "IAssetTools.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "ShallowWaterRiverActor.h"
#include "EditorModeManager.h"
#include "Editor.h"
#include "ScopedTransaction.h"
#include "Engine/World.h"
#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "ShallowWaterRiverDetails"

TSharedRef<IDetailCustomization> FShallowWaterRiverDetails::MakeInstance()
{
	return MakeShareable(new FShallowWaterRiverDetails);
}

FShallowWaterRiverDetails::~FShallowWaterRiverDetails()
{
	/*
	if (GEngine)
	{
		GEngine->OnWorldDestroyed().RemoveAll(this);
	}

	FGameDelegates::Get().GetEndPlayMapDelegate().RemoveAll(this);
	*/
}

void FShallowWaterRiverDetails::OnPiEEnd()
{
	UE_LOGF(LogTemp, Log, "onPieEnd");
	if (Component.IsValid())
	{
		if (Component->GetOutermost()->HasAnyPackageFlags(PKG_PlayInEditor))
		{
			UE_LOGF(LogTemp, Log, "onPieEnd - has package flags");
			UWorld* TheWorld = UWorld::FindWorldInPackage(Component->GetOutermost());
			if (TheWorld)
			{
				OnWorldDestroyed(TheWorld);
			}
		}
	}
}

void FShallowWaterRiverDetails::OnWorldDestroyed(class UWorld* InWorld)
{
	// We have to clear out any temp data interfaces that were bound to the component's package when the world goes away or otherwise
	// we'll report GC leaks..
	if (Component.IsValid())
	{
		if (Component->GetWorld() == InWorld)
		{
			UE_LOGF(LogTemp, Log, "OnWorldDestroyed - matched up");
			Builder = nullptr;
		}
	}
}

void FShallowWaterRiverDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	FPropertyEditorModule& PropertyModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");

	Builder = &DetailBuilder;

	// Cache the component being customized so the button/property enable-states can query paint mode.
	{
		TArray<TWeakObjectPtr<UObject>> Customized;
		DetailBuilder.GetObjectsBeingCustomized(Customized);
		for (const TWeakObjectPtr<UObject>& Obj : Customized)
		{
			if (UShallowWaterRiverComponent* Comp = Cast<UShallowWaterRiverComponent>(Obj.Get()))
			{
				Component = Comp;
				break;
			}
		}
	}

	// Grey out Render State while painting (switching it tears down the live preview swap).
	{
		TSharedRef<IPropertyHandle> RenderStateHandle = DetailBuilder.GetProperty(
			GET_MEMBER_NAME_CHECKED(UShallowWaterRiverComponent, RenderState));
		// EditDefaultProperty can return null if the row isn't in the default layout (hidden/customized away).
		if (IDetailPropertyRow* RenderStateRow = DetailBuilder.EditDefaultProperty(RenderStateHandle))
		{
			RenderStateRow->IsEnabled(TAttribute<bool>::CreateSP(this, &FShallowWaterRiverDetails::IsNotPainting));
		}
	}

	static const FName ParamUtilitiesName = TEXT("ShallowWaterRiverComponent_Utilities");
	IDetailCategoryBuilder& CustomCategory = DetailBuilder.EditCategory(ParamUtilitiesName, LOCTEXT("ParamUtilsCategoryName", "Utilities"), ECategoryPriority::Important);

	CustomCategory.AddCustomRow(FText::GetEmpty())
		.WholeRowContent()
		.HAlign(HAlign_Left)
		[
			SNew(SBox)
			.MaxDesiredWidth(420.f)
			[
				SNew(SUniformGridPanel)
				.SlotPadding(2.0f)
				.MinDesiredSlotWidth(120.f)
				+ SUniformGridPanel::Slot(0, 0)
				[
					SNew(SButton)
					.OnClicked(this, &FShallowWaterRiverDetails::OnResetSelectedSystem)
					.ToolTipText(LOCTEXT("ResetSystemButtonTooltip", "Resets the river system."))
					.HAlign(HAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ResetSystemButton", "Reset"))
					]
				]
				+ SUniformGridPanel::Slot(1, 0)
				[
					SNew(SButton)
					.OnClicked(this, &FShallowWaterRiverDetails::OnBakeSelectedSystem)
					.IsEnabled(this, &FShallowWaterRiverDetails::CanBake)
					.ButtonColorAndOpacity(this, &FShallowWaterRiverDetails::GetBakeButtonColor)
					.ToolTipText(this, &FShallowWaterRiverDetails::GetBakeButtonToolTip)
					.HAlign(HAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("BakeSystemButton", "Bake"))
					]
				]
				+ SUniformGridPanel::Slot(2, 0)
				[
					SNew(SButton)
					.OnClicked(this, &FShallowWaterRiverDetails::OnPaintInputs)
					.ToolTipText(LOCTEXT("PaintInputsButtonTooltip", "Toggle the Water Input Paint mode to paint sim/material input textures on the water bodies."))
					.HAlign(HAlign_Center)
					[
						SNew(STextBlock)
						.Text(this, &FShallowWaterRiverDetails::GetPaintButtonText)
					]
				]
			]
		];
}

FReply FShallowWaterRiverDetails::OnPaintInputs()
{
	// Toggle the editor mode by ID (defined in WaterAdvancedEditor's UWaterInputPaintEdMode).
	// Decoupled by name so this runtime-module customization needn't depend on the editor module.
	// Deactivating runs the tool's Shutdown, which restores the water materials and bakes the canvases.
	static const FEditorModeID WaterInputPaintModeId = TEXT("EM_WaterInputPaint");
	if (GLevelEditorModeTools().IsModeActive(WaterInputPaintModeId))
	{
		GLevelEditorModeTools().DeactivateMode(WaterInputPaintModeId);
		return FReply::Handled();
	}

	// The tool builder resolves its target river from the actor selection and won't build without one,
	// leaving the mode active with no tool - the button flips but nothing paints. This panel outlives the
	// selection (property edits that reregister components, level instance streaming, a viewport click), so
	// select the river the button belongs to rather than trusting whatever is selected.
	UShallowWaterRiverComponent* RiverComponent = Component.Get();
	AActor* RiverActor = (RiverComponent != nullptr) ? RiverComponent->GetOwner() : nullptr;
	if (RiverActor != nullptr)
	{
		// bSelectEvenIfHidden: the debug render states hide the river's water bodies.
		GEditor->SelectNone(/*bNoteSelectionChange=*/false, /*bDeselectBSPSurfs=*/true);
		GEditor->SelectActor(RiverActor, /*bInSelected=*/true, /*bNotify=*/false, /*bSelectEvenIfHidden=*/true);
	}

	GLevelEditorModeTools().ActivateMode(WaterInputPaintModeId);

	if (RiverActor != nullptr)
	{
		// Deferred to last: the broadcast rebuilds this panel, destroying this customization.
		GEditor->NoteSelectionChange();
	}
	return FReply::Handled();
}

FText FShallowWaterRiverDetails::GetPaintButtonText() const
{
	return IsNotPainting()
		? LOCTEXT("PaintInputsButton", "Paint Inputs")
		: LOCTEXT("StopPaintingButton", "Stop Painting");
}

bool FShallowWaterRiverDetails::IsNotPainting() const
{
	// Use the editor mode's active state - the same authoritative signal OnPaintInputs() toggles - rather
	// than the per-component bInputPaintPreviewActive flag. With multiple rivers selected, the tool targets
	// the first selected river (which may differ from this customized Component), so the per-component flag
	// could report the wrong river and make the button label / Bake enable-state lie. The mode being active
	// is the true "are we painting" signal regardless of which river the tool latched onto.
	static const FEditorModeID WaterInputPaintModeId = TEXT("EM_WaterInputPaint");
	return !GLevelEditorModeTools().IsModeActive(WaterInputPaintModeId);
}

bool FShallowWaterRiverDetails::CanBake() const
{
	// Stays permissive when the component can't be resolved: a wrongly-greyed button is worse than an enabled
	// one, and Bake() rejects a river that is not in a live sim state itself regardless of what the UI allows.
	const UShallowWaterRiverComponent* RiverComponent = Component.Get();
	return IsNotPainting()
		&& (RiverComponent == nullptr || RiverComponent->IsLiveSimRenderState());
}

/** Null-tolerant wrapper: the customized component can be gone while the panel is still being polled. */
static bool IsConvergenceMonitorActive(const UShallowWaterRiverComponent* RiverComponent)
{
	return RiverComponent != nullptr && RiverComponent->IsConvergenceMonitorActive();
}

FSlateColor FShallowWaterRiverDetails::GetBakeButtonColor() const
{
	const UShallowWaterRiverComponent* RiverComponent = Component.Get();
	if (!IsConvergenceMonitorActive(RiverComponent))
	{
		return FLinearColor::White;
	}

	return RiverComponent->bConverged ? FStyleColors::AccentGreen : FStyleColors::AccentRed;
}

FText FShallowWaterRiverDetails::GetBakeButtonToolTip() const
{
	const UShallowWaterRiverComponent* RiverComponent = Component.Get();
	if (!IsConvergenceMonitorActive(RiverComponent))
	{
		return LOCTEXT("BakeSystemButtonTooltip", "Bakes the river system and switches the Render State to Water Component With Baked Sim. Requires a live sim render state. Disabled while painting inputs.");
	}

	return RiverComponent->bConverged
		? LOCTEXT("BakeSystemButtonTooltipConverged", "Bakes the river system. The simulation has converged and is ready to bake.")
		: LOCTEXT("BakeSystemButtonTooltipNotConverged", "Bakes the river system. The simulation has not converged yet; baking now captures a transient state.");
}

/** The live render state Reset should land in, per the river's Reset Uses Waterbody Rendering flag. */
static EShallowWaterRenderState ResetRenderStateFor(const UShallowWaterRiverComponent* RiverComponent)
{
	return (RiverComponent != nullptr && RiverComponent->bResetUsesWaterbodyRendering)
		? EShallowWaterRenderState::WaterComponentWithLiveSim
		: EShallowWaterRenderState::LiveSim;
}

FReply FShallowWaterRiverDetails::OnResetSelectedSystem()
{
	if (!Builder)
		return FReply::Handled();

	// If we're painting, leave paint mode first. Deactivating the EdMode runs the tool's Shutdown,
	// which restores the water materials and bakes the painted canvases - then the reset below runs the sim.
	static const FEditorModeID WaterInputPaintModeId = TEXT("EM_WaterInputPaint");
	if (GLevelEditorModeTools().IsModeActive(WaterInputPaintModeId))
	{
		GLevelEditorModeTools().DeactivateMode(WaterInputPaintModeId);
	}

	// Opened after leaving paint mode so the canvas bake above stays out of the undo. Undo only has to restore
	// RenderState; PostEditUndo() rebuilds the simulation from it.
	const FScopedTransaction Transaction(LOCTEXT("ResetRiverSimulationTransaction", "Reset River Simulation"));

	const TArray< TWeakObjectPtr<UObject> >& SelectedObjects = Builder->GetSelectedObjects();

	for (int32 Idx = 0; Idx < SelectedObjects.Num(); ++Idx)
	{
		if (SelectedObjects[Idx].IsValid())
		{
			if (AActor* Actor = Cast<AActor>(SelectedObjects[Idx].Get()))
			{
				for (UActorComponent* AC : Actor->GetComponents())
				{
					if (AC)
					{
						if (UShallowWaterRiverComponent* ShallowWaterComponent = Cast<UShallowWaterRiverComponent>(AC))
						{
							ShallowWaterComponent->Modify();
							ShallowWaterComponent->RenderState = ResetRenderStateFor(ShallowWaterComponent);
							ShallowWaterComponent->Rebuild();
							ShallowWaterComponent->UpdateRenderState();	
							ShallowWaterComponent->ReregisterComponent();
						}
					}
				}
			}
			else if (UShallowWaterRiverComponent* ShallowWaterComponent = Cast<UShallowWaterRiverComponent>(SelectedObjects[Idx].Get()))
			{
				// Rebuild() before UpdateRenderState(), matching the actor branch above: UpdateRenderState()
				// binds the simulation's render targets into the water body MIDs, and only Rebuild() creates
				// them. The other order leaves the MIDs holding nulls with nothing to re-bind them.
				ShallowWaterComponent->Modify();
				ShallowWaterComponent->RenderState = ResetRenderStateFor(ShallowWaterComponent);
				ShallowWaterComponent->Rebuild();
				ShallowWaterComponent->UpdateRenderState();
				ShallowWaterComponent->ReregisterComponent();
			}
			
		}
	}

	return FReply::Handled();
}

FReply FShallowWaterRiverDetails::OnBakeSelectedSystem()
{
	if (!Builder)
		return FReply::Handled();

	const TArray< TWeakObjectPtr<UObject> >& SelectedObjects = Builder->GetSelectedObjects();

	// Weak: the confirmation dialog below pumps the editor before anything is baked.
	TArray<TWeakObjectPtr<UShallowWaterRiverComponent>> ComponentsToBake;
	for (int32 Idx = 0; Idx < SelectedObjects.Num(); ++Idx)
	{
		if (SelectedObjects[Idx].IsValid())
		{
			if (AActor* Actor = Cast<AActor>(SelectedObjects[Idx].Get()))
			{
				for (UActorComponent* AC : Actor->GetComponents())
				{
					if (AC)
					{
						if (UShallowWaterRiverComponent* ShallowWaterComponent = Cast<UShallowWaterRiverComponent>(AC))
						{
							ComponentsToBake.Add(ShallowWaterComponent);
							break;
						}
					}
				}
			}
			else if (UShallowWaterRiverComponent* ShallowWaterComponent = Cast<UShallowWaterRiverComponent>(SelectedObjects[Idx].Get()))
			{
				ComponentsToBake.Add(ShallowWaterComponent);
			}
		}
	}

	int32 NumUnconverged = 0;
	for (const TWeakObjectPtr<UShallowWaterRiverComponent>& WeakComponent : ComponentsToBake)
	{
		const UShallowWaterRiverComponent* ShallowWaterComponent = WeakComponent.Get();
		if (IsConvergenceMonitorActive(ShallowWaterComponent) && !ShallowWaterComponent->bConverged)
		{
			++NumUnconverged;
		}
	}

	if (NumUnconverged > 0)
	{
		FText Message;
		if (ComponentsToBake.Num() == 1)
		{
			const UShallowWaterRiverComponent* ShallowWaterComponent = ComponentsToBake[0].Get();
			Message = FText::Format(
				LOCTEXT("BakeUnconvergedSingle", "The river simulation has not converged yet (velocity residual {0} cm/s^2, depth residual {1} cm/s). Baking now captures a transient state.\n\nBake anyway?"),
				FText::AsNumber(ShallowWaterComponent->ConvergenceVelocityResidual),
				FText::AsNumber(ShallowWaterComponent->ConvergenceDepthResidual));
		}
		else
		{
			Message = FText::Format(
				LOCTEXT("BakeUnconvergedMulti", "{0} of {1} selected river simulations have not converged yet. Baking now captures a transient state.\n\nBake anyway?"),
				NumUnconverged,
				ComponentsToBake.Num());
		}

		if (FMessageDialog::Open(EAppMsgType::YesNo, Message, LOCTEXT("BakeUnconvergedTitle", "Simulation Not Converged")) != EAppReturnType::Yes)
		{
			return FReply::Handled();
		}
	}

	// Bake() pumps Slate through its progress dialog and broadcasts property changes on the water bodies, either of
	// which can refresh the details view and destroy this customization, so nothing after this loop may touch members.
	for (const TWeakObjectPtr<UShallowWaterRiverComponent>& WeakComponent : ComponentsToBake)
	{
		if (UShallowWaterRiverComponent* ShallowWaterComponent = WeakComponent.Get())
		{
			ShallowWaterComponent->Bake();
		}
	}

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
#endif