// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGComponentVisualizer.h"

#include "PCGComponent.h"
#include "PCGEditorModule.h"
#include "Graph/DataOverride/PCGDataOverrideHelpers.h"
#include "Graph/DataOverride/PCGDataOverridePoints.h"

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "EditorModeManager.h"
#include "EditorModes.h"
#include "EditorViewportClient.h"
#include "PCGGraph.h"
#include "PrimitiveDrawInterface.h"
#include "BaseGizmos/TransformGizmoUtil.h"
#include "Data/PCGBasePointData.h"
#include "Editor/UnrealEdEngine.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "Tools/EdModeInteractiveToolsContext.h"

IMPLEMENT_HIT_PROXY(HPCGComponentVisualizerHitProxy, HComponentVisProxy);
IMPLEMENT_HIT_PROXY(HPCGManualEditHitProxy, HComponentVisProxy);

#define LOCTEXT_NAMESPACE "PCGComponentVisualizer"

namespace PCG::ComponentVisualizer
{
	namespace Defaults
	{
		const FVector ManualEditCubeExtent(100, 100, 50);
		constexpr FLinearColor ManualEditDeltaCubeColor(1.0f, 0.0f, 0.5f, 0.4f);
		constexpr FLinearColor ManualEditDefaultCubeColor(0.0f, 1.0f, 0.5f, 0.4f);
		constexpr FLinearColor ManualEditSelectedCubeColor(1.0f, 1.0f, 0.0f, 0.4f);

		constexpr const TCHAR* ManualEditOnText = TEXT("Manual Edit Elements : ON");
		constexpr const TCHAR* ManualEditOffText = TEXT("Manual Edit Elements : OFF");
	}

	namespace Helpers
	{
		FPCGDeltaKey GetDeltaKeyFromCollection(const FPCGDeltaCollection& Collection, const FTransform& Transform)
		{
			FPCGDeltaKey LocationKey = PCG::DataOverride::Keys::FPCGLocationDeltaKey(Transform.GetLocation());
			FPCGDeltaKey FoundDeltaKey = {};
			Collection.ForEachDelta([&FoundDeltaKey, LocationKey](const FPCGDeltaKey& DeltaKey, const TInstancedStruct<FPCGDeltaBase>& DeltaValue)
			{
				if (const FPCGPointEditDelta* EditDelta = DeltaValue.GetPtr<FPCGPointEditDelta>())
				{
					if (LocationKey == PCG::DataOverride::Keys::FPCGLocationDeltaKey(EditDelta->TransformOverride.GetLocation()))
					{
						FoundDeltaKey = DeltaKey;
						return false;
					}
				}
				return true;
			});

			return FoundDeltaKey;
		}

		uint64 ComputePinKey(const FPCGStack& PinStack)
		{
			// Right now, the pin key for a given stack should be computed with a node key first.
			// @todo_pcg: This will need to change if/when the Data Override API changes.
			check(PinStack.GetStackFrames().Num() > 1);
			FPCGStack NodeStack = PinStack;
			NodeStack.PopFrame();
			const FXxHash64 NodeKey = DataOverride::Helpers::ComputeDataHash(NodeStack);
			const FPCGStackFrame& PinFrame = PinStack.GetStackFrames().Last();
			const UPCGPin* TopPin = PinFrame.GetObject_AnyThread<UPCGPin>();
			check(TopPin);
			return DataOverride::Helpers::ComputeDataHashWithPin(NodeKey, TopPin->Properties.Label).Hash;
		}
	}
} // PCG::ComponentVisualizer

HPCGComponentVisualizerHitProxy::HPCGComponentVisualizerHitProxy(const UActorComponent* InComponent, const FPCGStack& InPinStack, int InDataIndex, int InPointIndex)
	: HComponentVisProxy(InComponent)
	, PinStack(InPinStack)
	, DataIndex(InDataIndex)
	, PointIndex(InPointIndex)
{}

HPCGManualEditHitProxy::HPCGManualEditHitProxy(const UActorComponent* InComponent)
	: HComponentVisProxy(InComponent)
{}

