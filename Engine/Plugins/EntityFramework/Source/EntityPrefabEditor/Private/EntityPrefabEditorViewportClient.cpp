// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabEditorViewportClient.h"

#include "Components/StaticMeshComponent.h"
#include "EntityPrefabToolkit.h"
#include "EntityPrefabEditorContextMenu.h"
#include "EntityPrefabViewportLayout.h"
#include "EntityPrefabEditorMenuContext.h"
#include "EntityPrefabEditorSettings.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "Elements/Component/ComponentElementData.h"
#include "Entity.h"
#include "EntityProxyActor.h"
#include "EntityTypedElementInterfaces.h"
#include "EntityTypedElementSupport.h"
#include "EngineUtils.h"
#include "HitProxies.h"
#include "LevelEntity.h"
#include "Elements/Actor/ActorElementData.h"
#include "Elements/Actor/ActorElementEditorViewportInteractionCustomization.h"
#include "Elements/Component/ComponentElementEditorViewportInteractionCustomization.h"
#include "EditorModeManager.h"
#include "TransformEntityComponent.h"
#include "Elements/Columns/TypedElementSelectionColumns.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Framework/TypedElementRegistry.h"
#include "PrefabEditorViewportCapabilityColumns.h"
#include "SceneGraphEditorUtil.h"
#include "SnappingUtils.h"
#include "ViewportSelectionUtilities.h"
#include "UnrealWidget.h"
#include "SceneView.h"

#define LOCTEXT_NAMESPACE "EntityPrefabToolkit"

namespace EntityPrefabEditorViewportClientLocals
{
	/*
	 * FComponentElementEditorViewportInteractionCustomization handles applying gizmo delta transforms for USceneComponents. This subclass handles 
	 * applying gizmo delta transforms for UEntityProxyActorComponents, specifically proxies for verse::transform_component.
	 */
	class FEntityComponentElementEditorViewportInteractionCustomization : public FComponentElementEditorViewportInteractionCustomization
	{
	private:

		virtual void GizmoManipulationDeltaUpdate(const TTypedElement<ITypedElementWorldInterface>& InElementWorldHandle,
			const UE::Widget::EWidgetMode InWidgetMode,
			const EAxisList::Type InDragAxis,
			const FInputDeviceState& InInputState,
			const FTransform& InDeltaTransform,
			const FVector& InPivotLocation) override
		{
			const UActorComponent* const Component = ComponentElementDataUtil::GetComponentFromHandleChecked(InElementWorldHandle);
			const UEntityProxyActorComponent* const ProxyComponent = Cast<UEntityProxyActorComponent>(Component);
			if (!ProxyComponent)
			{
				FComponentElementEditorViewportInteractionCustomization::GizmoManipulationDeltaUpdate(InElementWorldHandle, InWidgetMode, InDragAxis, InInputState, InDeltaTransform, InPivotLocation);
				return;
			}

			verse::transform_component* const TransformComponent = Cast<verse::transform_component>(ProxyComponent->GetEntityComponent());
			if (!TransformComponent)
			{
				FComponentElementEditorViewportInteractionCustomization::GizmoManipulationDeltaUpdate(InElementWorldHandle, InWidgetMode, InDragAxis, InInputState, InDeltaTransform, InPivotLocation);
				return;
			}

			FTransform ElementWorldTransform = TransformComponent->GetGlobalFTransform();

			// Apply the transform delta, similar to code in FTypedElementViewportInteractionCustomization::GizmoManipulationDeltaUpdate:

			// Apply delta rotation around the pivot location
			const FQuat DeltaRotation = InDeltaTransform.GetRotation();
			if (!DeltaRotation.Rotator().IsZero())
			{
				const FQuat ActorQ = ElementWorldTransform.GetRotation();
				const FQuat ResultQ = DeltaRotation * ActorQ;
				ElementWorldTransform.SetRotation(ResultQ.GetNormalized());

				FVector ElementLocation = ElementWorldTransform.GetTranslation();
				ElementLocation -= InPivotLocation;
				ElementLocation = FRotationMatrix::Make(DeltaRotation).TransformPosition(ElementLocation);
				ElementLocation += InPivotLocation;
				ElementWorldTransform.SetTranslation(ElementLocation);
			}

			// Apply delta translation
			const FVector DeltaTranslation = InDeltaTransform.GetTranslation();
			ElementWorldTransform.SetTranslation(ElementWorldTransform.GetTranslation() + DeltaTranslation);

			// Apply delta scaling around the pivot location
			const FVector DeltaScale3D = InDeltaTransform.GetScale3D();
			if (!DeltaScale3D.IsNearlyZero(0.000001f))
			{
				ElementWorldTransform.SetScale3D(ElementWorldTransform.GetScale3D() + DeltaScale3D);

				FVector ElementLocation = ElementWorldTransform.GetTranslation();
				ElementLocation -= InPivotLocation;
				ElementLocation += FScaleMatrix::Make(DeltaScale3D).TransformPosition(ElementLocation);
				ElementLocation += InPivotLocation;
				ElementWorldTransform.SetTranslation(ElementLocation);
			}

			TransformComponent->Modify();
			TransformComponent->SetGlobalFTransform(ElementWorldTransform);
		}
	};

	PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	bool AreNewGizmosEnabled(TWeakPtr<FEntityPrefabToolkit> EditorToolkit)
	{
		if (const TSharedPtr<const FEntityPrefabToolkit> PinnedToolkit = EditorToolkit.Pin())
		{
			return PinnedToolkit->AreNewGizmosEnabled();
		}

		return false;
	}
	PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	// Gives options to use for GetNormalizedSelection when moving selection
	FTypedElementSelectionNormalizationOptions MakeNormalizationOptionsForTransform(TWeakPtr<FEntityPrefabToolkit> EditorToolkit)
	{
		FTypedElementSelectionNormalizationOptions Options;
		// Currently, this tells our customization to follow the transform attachment for normalization
		Options.SetFollowAttachment(true);
		if (const TSharedPtr<const FEntityPrefabToolkit> PinnedToolkit = EditorToolkit.Pin(); ensure(PinnedToolkit))
		{
			Options.SetNameForTEDSIntegration(PinnedToolkit->GetTEDSSelectionSetName());
		}

		return Options;
	}
}

FEntityPrefabEditorViewportClient::FEntityPrefabEditorViewportClient(const TSharedRef<FEntityPrefabToolkit>& InAssetEditorToolkit, FPreviewScene* InPreviewScene, const TWeakPtr<SEditorViewport>& InEditorViewportWidget)
	: FEditorViewportClient(&InAssetEditorToolkit->GetEditorModeManager(), InPreviewScene, InEditorViewportWidget)
	  , AssetEditorToolkit(InAssetEditorToolkit)
{	
	EngineShowFlags.DisableAdvancedFeatures();
	EngineShowFlags.SelectionOutline = true;

	const UEntityPrefabEditorSettings* EditorSettings = GetDefault<UEntityPrefabEditorSettings>();

	// Set if the grid will be drawn
	DrawHelper.bDrawGrid = EditorSettings->bShowGridByDefault;

	// Lumen show flags are per-viewport and can be toggled through the Show menu (Lighting Features).
	// Seed them from the user's configured defaults - off unless opted in, since Lumen costs significant
	// memory per preview viewport.
	EngineShowFlags.SetLumenGlobalIllumination(EditorSettings->bEnableLumenGIByDefault);
	EngineShowFlags.SetLumenReflections(EditorSettings->bEnableLumenReflectionsByDefault);

	// The level editor fully supports mode tools and isn't doing any incompatible stuff with the Widget
	ModeTools->SetWidgetMode(UE::Widget::WM_Translate);
	Widget->SetUsesEditorModeTools(ModeTools.Get());
}

FEntityPrefabEditorViewportClient::~FEntityPrefabEditorViewportClient()
{
	if (ScopedTransaction != nullptr)
	{
		delete ScopedTransaction;
		ScopedTransaction = nullptr;
	}
}

void FEntityPrefabEditorViewportClient::Draw(FViewport* InViewport, FCanvas* Canvas)
{
	const FEngineShowFlags EngineShowFlagsBackup = EngineShowFlags;

	if (EngineShowFlags.LumenGlobalIllumination || EngineShowFlags.LumenReflections)
	{
		EngineShowFlags.SetTemporalAA(true); // Lumen needs this flag to properly converge
	}

	FEditorViewportClient::Draw(InViewport, Canvas);

	EngineShowFlags = EngineShowFlagsBackup;
}