/** Define commands for the PCG component visualizer */
class FPCGComponentVisualizerCommands : public TCommands<FPCGComponentVisualizerCommands>
{
public:
	FPCGComponentVisualizerCommands() : TCommands<FPCGComponentVisualizerCommands>
		(
			"PCGComponentVisualizer",                                      // Context name for fast lookup
			LOCTEXT("PCGComponentVisualizer", "PCG Component Visualizer"), // Localized context name for displaying
			NAME_None,                                                     // Parent
			FAppStyle::GetAppStyleSetName()
			)
	{}

	virtual void RegisterCommands() override
	{
		UI_COMMAND(DeleteAllDeltas, "Remove All Deltas", "TODO.", EUserInterfaceActionType::Button, FInputChord());
		UI_COMMAND(DeleteSelectedDeltas, "Remove Selected Deltas", "TODO.", EUserInterfaceActionType::Button, FInputChord());
	}

	TSharedPtr<FUICommandInfo> DeleteAllDeltas;
	TSharedPtr<FUICommandInfo> DeleteSelectedDeltas;
};

FPCGComponentVisualizer::FPCGComponentVisualizer()
{
	FPCGComponentVisualizerCommands::Register();

	ComponentVisualizerActions = MakeShareable(new FUICommandList);
}


FPCGComponentVisualizer::~FPCGComponentVisualizer()
{
	ResetGizmo();
}

void FPCGComponentVisualizer::OnRegister()
{
	FComponentVisualizer::OnRegister();

	const FPCGComponentVisualizerCommands& Commands = FPCGComponentVisualizerCommands::Get();

	ComponentVisualizerActions->MapAction(
		Commands.DeleteAllDeltas,
		FExecuteAction::CreateSP(this, &FPCGComponentVisualizer::RemoveAllDeltas));
	ComponentVisualizerActions->MapAction(
		Commands.DeleteSelectedDeltas,
		FExecuteAction::CreateSP(this, &FPCGComponentVisualizer::RemoveSelectedDeltas),
		FCanExecuteAction::CreateSP(this, &FPCGComponentVisualizer::HasSelection));
}

void FPCGComponentVisualizer::DrawVisualization(const UActorComponent* Component, const FSceneView* View, FPrimitiveDrawInterface* PDI)
{
	using namespace PCG::ComponentVisualizer;
	using namespace PCG::ComponentVisualizer::Defaults;

	if (const UPCGComponent* PCGComp = Cast<const UPCGComponent>(Component))
	{
		if (bManualEditMode)
		{
			const FPCGGraphExecutionInspection& Inspection = PCGComp->GetExecutionState().GetInspection();

			const FPCGSourceDataContainer* DataContainer = PCGComp->GetExecutionState().GetSourceDataContainer();
			check(DataContainer);

			// Not ideal to const_cast here, but we need to modify the component.
			LastPCGComponent = const_cast<UPCGComponent*>(PCGComp);

			TMap<TObjectKey<const UPCGNode>, TSet<FPCGGraphExecutionInspection::FNodeExecutedNotificationData>> NodeStacks = Inspection.GetExecutedNodeStacks();

			// Find nodes with manual edit.
			for (const auto& [ObjectKey, StackSet] : NodeStacks)
			{
				const UPCGNode* Node = ObjectKey.ResolveObjectPtr();
				if (!Node || !Node->GetSettingsInterface() || !Node->GetSettingsInterface()->bViewportEditingEnabled)
				{
					continue;
				}

				FPCGElementPtr Element = Node->GetSettings() ? Node->GetSettings()->GetElement() : nullptr;
				if (!Element)
				{
					continue;
				}

				// Only override pre or post execute.
				EPCGDataOverridePhase Phase = Element->GetDataOverridePhase();
				if (Phase != EPCGDataOverridePhase::PrepareData && Phase != EPCGDataOverridePhase::PostExecute)
				{
					continue;
				}

				const TArray<TObjectPtr<UPCGPin>>& Pins = (Phase == EPCGDataOverridePhase::PrepareData) ? Node->GetInputPins() : Node->GetOutputPins();
				if (Pins.Num() > 0)
				{
					for (const FPCGGraphExecutionInspection::FNodeExecutedNotificationData& Stack : StackSet)
					{
						const UPCGPin* PinUsed = Pins[0];

						FPCGStack PinStack = Stack.Stack;
						PinStack.PushFrame(Node);
						PinStack.PushFrame(PinUsed);
						TSharedPtr<FPCGInspectionData> InspectionData = Inspection.GetInspectionDataPtr(PinStack);

						// Compute the node key from the execution stack
						FPCGSourceDataStorageKey StorageKey(PCG::DataOverride::Constants::DefaultOverrideLabel, Helpers::ComputePinKey(PinStack));

						// Retrieve the delta collection
						FConstSharedStruct SharedStruct = DataContainer->Get<FPCGDeltaCollection>(StorageKey);
						const FPCGDeltaCollection* Collection = SharedStruct.IsValid()
																	? SharedStruct.GetPtr<const FPCGDeltaCollection>()
																	: nullptr;

						if (InspectionData && InspectionData->Data)
						{
							const TArray<FPCGTaggedData>& DataArray = InspectionData->Data->GetAllInputs();
							for (int DataIndex = 0; DataIndex < DataArray.Num(); DataIndex++)
							{
								const FPCGTaggedData& Input = DataArray[DataIndex];
								if (const UPCGBasePointData* BasePointData = Cast<UPCGBasePointData>(Input.Data))
								{
									TConstPCGValueRange<FTransform> TransformRange = BasePointData->GetConstTransformValueRange();
									for (int Index = 0; Index < BasePointData->GetNumPoints(); Index++)
									{
										const FTransform& Transform = TransformRange[Index];
										bool bIsDelta = false;
										bool bIsSelected = false;
										if (Collection)
										{
											FPCGDeltaKey Key = Helpers::GetDeltaKeyFromCollection(*Collection, Transform);
											bIsDelta = Key.Hash != 0;
											bIsSelected = bIsDelta && EditTarget && EditTarget->DeltaKey == Key && EditTarget->Stack == PinStack;
										}

										FLinearColor ProxyColor = bIsSelected ? ManualEditSelectedCubeColor : bIsDelta ? ManualEditDeltaCubeColor : ManualEditDefaultCubeColor;

										PDI->SetHitProxy(new HPCGComponentVisualizerHitProxy(Component, PinStack, DataIndex, Index));
										DrawWireBox(PDI, Transform.ToMatrixWithScale(), FBox(-ManualEditCubeExtent, ManualEditCubeExtent), ProxyColor, SDPG_World);
										FDynamicColoredMaterialRenderProxy* ColoredMaterialRenderProxy = new FDynamicColoredMaterialRenderProxy(GEngine->DebugEditorMaterial->GetRenderProxy(), ProxyColor);
										PDI->RegisterDynamicResource(ColoredMaterialRenderProxy);
										DrawBox(PDI, Transform.ToMatrixWithScale(), ManualEditCubeExtent, ColoredMaterialRenderProxy, SDPG_World);
										PDI->SetHitProxy(nullptr);
									}
								}
							}
						}
					}
				}
			}
		}
		// while dragging, selection is not visited with the previous loop. So we draw it here so we can have visual feedback on dragging.
		// No need to add proxy since
		if (EditTarget)
		{
			DrawWireBox(PDI, EditTarget->Transform.ToMatrixWithScale(), FBox(-ManualEditCubeExtent, ManualEditCubeExtent), ManualEditSelectedCubeColor, SDPG_World);
		}
	}
	FComponentVisualizer::DrawVisualization(Component, View, PDI);
}