FSceneView* FEntityPrefabEditorViewportClient::CalcSceneView(FSceneViewFamily* ViewFamily, const int32 StereoViewIndex)
{
	FSceneView* View = FEditorViewportClient::CalcSceneView(ViewFamily, StereoViewIndex);

	UWorld* World = GetWorld();
	if (View && View->State && World && World->Scene)
	{
		View->State->AddLumenSceneData(World->Scene, View->FinalPostProcessSettings.LumenSurfaceCacheResolution);
	}

	return View;
}

const FEditorViewportCameraSpeedSettings& FEntityPrefabEditorViewportClient::GetCameraSpeedSettings() const
{
	return GetDefault<UEntityPrefabEditorSettings>()->CameraSpeedSettings;
}

void FEntityPrefabEditorViewportClient::SetCameraSpeedSettings(const FEditorViewportCameraSpeedSettings& InCameraSpeedSettings)
{
	GetMutableDefault<UEntityPrefabEditorSettings>()->CameraSpeedSettings = InCameraSpeedSettings;
}

void FEntityPrefabEditorViewportClient::SummonContextMenu(const FTypedElementHandle& HitProxyElement)
{
	FEntityPrefabEditorContextMenu::SummonMenuInViewport(AssetEditorToolkit.Pin().ToSharedRef(), LastClickInfo);
}

bool FEntityPrefabEditorViewportClient::CanSetWidgetMode(UE::Widget::EWidgetMode NewMode) const
{
	if (!IsToolkitEditingEnabled())
	{
		return false;
	}

	return FEditorViewportClient::CanSetWidgetMode(NewMode);
}

UE::Widget::EWidgetMode FEntityPrefabEditorViewportClient::GetWidgetMode() const
{
	if (!IsToolkitEditingEnabled())
	{
		return UE::Widget::WM_None;
	}

	return FEditorViewportClient::GetWidgetMode();
}

void FEntityPrefabEditorViewportClient::SetWidgetMode(UE::Widget::EWidgetMode NewMode)
{
	if (!IsToolkitEditingEnabled())
	{
		return;
	}

	FEditorViewportClient::SetWidgetMode(NewMode);
}