void FPCGComponentVisualizer::DrawVisualizationHUD(const UActorComponent* Component, const FViewport* Viewport, const FSceneView* View,
												   FCanvas* Canvas)
{
	using namespace PCG::ComponentVisualizer;

	if (GEngine)
	{
		Canvas->SetHitProxy(new HPCGManualEditHitProxy(Component));
		const TCHAR* ManualEditText = bManualEditMode ? Defaults::ManualEditOnText : Defaults::ManualEditOffText;
		int32 XL;
		int32 YL;
		const UFont* Font = GEngine->GetLargeFont();
		StringSize(Font, XL, YL, ManualEditText);

		// @todo_pcg: There seems to be a bug in the canvas hit proxy. it only works at position 0,0.
		constexpr float DrawPositionX = 0;
		constexpr float DrawPositionY = 0;
		// const FIntRect CanvasRect = Canvas->GetViewRect();
		// const float DrawPositionX = FMath::FloorToFloat(static_cast<float>(CanvasRect.Min.X) + static_cast<float>(CanvasRect.Width() - XL) * 0.5f);
		// const float DrawPositionY = static_cast<float>(CanvasRect.Min.Y) + 10;
		FVector2D DrawPosition{DrawPositionX, DrawPositionY};

		FCanvasTileItem Background(DrawPosition, FVector2D{static_cast<float>(XL), static_cast<float>(YL)}, FLinearColor::Yellow);
		Canvas->DrawItem(Background, DrawPosition);

		FCanvasTextItem TextItem(FVector2D{DrawPositionX, DrawPositionY}, FText::FromString(ManualEditText), Font, FLinearColor::White);
		TextItem.EnableShadow(FLinearColor::Black);
		Canvas->DrawItem(TextItem, DrawPosition);
		Canvas->SetHitProxy(nullptr);
	}

	FComponentVisualizer::DrawVisualizationHUD(Component, Viewport, View, Canvas);
}

bool FPCGComponentVisualizer::VisProxyHandleClick(FEditorViewportClient* InViewportClient, HComponentVisProxy* VisProxy, const FViewportClick& Click)
{
	using namespace PCG::ComponentVisualizer;

	// We need to register the gizmo tool with the current mode tool so the gizmo will work.
	//  Has to be done here since we need an interactive tool context.
	UE::TransformGizmoUtil::RegisterTransformGizmoContextObject(InViewportClient->GetModeTools()->GetInteractiveToolsContext());

	if (HitProxyCast<HPCGManualEditHitProxy>(VisProxy))
	{
		bManualEditMode = !bManualEditMode;
		return true;
	}
	else if (HPCGComponentVisualizerHitProxy* HitProxy = HitProxyCast<HPCGComponentVisualizerHitProxy>(VisProxy))
	{
		const UPCGComponent* PCGComponent = Cast<UPCGComponent>(HitProxy->Component);
		const FPCGGraphExecutionInspection& Inspection = PCGComponent->GetExecutionState().GetInspection();
		TSharedPtr<FPCGInspectionData> InspectionData = Inspection.GetInspectionDataPtr(HitProxy->PinStack);
		if (!InspectionData || !InspectionData->Data)
		{
			return false;
		}

		const TArray<FPCGTaggedData>& DataArray = InspectionData->Data->GetAllInputs();
		if (!ensure(DataArray.IsValidIndex(HitProxy->DataIndex)))
		{
			return false;
		}

		const FPCGTaggedData& Input = DataArray[HitProxy->DataIndex];
		if (const UPCGBasePointData* BasePointData = Cast<UPCGBasePointData>(Input.Data))
		{
			if (UInteractiveGizmoManager* GizmoManager = InViewportClient->GetModeTools()->GetInteractiveToolsContext()->GizmoManager)
			{
				// Not ideal to const_cast here, but we need to modify the PCGComp.
				UPCGComponent* MutablePCGComponent = const_cast<UPCGComponent*>(PCGComponent);

				FPCGSourceDataContainer* DataContainer = MutablePCGComponent->GetExecutionState().GetSourceDataContainer();
				check(DataContainer);

				FPCGSourceDataStorageKey StorageKey(PCG::DataOverride::Constants::DefaultOverrideLabel, Helpers::ComputePinKey(HitProxy->PinStack));

				FPCGPointTransform::ConstValueRange TransformRange = BasePointData->GetConstTransformValueRange();
				if (!ensure(TransformRange.IsValidIndex(HitProxy->PointIndex)))
				{
					return false;
				}

				const FTransform& CurTransform = TransformRange[HitProxy->PointIndex];
				FPCGDeltaCollection* Collection = nullptr;
				FPCGDeltaKey DeltaKey = {};
				bool bWasInDelta = false;

				// Check if the point is already a product of a delta.
				{
					FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(StorageKey);
					Collection = SharedStruct.IsValid()
									 ? SharedStruct.GetPtr<FPCGDeltaCollection>()
									 : nullptr;
					if (Collection)
					{
						DeltaKey = Helpers::GetDeltaKeyFromCollection(*Collection, CurTransform);
						bWasInDelta = (DeltaKey.Hash != 0);
					}
				}

				// It was not part of a delta...
				if (!bWasInDelta)
				{
					// Create collection if there was not already one.
					if (!Collection)
					{
						// Build a delta collection with spatial key settings
						FPCGDeltaCollection NewCollection;
						NewCollection.Settings.KeyPolicy = EPCGDataOverrideKeyPolicy::Spatial;
						NewCollection.Settings.KeyTarget = EPCGSpatialKeyTarget::Position;
						NewCollection.Settings.SpatialTolerance = 10.0;

						DataContainer->Store(StorageKey, NewCollection);

						FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(StorageKey);
						Collection = SharedStruct.IsValid()
										 ? SharedStruct.GetPtr<FPCGDeltaCollection>()
										 : nullptr;
					}

					// Add current point in the delta, with the same transform as the point (it will be modified by the user later)
					check(Collection);
					FPCGPointEditDelta EditDelta;
					EditDelta.OriginalTransform = CurTransform;
					EditDelta.TransformOverride = CurTransform;
					EditDelta.Bounds = PCGComponent->GetTotalBounds();

					// Key the delta by spatial position and delta type label
					DeltaKey = PCG::DataOverride::Keys::FPCGLocationDeltaKey(
						CurTransform.GetLocation(),
						Collection->Settings.SpatialTolerance,
						FPCGPointEditDelta::GetDeltaNameStatic());

					Collection->Add(DeltaKey, TInstancedStruct<FPCGPointEditDelta>::Make(EditDelta));
				}

				//Now that the point is part of the delta, set up the current selection
				EditTarget.Emplace(MutablePCGComponent, HitProxy->PinStack, StorageKey, DeltaKey, bWasInDelta, CurTransform);

				ResetGizmo();
				ETransformGizmoSubElements TransformElements = ETransformGizmoSubElements::FullTranslateRotateScale;
				Gizmo = UE::TransformGizmoUtil::CreateCustomTransformGizmo(GizmoManager, TransformElements, this, FString());
				UTransformProxy* Proxy = NewObject<UTransformProxy>(Gizmo);
				Proxy->SetTransform(CurTransform);
				Gizmo->SetActiveTarget(Proxy, GizmoManager);
				Gizmo->ReinitializeGizmoTransform(CurTransform);
				Gizmo->SetVisibility(true);


				Proxy->OnTransformChanged.AddLambda([this](UTransformProxy* InProxy, const FTransform& NewTransform)
				{
					SetSelectedTransform(NewTransform);
				});

				return true;
			}
		}
	}
	return false;
}

void FPCGComponentVisualizer::ResetGizmo()
{
	if (Gizmo)
	{
		Gizmo->SetVisibility(false);
		Gizmo->ClearActiveTarget();

		if (UInteractiveGizmoManager* GizmoManager = Gizmo->GetGizmoManager())
		{
			GizmoManager->DestroyGizmo(Gizmo);
		}
		Gizmo = nullptr;
	}
}

void FPCGComponentVisualizer::EndEditing()
{
	EndCurrentElementManualEditing();

	bManualEditMode = false;
	LastPCGComponent.Reset();
	FComponentVisualizer::EndEditing();
}

bool FPCGComponentVisualizer::GetWidgetLocation(const FEditorViewportClient* ViewportClient, FVector& OutLocation) const
{
	return FComponentVisualizer::GetWidgetLocation(ViewportClient, OutLocation);
}

bool FPCGComponentVisualizer::GetCustomInputCoordinateSystem(const FEditorViewportClient* ViewportClient, FMatrix& OutMatrix) const
{
	return FComponentVisualizer::GetCustomInputCoordinateSystem(ViewportClient, OutMatrix);
}

bool FPCGComponentVisualizer::HandleInputDelta(FEditorViewportClient* ViewportClient, FViewport* Viewport, FVector& DeltaTranslate,
											   FRotator& DeltaRotate, FVector& DeltaScale)
{
	return FComponentVisualizer::HandleInputDelta(ViewportClient, Viewport, DeltaTranslate, DeltaRotate, DeltaScale);
}

bool FPCGComponentVisualizer::HandleInputKey(FEditorViewportClient* ViewportClient, FViewport* Viewport, FKey Key, EInputEvent Event)
{
	return FComponentVisualizer::HandleInputKey(ViewportClient, Viewport, Key, Event);
}