void FEntityPrefabEditorViewportClient::ProcessClick(FSceneView& View, HHitProxy* HitProxy, FKey Key, EInputEvent Event, uint32 HitX, uint32 HitY)
{
	LastClickInfo.Reset();
	if (EntityPrefabEditorViewportClientLocals::AreNewGizmosEnabled(AssetEditorToolkit))
	{
		if (HitProxy == nullptr)
		{
			if (ModeTools && ModeTools->GetEditorSelectionSet())
			{
				const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "ClickingBackground", "Clicking Background"));
				ModeTools->GetEditorSelectionSet()->ClearSelection(FTypedElementSelectionOptions());
			}
		}
		else if (const FTypedElementHandle HitElement = HitProxy->GetElementHandle())
		{
			LastClickInfo = MakeShared<UEntityPrefabEditorMenuContext::FViewportClickInformation>(
				&View, this, Key, Event, HitX, HitY
			);

			LastClickInfo->HitProxyElement = HitElement;
			UE::Editor::ViewportSelectionUtilities::ClickElement(this, HitElement, *static_cast<FViewportClick*>(LastClickInfo.Get()));
		}
	}
	else
	{
		if (Key == EKeys::LeftMouseButton || Key == EKeys::RightMouseButton)
		{
			const FTypedElementHandle HitElement = HitProxy ? HitProxy->GetElementHandle() : FTypedElementHandle();
			FTypedElementHandle ElementToSelect = HitElement;

			// Let the selected element pass through "GetSelectionElement" path to give hack elements a chance
			//  to remap, give entity a chance to select parent prefab, etc.
			const UTypedElementSelectionSet* const ElementSelectionSet = ModeTools->GetEditorSelectionSet();
			if (ElementSelectionSet && HitElement.IsSet())
			{
				const ETypedElementSelectionMethod SelectionMethod = Event == IE_DoubleClick
					? ETypedElementSelectionMethod::Secondary
					: ETypedElementSelectionMethod::Primary;

				if (const FTypedElementHandle ResolvedElement = ElementSelectionSet->GetSelectionElement(HitElement, SelectionMethod))
				{
					if (const TSharedPtr<const FEntityPrefabToolkit> PinnedToolkit = AssetEditorToolkit.Pin())
					{
						const FTypedElementSelectionOptions SelectionOptions = FTypedElementSelectionOptions().SetAllowHidden(true).SetWarnIfLocked(true).SetNameForTEDSIntegration(PinnedToolkit->GetTEDSSelectionSetName());

						if (ElementSelectionSet->CanSelectElement(ResolvedElement, SelectionOptions))
						{
							ElementToSelect = ResolvedElement;
						}
					}
				}
			}

			// Try to get the selected entity:
			verse::entity* EntityToSelect = nullptr;
			if (ElementToSelect && UE::EntityTypedElementSupport::IsEntityHandle(ElementToSelect))
			{
				EntityToSelect = UE::EntityTypedElementSupport::GetEntity(ElementToSelect);
			}
			else if (UE::SceneGraph::AreEntityProxyActorsEnabled())
			{
				if (AEntityProxyActor* EntityProxyActor = Cast<AEntityProxyActor>(ActorElementDataUtil::GetActorFromHandle(ElementToSelect, /*bSilent*/ true)))
				{
					EntityToSelect = EntityProxyActor->GetEntity();
				}
			}

			// If we failed to get an entity despite having hit a hitproxy, then see if it was a proxy actor.
			if (!EntityToSelect && HitProxy
				&& UE::SceneGraph::AreEntityProxyActorsEnabled()
				&& HitProxy->IsA(HActor::StaticGetType()))
			{
				AActor* HitActor = static_cast<HActor*>(HitProxy)->Actor;
				AEntityProxyActor* EntityProxyActor = HitActor ? Cast<AEntityProxyActor>(HitActor->GetRootSelectionParent()) : nullptr;
				if (EntityProxyActor)
				{
					EntityToSelect = EntityProxyActor->GetEntity();
				}
			}

			// Perform the actual selection or deselection
			BeginTransaction(LOCTEXT("SelectEntity", "Select Entity"));
			if (EntityToSelect)
			{
				bool bEntityIsSelected = false;
				if (const TSharedPtr<FEntityPrefabToolkit> PinnedToolkit = AssetEditorToolkit.Pin())
				{
					const TArray<TWeakObjectPtr<verse::entity>> SelectedEntities = PinnedToolkit->QuerySelectedEntities();
					if (SelectedEntities.Contains(EntityToSelect))
					{
						bEntityIsSelected = true;
					}

					if (Key == EKeys::RightMouseButton && bEntityIsSelected)
					{
						// Right clicking on an already-selected entity: don't alter selection, just allow the context menu to appear
					}
					else
					{
						FEntityPrefabToolkit::ESelectionType SelectionType = FEntityPrefabToolkit::ESelectionType::Replace;
						if (IsCtrlPressed())
						{
							SelectionType = FEntityPrefabToolkit::ESelectionType::Toggle;
						}
						else if (IsShiftPressed())
						{
							SelectionType = FEntityPrefabToolkit::ESelectionType::Append;
						}
						PinnedToolkit->ExpandWithParentsInOutliner(EntityToSelect);
						PinnedToolkit->SelectEntity(EntityToSelect, SelectionType);
					}
				}
			}
			else if (Key != EKeys::RightMouseButton)
			{
				// Deselect on clicking on a non entity or empty space. Note that we don't do this if
				// it was a right click, to match level editor behavior (right click changes selection
				// but never clears it)
				AssetEditorToolkit.Pin()->SelectEntity(nullptr);
			}
			EndTransaction();

			if (Key == EKeys::RightMouseButton)
			{
				// The level editor stores its click location in a global variable (GEditor->ClickLocation), but 
				// it's not totally clear whether asset editors should update it. We'll pass it down instead.
				LastClickInfo = MakeShared<UEntityPrefabEditorMenuContext::FViewportClickInformation>(
					&View, this, Key, Event, HitX, HitY
				);
				LastClickInfo->HitProxyElement = HitElement;

				FEntityPrefabEditorContextMenu::SummonMenuInViewport(AssetEditorToolkit.Pin().ToSharedRef(), LastClickInfo);
			}

		}

		FEditorViewportClient::ProcessClick(View, HitProxy, Key, Event, HitX, HitY);
	}
}

void FEntityPrefabEditorViewportClient::BeginTransaction(FText Text)
{
	if (ScopedTransaction)
	{
		ScopedTransaction->Cancel();
		delete ScopedTransaction;
		ScopedTransaction = nullptr;
	}

	ScopedTransaction = new FScopedTransaction(Text);
	check(ScopedTransaction);
}