TSharedPtr<SWidget> FPCGComponentVisualizer::GenerateContextMenu() const
{
	UE_LOG(LogPCGEditor, Warning, TEXT("FPCGComponentVisualizer::GenerateContextMenu"));
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, ComponentVisualizerActions);

	MenuBuilder.AddMenuEntry(FPCGComponentVisualizerCommands::Get().DeleteAllDeltas);
	MenuBuilder.AddMenuEntry(FPCGComponentVisualizerCommands::Get().DeleteSelectedDeltas);

	TSharedPtr<SWidget> MenuWidget = MenuBuilder.MakeWidget();
	return MenuWidget;
}

void FPCGComponentVisualizer::SetSelectedTransform(const FTransform& Transform)
{
	if (!LastPCGComponent.IsValid())
	{
		return;
	}

	if (FEditState* Selection = EditTarget.GetPtrOrNull(); Selection && EditTarget->PCGComponent.IsValid())
	{
		Selection->Transform = Transform;

		FPCGSourceDataContainer* DataContainer = EditTarget->PCGComponent->GetExecutionState().GetSourceDataContainer();

		FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(EditTarget->StorageKey);
		FPCGDeltaCollection* Collection = SharedStruct.IsValid()
											  ? SharedStruct.GetPtr<FPCGDeltaCollection>()
											  : nullptr;

		TInstancedStruct<FPCGDeltaBase>* DeltaInstancedStruct = Collection ? Collection->Find(EditTarget->DeltaKey) : nullptr;

		if (FPCGPointEditDelta* EditDelta = DeltaInstancedStruct ? DeltaInstancedStruct->GetMutablePtr<FPCGPointEditDelta>() : nullptr)
		{
			EditDelta->TransformOverride = Transform;
			EditTarget->bModified = true;
			DataContainer->MarkDirty();

			// TODO: This is needed here but why???
			LastPCGComponent->Modify();
			LastPCGComponent->GetGraphInstance()->GetMutablePCGGraph()->ForceNotificationForEditor(EPCGChangeType::ExternalModification);
		}
	}
}

void FPCGComponentVisualizer::RemoveAllDeltas()
{
	if (LastPCGComponent.IsValid())
	{
		FPCGSourceDataContainer* DataContainer = LastPCGComponent->GetExecutionState().GetSourceDataContainer();
		DataContainer->Empty();
		DataContainer->MarkDirty();

		// TODO: This is needed here but why???
		LastPCGComponent->Modify();
		LastPCGComponent->GetGraphInstance()->GetMutablePCGGraph()->ForceNotificationForEditor(EPCGChangeType::ExternalModification);
	}
	EndCurrentElementManualEditing();
}

void FPCGComponentVisualizer::RemoveSelectedDeltas()
{
	if (LastPCGComponent.IsValid() && EditTarget.IsSet())
	{
		FPCGSourceDataContainer* DataContainer = EditTarget->PCGComponent->GetExecutionState().GetSourceDataContainer();

		FSharedStruct SharedStruct = DataContainer->GetMutable<FPCGDeltaCollection>(EditTarget->StorageKey);
		if (FPCGDeltaCollection* Collection = SharedStruct.IsValid() ? SharedStruct.GetPtr<FPCGDeltaCollection>() : nullptr)
		{
			Collection->Remove(EditTarget->DeltaKey);
		}

		DataContainer->MarkDirty();
		EditTarget.Reset();
		EndCurrentElementManualEditing();

		// TODO: This is needed here but why???
		LastPCGComponent->Modify();
		LastPCGComponent->GetGraphInstance()->GetMutablePCGGraph()->ForceNotificationForEditor(EPCGChangeType::ExternalModification);
	}
}

bool FPCGComponentVisualizer::HasSelection() const
{
	return LastPCGComponent.IsValid() && EditTarget.IsSet();
}

void FPCGComponentVisualizer::EndCurrentElementManualEditing()
{
	if (EditTarget.IsSet())
	{
		if (!EditTarget->bWasInDelta && !EditTarget->bModified)
		{
			RemoveSelectedDeltas();
		}
	}

	EditTarget.Reset();
	ResetGizmo();
}

#undef LOCTEXT_NAMESPACE