void FEntityPrefabEditorViewportClient::EndTransaction()
{
	if (ScopedTransaction)
	{
		delete ScopedTransaction;
		ScopedTransaction = nullptr;
	}
}

bool FEntityPrefabEditorViewportClient::IsToolkitEditingEnabled() const
{
	const TSharedPtr<FEntityPrefabToolkit> PinnedToolkit = AssetEditorToolkit.Pin();
	return PinnedToolkit && PinnedToolkit->IsEditingEnabled();
}

void FEntityPrefabEditorViewportClient::TrackingStarted(const struct FInputEventState& InInputState, bool bIsDraggingWidget, bool bNudge)
{
	if (!IsToolkitEditingEnabled())
	{
		return;
	}

	auto BeginGizmoManipulation = [this]()
	{
		bHasAppliedGizmoDelta = false;
		ViewportInteraction->BeginGizmoManipulation(
			ModeTools->GetEditorSelectionSet()->GetNormalizedSelection(
				EntityPrefabEditorViewportClientLocals::MakeNormalizationOptionsForTransform(AssetEditorToolkit)),
			GetWidgetMode());
	};

	if (EntityPrefabEditorViewportClientLocals::AreNewGizmosEnabled(AssetEditorToolkit))
	{
		BeginGizmoManipulation();
	}
	else if (!bIsManipulating && bIsDraggingWidget)
	{
		bIsManipulating = true;

		if (InInputState.IsAltButtonPressed()
			&& (InInputState.IsLeftMouseButtonPressed() || InInputState.IsRightMouseButtonPressed())
			&& AssetEditorToolkit.Pin()->CanDuplicateSelectedEntities())
		{
			// Begin transaction
			BeginTransaction(LOCTEXT("GizmoDuplicateEntity", "Gizmo Duplicate Entity"));
			AssetEditorToolkit.Pin()->DuplicateSelectedEntities();
		}
		else
		{
			// Begin transaction
			BeginTransaction(LOCTEXT("ModifyEntity", "Modify Entity"));
		}

		BeginGizmoManipulation();
	}
}

void FEntityPrefabEditorViewportClient::TrackingStopped()
{
	if (!IsToolkitEditingEnabled())
	{
		return;
	}

	const bool bDidMove = bHasAppliedGizmoDelta;
	bHasAppliedGizmoDelta = false;

	auto EndGizmoManipulation = [this, bDidMove]()
	{
		ViewportInteraction->EndGizmoManipulation(
			ModeTools->GetEditorSelectionSet()->GetNormalizedSelection(
				EntityPrefabEditorViewportClientLocals::MakeNormalizationOptionsForTransform(AssetEditorToolkit)),
			GetWidgetMode(),
			bDidMove ? ETypedElementViewportInteractionGizmoManipulationType::Drag : ETypedElementViewportInteractionGizmoManipulationType::Click);
	};

	if (EntityPrefabEditorViewportClientLocals::AreNewGizmosEnabled(AssetEditorToolkit))
	{
		EndGizmoManipulation();
	}
	else if (bIsManipulating)
	{
		EndGizmoManipulation();

		// End transaction
		bIsManipulating = false;
		EndTransaction();
	}

	if (bDidMove)
	{
		RedrawAllViewportsIntoThisScene();
	}
}

void FEntityPrefabEditorViewportClient::InitializeViewportInteraction()
{
	{
		ViewportInteraction->GetDefaultInterfaceCustomization()->SetToolkitHost(ModeTools->GetToolkitHost().Get());
	}

	{
		TUniquePtr<FActorElementEditorViewportInteractionCustomization> ActorCustomization = MakeUnique<FActorElementEditorViewportInteractionCustomization>();
		ActorCustomization->SetToolkitHost(ModeTools->GetToolkitHost().Get());
		ViewportInteraction->RegisterInterfaceCustomizationByTypeName(NAME_Actor, MoveTemp(ActorCustomization));
	}

	if (UE::SceneGraph::AreEntityProxyActorsEnabled())
	{
		using namespace EntityPrefabEditorViewportClientLocals;
		TUniquePtr<FEntityComponentElementEditorViewportInteractionCustomization> ComponentCustomization = MakeUnique<FEntityComponentElementEditorViewportInteractionCustomization>();
		ComponentCustomization->SetToolkitHost(ModeTools->GetToolkitHost().Get());
		ViewportInteraction->RegisterInterfaceCustomizationByTypeName(NAME_Components, MoveTemp(ComponentCustomization));	// Note: using NAME_Components to catch UEntityProxyActorComponent, not NAME_Component
	}

	{
		TUniquePtr<FEntityElementEditorViewportInteractionCustomization> EntityCustomization = MakeUnique<FEntityElementEditorViewportInteractionCustomization>();
		EntityCustomization->SetToolkitHost(ModeTools->GetToolkitHost().Get());
		ViewportInteraction->RegisterInterfaceCustomizationByTypeName(UE::EntityTypedElementSupport::NAME_Entity, MoveTemp(EntityCustomization));
	}
}

bool FEntityPrefabEditorViewportClient::InputWidgetDelta(FViewport* InViewport, EAxisList::Type CurrentAxis, FVector& Drag, FRotator& Rot, FVector& Scale)
{
	if (!IsToolkitEditingEnabled())
	{
		return false;
	}

	if (CurrentAxis == EAxisList::None)
	{
		return false;
	}
	
	// TODO: we're just fully relying on TEv1 to be correct in this case
	FTransform ModifiedDeltaTransform(Rot, Drag, Scale);
	{
		FVector AdjustedScale = ModifiedDeltaTransform.GetScale3D();

		FSnappingUtils::AdjustPercentageBasedScale(AdjustedScale);
		FVector AdjustedTransform = ModifiedDeltaTransform.GetTranslation();
		FSnappingUtils::SnapPointToGrid(AdjustedTransform, FVector::ZeroVector);

		ModifiedDeltaTransform.SetTranslationAndScale3D(AdjustedTransform, AdjustedScale);
	}

	if (!ModifiedDeltaTransform.GetTranslation().IsZero() || !ModifiedDeltaTransform.Rotator().IsZero() || !ModifiedDeltaTransform.GetScale3D().IsZero())
	{
		bHasAppliedGizmoDelta = true;
	}

	ModeTools->PivotLocation += ModifiedDeltaTransform.GetLocation();

	FInputDeviceState InputState;
	InputState.SetModifierKeyStates(IsShiftPressed(), IsAltPressed(), IsCtrlPressed(), IsCmdPressed());

	const FTypedElementSelectionNormalizationOptions Options = EntityPrefabEditorViewportClientLocals::MakeNormalizationOptionsForTransform(AssetEditorToolkit);

	const UTypedElementSelectionSet* const EditorSelectionSet = ModeTools->GetEditorSelectionSet();
	const FTypedElementListRef NormalizedSelection = EditorSelectionSet->GetNormalizedSelection(Options);

	ViewportInteraction->UpdateGizmoManipulation(NormalizedSelection, GetWidgetMode(), CurrentAxis, InputState, ModifiedDeltaTransform);

	return true;
}

bool FEntityPrefabEditorViewportClient::BeginTransform(const FGizmoState& InState)
{
	if (!IsToolkitEditingEnabled())
	{
		return false;
	}

	if (ensure(EntityPrefabEditorViewportClientLocals::AreNewGizmosEnabled(AssetEditorToolkit)))
	{
		TrackingStarted(FInputEventState(Viewport, FKey(), EInputEvent::IE_MAX), false, false);
		return true;
	}

	return false;
}

bool FEntityPrefabEditorViewportClient::EndTransform(const FGizmoState& InState)
{
	if (!IsToolkitEditingEnabled())
	{
		return false;
	}

	if (ensure(EntityPrefabEditorViewportClientLocals::AreNewGizmosEnabled(AssetEditorToolkit)))
	{
		TrackingStopped();
		return true;
	}

	return false;
}

void FEntityPrefabEditorViewportClient::RedrawAllViewportsIntoThisScene()
{
	if (const TSharedPtr<const FEntityPrefabToolkit> PinnedToolkit = AssetEditorToolkit.Pin())
	{
		PinnedToolkit->ForEachViewportWidgetRow([this](UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle ViewportWidgetRow)
			{
				if (ViewportWidgetRow == WidgetRow)
				{
					return true;
				}
				
				const FViewportInvalidationColumn* InvalidationColumn = Storage.GetColumn<FViewportInvalidationColumn>(ViewportWidgetRow);
				if (InvalidationColumn && InvalidationColumn->OnInvalidate)
				{
					InvalidationColumn->OnInvalidate->Broadcast();
				}
				
				return true;
			});
	}
}

#undef LOCTEXT_NAMESPACE
