// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletalMeshModelingToolsEditorMode.h"

#include "AttributeEditorTool.h"
#include "SkeletalMeshModelingToolsEditorModeToolkit.h"
#include "SkeletalMeshModelingToolsCommands.h"
#include "SkeletalMeshGizmoUtils.h"

#include "BaseGizmos/TransformGizmoUtil.h"
#include "EdMode.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "Features/IModularFeatures.h"

// Stylus support is currently disabled due to issues with the stylus plugin
// We are leaving the code in this cpp file, defined out, so that it is easier to bring back if/when the stylus plugin is improved.

#include "SkeletalMeshModelingToolsModule.h"
#include "Selection/SKMGeometrySelectionTransformTweaker.h"
#include "ViewportInteractions/SKMModelingToolsClickSelection.h"
#include "ViewportInteractions/SKMModelingToolsGeometryClickSelection.h"
#include "ViewportInteractions/SKMModelingToolsGeometryFrustumSelection.h"
#include "ViewportInteractions/SKMModelingToolsGeometryHoverInteraction.h"
#include "ViewportInteractions/SKMModelingToolsGeometrySoftSelectRadiusDrag.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"
#include "ViewportInteractions/ViewportMoveYawInteraction.h"
#include "ViewportInteractions/ViewportOrbitInteraction.h"
#include "Widgets/Notifications/SNotificationList.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkeletalMeshModelingToolsEditorMode)
#define ENABLE_STYLUS_SUPPORT 0

#if ENABLE_STYLUS_SUPPORT 
#include "IStylusInputModule.h"
#include "IStylusState.h"
#endif

#include "AnimationEditorViewportClient.h"
#include "ToolTargets/SkeletalMeshComponentToolTarget.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

#include "ConvertToPolygonsTool.h"
#include "DeformMeshPolygonsTool.h"
#include "DisplaceMeshTool.h"
#include "DynamicMeshSculptTool.h"
#include "EditMeshPolygonsTool.h"
#include "HoleFillTool.h"
#include "IPersonaPreviewScene.h"
#include "IPersonaToolkit.h"
#include "ISkeletalMeshEditor.h"
#include "LatticeDeformerTool.h"
#include "MeshAttributePaintTool.h"
#include "MeshGroupPaintTool.h"
#include "MeshSpaceDeformerTool.h"
#include "MeshVertexPaintTool.h"
#include "MeshVertexSculptTool.h"
#include "ModelingToolsManagerActions.h"
#include "OffsetMeshTool.h"
#include "PersonaModule.h"
#include "PolygonOnMeshTool.h"
#include "ProjectToTargetTool.h"
#include "RemeshMeshTool.h"
#include "RemoveOccludedTrianglesTool.h"
#include "SimplifyMeshTool.h"
#include "SkeletalMeshEditingCache.h"
#include "SkeletalMeshEditorUtils.h"
#include "SmoothMeshTool.h"
#include "ToolTargetManager.h"
#include "WeldMeshEdgesTool.h"

#include "SkeletalMeshNotifier.h"
#include "Animation/DebugSkelMeshComponent.h"
#include "Components/SKMBackedDynaMeshComponent.h"
#include "SkeletalMesh/RefSkeletonPoser.h"

#include "SkeletalMesh/SkeletalMeshEditingInterface.h"
#include "SkeletalMesh/SkeletonEditingTool.h"
#include "SkeletalMesh/SkinWeightsBindingTool.h"
#include "SkeletalMesh/SkinWeightsPaintTool.h"
#include "ToolTargets/SkeletalMeshToolTarget.h"
#include "ToolTargets/SKMBackedDynaMeshComponentToolTarget.h"

#include "ModelingToolsEditorModeSettings.h"
#include "Selection/GeometrySelectionManager.h"
#include "ModelingToolsEditorModeStyle.h"
#include "ToolMenus.h"
#include "SkeletalMeshToolMenuContext.h"
#include "Commands/ModifyGeometrySelectionCommand.h"
#include "Selection/SKMPreviewDynaMeshSelector.h"
#include "Widgets/Input/SSpinBox.h"

#define LOCTEXT_NAMESPACE "SkeletalMeshModelingToolsEditorMode"

#if ENABLE_STYLUS_SUPPORT
// FStylusStateTracker registers itself as a listener for stylus events and implements
// the IToolStylusStateProviderAPI interface, which allows MeshSurfacePointTool implementations
 // to query for the pen pressure.
//
// This is kind of a hack. Unfortunately the current Stylus module is a Plugin so it
// cannot be used in the base ToolsFramework, and we need this in the Mode as a workaround.
//
class FStylusStateTracker : public IStylusMessageHandler, public IToolStylusStateProviderAPI
{
public:
	const IStylusInputDevice* ActiveDevice = nullptr;
	int32 ActiveDeviceIndex = -1;

	bool bPenDown = false;
	float ActivePressure = 1.0;

	FStylusStateTracker()
	{
		UStylusInputSubsystem* StylusSubsystem = GEditor->GetEditorSubsystem<UStylusInputSubsystem>();
		StylusSubsystem->AddMessageHandler(*this);

		ActiveDevice = FindFirstPenDevice(StylusSubsystem, ActiveDeviceIndex);
		bPenDown = false;
	}

	virtual ~FStylusStateTracker()
	{
		if (GEditor)
		{
			if (UStylusInputSubsystem* StylusSubsystem = GEditor->GetEditorSubsystem<UStylusInputSubsystem>())
			{
				StylusSubsystem->RemoveMessageHandler(*this);
			}
		}
	}

	void OnStylusStateChanged(const FStylusState& NewState, int32 StylusIndex) override
	{
		if (ActiveDevice == nullptr)
		{
			UStylusInputSubsystem* StylusSubsystem = GEditor->GetEditorSubsystem<UStylusInputSubsystem>();
			ActiveDevice = FindFirstPenDevice(StylusSubsystem, ActiveDeviceIndex);
			bPenDown = false;
		}
		if (ActiveDevice != nullptr && ActiveDeviceIndex == StylusIndex)
		{
			bPenDown = NewState.IsStylusDown();
			ActivePressure = NewState.GetPressure();
		}
	}


	bool HaveActiveStylusState() const
	{
		return ActiveDevice != nullptr && bPenDown;
	}

	static const IStylusInputDevice* FindFirstPenDevice(const UStylusInputSubsystem* StylusSubsystem, int32& ActiveDeviceOut)
	{
		int32 NumDevices = StylusSubsystem->NumInputDevices();
		for (int32 k = 0; k < NumDevices; ++k)
		{
			const IStylusInputDevice* Device = StylusSubsystem->GetInputDevice(k);
			const TArray<EStylusInputType>& Inputs = Device->GetSupportedInputs();
			for (EStylusInputType Input : Inputs)
			{
				if (Input == EStylusInputType::Pressure)
				{
					ActiveDeviceOut = k;
					return Device;
				}
			}
		}
		return nullptr;
	}



	// IToolStylusStateProviderAPI implementation
	virtual float GetCurrentPressure() const override
	{
		return (ActiveDevice != nullptr && bPenDown) ? ActivePressure : 1.0f;
	}

};
#endif // ENABLE_STYLUS_SUPPORT

static void ShowEditorMessage(ELogVerbosity::Type InMessageType, const FText& InMessage)
{
	FNotificationInfo Notification(InMessage);
	Notification.bUseSuccessFailIcons = true;
	Notification.ExpireDuration = 5.0f;

	SNotificationItem::ECompletionState State = SNotificationItem::CS_Success;

	switch(InMessageType)
	{
	case ELogVerbosity::Warning:
		UE_LOG(LogSkeletalMeshModelingTools, Warning, TEXT("%s"), *InMessage.ToString());
		break;
	case ELogVerbosity::Error:
		State = SNotificationItem::CS_Fail;
		UE_LOG(LogSkeletalMeshModelingTools, Error, TEXT("%s"), *InMessage.ToString());
		break;
	default:
		break; // don't log anything unless a warning or error
	}
	
	FSlateNotificationManager::Get().AddNotification(Notification)->SetCompletionState(State);
}

namespace SkeletalMeshModelingToolsEditorModeLocals
{
	const FName ViewportToolbarExtensionOwnerName = "SkeletalMeshModelingToolsEditorModeViewportToolbar";
}


// NOTE: This is a simple proxy at the moment. In the future we want to pull in more of the 
// modeling tools as we add support in the skelmesh storage.

const FEditorModeID USkeletalMeshModelingToolsEditorMode::Id("SkeletalMeshModelingToolsEditorMode");

FSkeletalMeshModelingToolsEditorModeNotifier::FSkeletalMeshModelingToolsEditorModeNotifier(USkeletalMeshModelingToolsEditorMode* InEditorMode)
	:EditorMode(InEditorMode)
{
}

void FSkeletalMeshModelingToolsEditorModeNotifier::HandleNotification(const TArray<FName>& BoneNames, const ESkeletalMeshNotifyType InNotifyType)
{
	if (Notifying())
	{
		return;
	}

	switch (InNotifyType)
	{
	case ESkeletalMeshNotifyType::BonesSelected:
		EditorMode->SetSelectedBones(BoneNames);
		break;
	}
	
	Notify(BoneNames, InNotifyType);
}

FSkeletalMeshModelingToolsEditorModeBinding::FSkeletalMeshModelingToolsEditorModeBinding(USkeletalMeshModelingToolsEditorMode* InEditorMode)
	: EditorMode(InEditorMode)
{
}

TSharedPtr<ISkeletalMeshNotifier> FSkeletalMeshModelingToolsEditorModeBinding::GetNotifier()
{
	if (!Notifier)
	{
		Notifier = MakeShared<FSkeletalMeshModelingToolsEditorModeNotifier>(EditorMode.Get());
	}
	
	return Notifier;
}

ISkeletalMeshEditorBinding::NameFunction FSkeletalMeshModelingToolsEditorModeBinding::GetNameFunction()
{
	// unused;
	return {};
}

TArray<FName> FSkeletalMeshModelingToolsEditorModeBinding::GetSelectedBones() const
{
	return EditorMode->GetSelectedBones();
}

USkeletalMeshModelingToolsEditorMode::USkeletalMeshModelingToolsEditorMode() 
{
	Info = FEditorModeInfo(Id, LOCTEXT("SkeletalMeshEditingMode", "Skeletal Mesh Editing"), FSlateIcon(), false);
}


USkeletalMeshModelingToolsEditorMode::USkeletalMeshModelingToolsEditorMode(FVTableHelper& Helper) :
	UBaseLegacyWidgetEdMode(Helper)
{
	
}


USkeletalMeshModelingToolsEditorMode::~USkeletalMeshModelingToolsEditorMode()
{
	// Implemented in the CPP file so that the destructor for TUniquePtr<FStylusStateTracker> gets correctly compiled.
}


void USkeletalMeshModelingToolsEditorMode::Initialize()
{
	UBaseLegacyWidgetEdMode::Initialize();
	SetFlags(RF_Transactional);
}


void USkeletalMeshModelingToolsEditorMode::Enter()
{
	UEdMode::Enter();

	UEditorInteractiveToolsContext* EditorInteractiveToolsContext = GetInteractiveToolsContext(EToolsContextScope::Editor);
	bDeactivateOnPIEStartStateToRestore = EditorInteractiveToolsContext->GetDeactivateToolsOnPIEStart();
	EditorInteractiveToolsContext->SetDeactivateToolsOnPIEStart(false);

	UEditorInteractiveToolsContext* InteractiveToolsContext = GetInteractiveToolsContext();

	if (TObjectPtr<UToolTargetManager> ToolTargetManager = InteractiveToolsContext->TargetManager)
	{
		// Special tool target factory to support fast tool switch for supported tools
		USkeletalMeshBackedDynamicMeshComponentToolTargetFactory* SKMDynaMeshFactory = NewObject<USkeletalMeshBackedDynamicMeshComponentToolTargetFactory>(ToolTargetManager);
		SKMDynaMeshFactory->Init(this);
		
		ToolTargetManager->AddTargetFactory(SKMDynaMeshFactory);
		ToolTargetManager->AddTargetFactory( NewObject<USkeletalMeshReadOnlyToolTargetFactory>(ToolTargetManager) );	
	
	}

#if ENABLE_STYLUS_SUPPORT
	StylusStateTracker = MakeUnique<FStylusStateTracker>();
#endif
	// register gizmo helper
	UE::TransformGizmoUtil::RegisterTransformGizmoContextObject(InteractiveToolsContext);
	UE::SkeletalMeshGizmoUtils::RegisterTransformGizmoContextObject(InteractiveToolsContext);
	UE::SkeletalMeshEditorUtils::RegisterEditorContextObject(InteractiveToolsContext);

	const FModelingToolsManagerCommands& ToolManagerCommands = FModelingToolsManagerCommands::Get();

	RegisterTool(ToolManagerCommands.BeginPolyEditTool, TEXT("BeginPolyEditTool"), NewObject<UEditMeshPolygonsToolBuilder>());
	UEditMeshPolygonsToolBuilder* TriEditBuilder = NewObject<UEditMeshPolygonsToolBuilder>();
	TriEditBuilder->bTriangleMode = true;
	RegisterTool(ToolManagerCommands.BeginTriEditTool, TEXT("BeginTriEditTool"), TriEditBuilder);
	RegisterTool(ToolManagerCommands.BeginPolyDeformTool, TEXT("BeginPolyDeformTool"), NewObject<UDeformMeshPolygonsToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginHoleFillTool, TEXT("BeginHoleFillTool"), NewObject<UHoleFillToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginPolygonCutTool, TEXT("BeginPolyCutTool"), NewObject<UPolygonOnMeshToolBuilder>());

	RegisterTool(ToolManagerCommands.BeginSimplifyMeshTool, TEXT("BeginSimplifyMeshTool"), NewObject<USimplifyMeshToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginRemeshMeshTool, TEXT("BeginRemeshMeshTool"), NewObject<URemeshMeshToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginWeldEdgesTool, TEXT("BeginWeldEdgesTool"), NewObject<UWeldMeshEdgesToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginRemoveOccludedTrianglesTool, TEXT("BeginRemoveOccludedTrianglesTool"), NewObject<URemoveOccludedTrianglesToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginProjectToTargetTool, TEXT("BeginProjectToTargetTool"), NewObject<UProjectToTargetToolBuilder>());
	
	RegisterTool(ToolManagerCommands.BeginPolyGroupsTool, TEXT("BeginPolyGroupsTool"), NewObject<UConvertToPolygonsToolBuilder>());
	UMeshGroupPaintToolBuilder* MeshGroupPaintToolBuilder = NewObject<UMeshGroupPaintToolBuilder>();
#if ENABLE_STYLUS_SUPPORT 
	MeshGroupPaintToolBuilder->StylusAPI = StylusStateTracker.Get();
#endif
	RegisterTool(ToolManagerCommands.BeginMeshGroupPaintTool, TEXT("BeginMeshGroupPaintTool"), MeshGroupPaintToolBuilder);
	
	UMeshVertexSculptToolBuilder* MoveVerticesToolBuilder = NewObject<UMeshVertexSculptToolBuilder>();
#if ENABLE_STYLUS_SUPPORT
	MoveVerticesToolBuilder->StylusAPI = StylusStateTracker.Get();
#endif
	RegisterTool(ToolManagerCommands.BeginSculptMeshTool, TEXT("BeginSculptMeshTool"), MoveVerticesToolBuilder);

	UDynamicMeshSculptToolBuilder* DynaSculptToolBuilder = NewObject<UDynamicMeshSculptToolBuilder>();
	DynaSculptToolBuilder->bEnableRemeshing = true;
#if ENABLE_STYLUS_SUPPORT
	DynaSculptToolBuilder->StylusAPI = StylusStateTracker.Get();
#endif
	RegisterTool(ToolManagerCommands.BeginRemeshSculptMeshTool, TEXT("BeginRemeshSculptMeshTool"), DynaSculptToolBuilder);
	
	RegisterTool(ToolManagerCommands.BeginSmoothMeshTool, TEXT("BeginSmoothMeshTool"), NewObject<USmoothMeshToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginOffsetMeshTool, TEXT("BeginOffsetMeshTool"), NewObject<UOffsetMeshToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginMeshSpaceDeformerTool, TEXT("BeginMeshSpaceDeformerTool"), NewObject<UMeshSpaceDeformerToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginLatticeDeformerTool, TEXT("BeginLatticeDeformerTool"), NewObject<ULatticeDeformerToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginDisplaceMeshTool, TEXT("BeginDisplaceMeshTool"), NewObject<UDisplaceMeshToolBuilder>());

	RegisterTool(ToolManagerCommands.BeginAttributeEditorTool, TEXT("BeginAttributeEditorTool"), NewObject<UAttributeEditorToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginMeshAttributePaintTool, TEXT("BeginMeshAttributePaintTool"), NewObject<UMeshAttributePaintToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginMeshVertexPaintTool, TEXT("BeginMeshVertexPaintTool"), NewObject<UMeshVertexPaintToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginSkinWeightsPaintTool, TEXT("BeginSkinWeightsPaintTool"), NewObject<USkinWeightsPaintToolBuilder>());
	RegisterTool(ToolManagerCommands.BeginSkinWeightsBindingTool, TEXT("BeginSkinWeightsBindingTool"), NewObject<USkinWeightsBindingToolBuilder>());

	// Skeleton Editing
	RegisterTool(ToolManagerCommands.BeginSkeletonEditingTool, TEXT("BeginSkeletonEditingTool"), NewObject<USkeletonEditingToolBuilder>());

	// register extensions
	RegisterExtensions();
	
	// highlights skin weights tool by default
	GetInteractiveToolsContext()->ToolManager->SelectActiveToolType(EToolSide::Left, TEXT("BeginSkinWeightsPaintTool"));

	// record switching behavior to restore on exit
	ToolSwitchModeToRestoreOnExit = GetInteractiveToolsContext()->ToolManager->GetToolSwitchMode();
	// default to NOT applying changes to skeletal meshes when switching between tools without accepting
	GetInteractiveToolsContext()->ToolManager->SetToolSwitchMode(EToolManagerToolSwitchMode::CancelIfAble);

	GetInteractiveToolsContext()->ToolManager->OnToolPostBuild.AddUObject(this, &USkeletalMeshModelingToolsEditorMode::OnToolPostBuild);
	GetInteractiveToolsContext()->ToolManager->OnToolEndedWithStatus.AddUObject(this, &USkeletalMeshModelingToolsEditorMode::OnToolEndedWithStatus);

	InitializeGeometrySelectionSystems();
	PopulateViewportToolbar();

	if (UModeManagerInteractiveToolsContext* const ModeManagerInteractiveToolsContext = GetModeManager()->GetInteractiveToolsContext())
	{
		ModeManagerInteractiveToolsContext->OnBuildViewportInteractions().AddUObject(this, &USkeletalMeshModelingToolsEditorMode::OnBuildViewportInteractions);
		ModeManagerInteractiveToolsContext->PostBuildViewportInteractions().AddUObject(this, &USkeletalMeshModelingToolsEditorMode::PostBuildViewportInteractions);
	}

	
	CacheChangeCountWatcher.Initialize(
		[this]()
			{
				if (GetCurrentEditingCache())
				{
					return GetCurrentEditingCache()->GetEditingMeshComponent()->GetChangeCount();
				}
				return 0;
			},
		[&](int32 ChangeCount)
			{
				TypedToolkit.Pin()->RefreshMorphTargetManager();
				SelectionTransformTweaker->UpdateSelectionFrameTransform();
			},
		0);
	
	SkeletonTreeHostStateUpdater.Initialize(
		[this]()
			{
				FSkeletonTreeHostStateFactors State;
				State.bEnableDynamicMeshSkeleton = GetCurrentEditingCache() ? GetCurrentEditingCache()->IsDynamicMeshSkeletonEnabled() : false;
				State.bIsUsingToolSkeletonWidget = bIsUsingToolSkeletonWidget;
				State.bActiveToolModifiesSkeleton = bActiveToolModifiesSkeleton;
				return State;
			},
		[this](const FSkeletonTreeHostStateFactors& State)
			{
				if (TypedToolkit.IsValid())
				{
					if (State.bActiveToolModifiesSkeleton)
					{
						TypedToolkit.Pin()->DisableEditingCacheSkeletonCommands();
					}
					else
					{
						if (State.bEnableDynamicMeshSkeleton)
						{
							TypedToolkit.Pin()->EnableDynamicMeshSkeletonCommands();
						}
						else
						{
							TypedToolkit.Pin()->EnableSkeletalMeshSkeletonCommands();
						}	
					}
					
					if (State.bIsUsingToolSkeletonWidget)
					{
						TypedToolkit.Pin()->ShowToolSkeletonTree();
					}
					else
					{
						if (State.bEnableDynamicMeshSkeleton)
						{
							TypedToolkit.Pin()->ShowDynamicMeshSkeletonTree();
						}
						else
						{
							TypedToolkit.Pin()->ShowSkeletalMeshSkeletonTree();
						}
					}
				}
			},
		FSkeletonTreeHostStateFactors());
	
	CacheSkeletonChangeCountWatcher.Initialize(
		[this]()
			{
				if (GetCurrentEditingCache())
				{
					return GetCurrentEditingCache()->GetEditingMeshComponent()->GetSkeletonChangeTracker().GetChangeCount();
				}
				return 0;
			},
		[this](int32 ChangeCount)
			{
				if (GetCurrentEditingCache())
				{
					SkeletonReader->ExternalUpdate(GetCurrentEditingCache()->GetEditingMeshComponent()->GetRefSkeleton());
					GetModeBinding()->GetNotifier()->Notify({}, ESkeletalMeshNotifyType::HierarchyChanged);
				}
			},
		0);

	GeometrySelectionStateWatcher.Initialize(
		[this]()
			{
				return IsGeometrySelectionActive();
			},
		[this](bool InActive)
			{
				if (GetCurrentEditingCache())
				{
					GetCurrentEditingCache()->ToggleForceEnableDynamicMesh(InActive);
				}
				DesiredSkeletonState.bManipulation = !InActive;
				ToggleGeometrySelectionViewportInteractions(InActive);
			},
		IsGeometrySelectionActive());
	
	SkeletonStateUpdater.Initialize(
		[this]()
			{
				return GetSkeletonStateFactors();
			},
		[this](FSkeletonStateFactors InFactors)
			{
				if (GetCurrentEditingCache())
				{
					const bool bManipulation = !InFactors.bIsGeometrySelectionActive && InFactors.DesiredSkeletonState.bManipulation;
					GetCurrentEditingCache()->ToggleBoneManipulation(bManipulation);

					ESkeletonDrawMode SkeletonDrawMode = ESkeletonDrawMode::Hidden; 
					if (InFactors.DesiredSkeletonState.bVisible)
					{
						SkeletonDrawMode = ESkeletonDrawMode::Default;
						
						if (InFactors.bIsGeometrySelectionActive)
						{
							SkeletonDrawMode = ESkeletonDrawMode::GreyedOut;
						}
					}
					GetCurrentEditingCache()->SetSkeletonDrawMode(SkeletonDrawMode);
					
				}
			},
		GetSkeletonStateFactors());
}

UDebugSkelMeshComponent* USkeletalMeshModelingToolsEditorMode::GetSkelMeshComponent() const
{
	if (!Editor.IsValid())
	{
		return nullptr;
	}
	
	TSharedRef<class IPersonaToolkit> PersonaToolKit = Editor.Pin()->GetPersonaToolkit();
	return PersonaToolKit->GetPreviewMeshComponent();
}


TSharedPtr<FTabManager> USkeletalMeshModelingToolsEditorMode::GetAssociatedTabManager()
{
	if (Editor.IsValid())
	{
		return Editor.Pin()->GetAssociatedTabManager();
	}

	return nullptr;
}

void USkeletalMeshModelingToolsEditorMode::BindToolSkeletonTree(ISkeletalMeshEditingInterface* InEditingInterface)
{
	bActiveToolModifiesSkeleton = InEditingInterface->CanModifySkeleton();
	if (InEditingInterface->CanModifySkeleton())
	{
		// If the tool owns/modifies a skeleton, it should directly interface with the tool skeleton tree, so unbind notifier for the editing cache skeleton
		EditingCacheNotifierBindScope.Reset();
		GetCurrentEditingCache()->GetNotifier()->HandleNotification({}, ESkeletalMeshNotifyType::BonesSelected);
	}
	
	bIsUsingToolSkeletonWidget = TypedToolkit.Pin()->BindToolSkeletonTree(InEditingInterface);
}

void USkeletalMeshModelingToolsEditorMode::UnbindToolSkeletonTree()
{
	TypedToolkit.Pin()->UnbindToolSkeletonTree();
	if (!EditingCacheNotifierBindScope.IsValid())
	{
		EditingCacheNotifierBindScope.Reset(
			new FSkeletalMeshNotifierBindScope(
				GetModeBinding()->GetNotifier(),
				GetCurrentEditingCache()->GetNotifier()));

		GetCurrentEditingCache()->GetNotifier()->HandleNotification({}, ESkeletalMeshNotifyType::HierarchyChanged);
		GetCurrentEditingCache()->GetNotifier()->HandleNotification(GetSelectedBones(), ESkeletalMeshNotifyType::BonesSelected);
	}

	bIsUsingToolSkeletonWidget = false;
	bActiveToolModifiesSkeleton = false;
}


void USkeletalMeshModelingToolsEditorMode::ToggleBoneManipulation(bool bEnable)
{
	DesiredSkeletonState.bManipulation = bEnable;
}

USkeletonModifier* USkeletalMeshModelingToolsEditorMode::GetSkeletonReader()
{
	return SkeletonReader;
}

void USkeletalMeshModelingToolsEditorMode::SetSelectedBones(const TArray<FName>& InSelectedBones)
{
	SelectedBones = InSelectedBones;
}

TArray<FName> USkeletalMeshModelingToolsEditorMode::GetSelectedBones() const 
{
	return SelectedBones;
}

FName USkeletalMeshModelingToolsEditorMode::GetEditingMorphTarget()
{
	if (!GetCurrentEditingCache())
	{
		return NAME_None;
	}
	
	if (!GetCurrentEditingCache()->GetMorphTargets().Contains(EditingMorphTarget))
	{
		return NAME_None;
	}

	return EditingMorphTarget;
}



void USkeletalMeshModelingToolsEditorMode::HandleSetEditingMorphTarget(FName InMorphTarget)
{
	// Such that EditingMorphTarget is recorded for undo/redo 
	Modify();
	FName OldEditingMorphTarget = EditingMorphTarget;
	EditingMorphTarget = InMorphTarget;

	GetCurrentEditingCache()->ClearMorphTargetOverride(OldEditingMorphTarget);
	GetCurrentEditingCache()->OverrideMorphTargetWeight(EditingMorphTarget, 1.0f);
}



TArray<FName> USkeletalMeshModelingToolsEditorMode::GetMorphTargets()
{
	if (!GetCurrentEditingCache())
	{
		return {};
	}
	return GetCurrentEditingCache()->GetMorphTargets();
}

float USkeletalMeshModelingToolsEditorMode::GetMorphTargetWeight(FName MorphTarget)
{
	if (!GetCurrentEditingCache())
	{
		return 0; 
	}
	
	return GetCurrentEditingCache()->GetMorphTargetWeight(MorphTarget);
}

FName USkeletalMeshModelingToolsEditorMode::HandleAddMorphTarget(FName InName)
{
	FName NewMorphTarget = GetCurrentEditingCache()->AddMorphTarget(InName);
	
	HandleSetEditingMorphTarget(NewMorphTarget);
	
	return NewMorphTarget;
}

FName USkeletalMeshModelingToolsEditorMode::HandleRenameMorphTarget(FName OldName, FName NewName)
{
	return GetCurrentEditingCache()->RenameMorphTarget(OldName, NewName);
}

void USkeletalMeshModelingToolsEditorMode::HandleRemoveMorphTargets(const TArray<FName>& Names)
{
	GetCurrentEditingCache()->RemoveMorphTargets(Names);
}

TArray<FName> USkeletalMeshModelingToolsEditorMode::HandleDuplicateMorphTargets(const TArray<FName>& Names)
{
	return GetCurrentEditingCache()->DuplicateMorphTargets(Names);
}

void USkeletalMeshModelingToolsEditorMode::HandleMirrorMorphTarget(FName Name)
{
	GetCurrentEditingCache()->MirrorMorphTargets({Name});
}

void USkeletalMeshModelingToolsEditorMode::HandleSetMorphTargetWeight(FName MorphTarget, float Weight)
{
	return GetCurrentEditingCache()->HandleSetMorphTargetWeight(MorphTarget, Weight);
}

bool USkeletalMeshModelingToolsEditorMode::GetMorphTargetAutoFill(FName MorphTarget)
{
	if (!GetCurrentEditingCache())
	{
		return false; 
	}
	
	return GetCurrentEditingCache()->GetMorphTargetAutoFill(MorphTarget);
}

void USkeletalMeshModelingToolsEditorMode::HandleSetMorphTargetAutoFill(FName MorphTarget, bool bAutoFill, float PreviousOverrideWeight)
{
	return GetCurrentEditingCache()->HandleSetMorphTargetAutoFill(MorphTarget, bAutoFill, PreviousOverrideWeight);
}


void USkeletalMeshModelingToolsEditorMode::Exit()
{
	if (UModeManagerInteractiveToolsContext* const ModeManagerInteractiveToolsContext = GetModeManager()->GetInteractiveToolsContext())
	{
		ModeManagerInteractiveToolsContext->OnBuildViewportInteractions().RemoveAll(this);
		ModeManagerInteractiveToolsContext->PostBuildViewportInteractions().RemoveAll(this);
	}
	
	RemoveViewportToolbarExtensions();


	SelectionTransformTweaker->Shutdown();
	
	// Shutdown SelectionManager. Wait until after Tool shutdown in case some restore-selection
	// is involved (although since we are exiting Mode this currently would never matter)
	if (SelectionManager != nullptr)
	{
		SelectionManager->ClearSelection();
		SelectionManager->Shutdown();		// will clear active targets
		SelectionManager = nullptr;
	}

	if (GetCurrentEditingCache())
	{
		GetCurrentEditingCache()->ApplyChanges();
		GetCurrentEditingCache()->Destroy();
		CurrentEditingCache = nullptr;
	}
	
	UEditorInteractiveToolsContext* InteractiveToolsContext = GetInteractiveToolsContext();
	UE::TransformGizmoUtil::DeregisterTransformGizmoContextObject(InteractiveToolsContext);
	UE::SkeletalMeshGizmoUtils::UnregisterTransformGizmoContextObject(InteractiveToolsContext);
	UE::SkeletalMeshEditorUtils::UnregisterEditorContextObject(InteractiveToolsContext);
	
	UEditorInteractiveToolsContext* EditorInteractiveToolsContext = GetInteractiveToolsContext(EToolsContextScope::Editor);
	EditorInteractiveToolsContext->SetDeactivateToolsOnPIEStart(bDeactivateOnPIEStartStateToRestore);

	// restore previous tool switching behavior
	GetInteractiveToolsContext()->ToolManager->SetToolSwitchMode(ToolSwitchModeToRestoreOnExit);

	if (Editor.IsValid())
	{
		Editor.Pin()->OnPreSaveAsset().RemoveAll(this);
		Editor.Pin()->OnPreSaveAssetAs().RemoveAll(this);
	}

	if (SkeletalMesh.IsValid())
	{
		SkeletalMesh->GetOnPreMeshChange().RemoveAll(this);
		SkeletalMesh->GetOnMeshChanged().RemoveAll(this);
	}
	
#if ENABLE_STYLUS_SUPPORT
	StylusStateTracker = nullptr;
#endif

	UEdMode::Exit();
}

void USkeletalMeshModelingToolsEditorMode::Render(const FSceneView* View, FViewport* Viewport, FPrimitiveDrawInterface* PDI)
{
	Super::Render(View, Viewport, PDI);

	if (GetCurrentEditingCache())
	{
		auto SetBoneDrawConfig = [Viewport](FSkelDebugDrawConfig& Config)
			{
				if (const FAnimationViewportClient* AnimViewportClient = static_cast<FAnimationViewportClient*>(Viewport->GetClient()))
				{
					Config.BoneDrawMode = AnimViewportClient->GetBoneDrawMode();
					Config.BoneDrawSize = AnimViewportClient->GetBoneDrawSize();
				}
			};
		GetCurrentEditingCache()->Render(PDI, SetBoneDrawConfig);
	}
}

void USkeletalMeshModelingToolsEditorMode::RegisterExtensions()
{
	TArray<ISkeletalMeshModelingModeToolExtension*> Extensions = IModularFeatures::Get().GetModularFeatureImplementations<ISkeletalMeshModelingModeToolExtension>(
		ISkeletalMeshModelingModeToolExtension::GetModularFeatureName());
	if (Extensions.IsEmpty())
	{
		return;
	}

	UEditorInteractiveToolsContext* ToolsContext = GetInteractiveToolsContext();
	
	FExtensionToolQueryInfo ExtensionQueryInfo;
	ExtensionQueryInfo.ToolsContext = ToolsContext;
	ExtensionQueryInfo.AssetAPI = nullptr;
#if ENABLE_STYLUS_SUPPORT
	ExtensionQueryInfo.StylusAPI = StylusStateTracker.Get();
#endif

	for (ISkeletalMeshModelingModeToolExtension* Extension: Extensions)
	{
		TArray<FExtensionToolDescription> ToolSet;
		Extension->GetExtensionTools(ExtensionQueryInfo, ToolSet);
		for (const FExtensionToolDescription& ToolInfo : ToolSet)
		{
			RegisterTool(ToolInfo.ToolCommand, ToolInfo.ToolName.ToString(), ToolInfo.ToolBuilder);
			ExtensionToolToInfo.Add(ToolInfo.ToolName.ToString(), ToolInfo);
		}

		TArray<TSubclassOf<UToolTargetFactory>> ExtensionToolTargetFactoryClasses;
		if (Extension->GetExtensionToolTargets(ExtensionToolTargetFactoryClasses))
		{
			for (const TSubclassOf<UToolTargetFactory>& ExtensionTargetFactoryClass : ExtensionToolTargetFactoryClasses)
			{
				ToolsContext->TargetManager->AddTargetFactory(NewObject<UToolTargetFactory>(GetToolManager(), ExtensionTargetFactoryClass.Get()));
			}
		}
	}
}

bool USkeletalMeshModelingToolsEditorMode::TryGetExtensionToolCommandGetter(
	UInteractiveToolManager* InManager, const UInteractiveTool* InTool, 
	TFunction<const UE::IInteractiveToolCommandsInterface& ()>& GetterOut) const
{
	if (!ensure(InManager && InTool)
		|| InManager->GetActiveTool(EToolSide::Mouse) != InTool)
	{
		return false;
	}

	const FString ToolName = InManager->GetActiveToolName(EToolSide::Mouse);
	if (ToolName.IsEmpty())
	{
		return false;
	}

	const FExtensionToolDescription* ToolDescription = ExtensionToolToInfo.Find(ToolName);
	if (!ToolDescription || !ToolDescription->ToolCommandsGetter)
	{
		return false;
	}
	
	GetterOut = ToolDescription->ToolCommandsGetter;
	return true;
}

UGeometrySelectionManager* USkeletalMeshModelingToolsEditorMode::GetSelectionManager()
{
	return SelectionManager;
}

void USkeletalMeshModelingToolsEditorMode::InitializeGeometrySelectionSystems()
{
	TWeakObjectPtr<USkeletalMeshModelingToolsEditorMode> WeakThis(this);
	
	const FModelingToolsManagerCommands& ToolManagerCommands = FModelingToolsManagerCommands::Get();
	
	const TSharedRef<FUICommandList>& CommandList = Toolkit->GetToolkitCommands();
	
	// set up SelectionManager and register known factory types
	SelectionManager = NewObject<UGeometrySelectionManager>(GetToolManager());
	SelectionManager->Initialize(GetInteractiveToolsContext(), GetToolManager()->GetContextTransactionsAPI());
	{
		TUniquePtr<FSkeletalMeshPreviewDynamicMeshSelectorFactory> SelectorFactory =  MakeUnique<FSkeletalMeshPreviewDynamicMeshSelectorFactory>();
		SelectorFactory->Init(this);
		SelectionManager->RegisterSelectorFactory(MoveTemp(SelectorFactory));
	}

	SelectionTransformTweaker= NewObject<USkeletalMeshGeometrySelectionTransformTweaker>();
	SelectionTransformTweaker->Setup(SelectionManager);
	
	const UModelingToolsModeCustomizationSettings* ModelingEditorSettings = GetDefault<UModelingToolsModeCustomizationSettings>();
	
	// Colors initialized here any time Modeling mode is entered
	SelectionManager->SetSelectionColors(ModelingEditorSettings->UnselectedColor, ModelingEditorSettings->HoverOverSelectedColor, ModelingEditorSettings->HoverOverUnselectedColor, ModelingEditorSettings->GeometrySelectedColor, ModelingEditorSettings->GeometrySoftSelectedColor);

	// This function registers and tracks an active UGeometrySelectionEditCommand and it's associated UICommand
	auto RegisterSelectionCommand = [this, &CommandList](UGeometrySelectionEditCommand* Command, TSharedPtr<FUICommandInfo> UICommand, bool bAlwaysVisible)
	{
		ModelingModeCommands.Add(Command);
		CommandList->MapAction(UICommand,
			FExecuteAction::CreateUObject(GetSelectionManager(), &UGeometrySelectionManager::ExecuteSelectionCommand, Command),
			FCanExecuteAction::CreateUObject(GetSelectionManager(), &UGeometrySelectionManager::CanExecuteSelectionCommand, Command),
			FIsActionChecked(),
			(bAlwaysVisible) ? FIsActionButtonVisible() : 
				FIsActionButtonVisible::CreateUObject(GetSelectionManager(), &UGeometrySelectionManager::CanExecuteSelectionCommand, Command),
			EUIActionRepeatMode::RepeatDisabled);
	};

	// Create and register InteractiveCommands for mesh selections
	RegisterSelectionCommand(NewObject<UModifyGeometrySelectionCommand>(), ToolManagerCommands.BeginSelectionAction_SelectAll, true);
	RegisterSelectionCommand(NewObject<UModifyGeometrySelectionCommand_Invert>(), ToolManagerCommands.BeginSelectionAction_Invert, true);
	RegisterSelectionCommand(NewObject<UModifyGeometrySelectionCommand_ExpandToConnected>(), ToolManagerCommands.BeginSelectionAction_ExpandToConnected, true);
	RegisterSelectionCommand(NewObject<UModifyGeometrySelectionCommand_InvertConnected>(), ToolManagerCommands.BeginSelectionAction_InvertConnected, true);
	RegisterSelectionCommand(NewObject<UModifyGeometrySelectionCommand_Expand>(), ToolManagerCommands.BeginSelectionAction_Expand, true);
	RegisterSelectionCommand(NewObject<UModifyGeometrySelectionCommand_Contract>(), ToolManagerCommands.BeginSelectionAction_Contract, true);




	GetInteractiveToolsContext()->OnRender.AddUObject(this, &USkeletalMeshModelingToolsEditorMode::OnToolContextRender);
	GetInteractiveToolsContext()->OnDrawHUD.AddUObject(this, &USkeletalMeshModelingToolsEditorMode::OnToolContextDrawHUD);


	// Register Frame Modes
	auto ToggleFromGeometryAction = [WeakThis](EModelingSelectionInteraction_LocalFrameMode LocalFrameMode)
		{
			return FUIAction(
				FExecuteAction::CreateLambda([WeakThis, LocalFrameMode]
				{
					if (!WeakThis.IsValid())
					{
						return;
					}
					WeakThis->SelectionTransformTweaker->SetLocalFrameMode(LocalFrameMode);
					UModelingToolsModeCustomizationSettings* ModelingEditorSettings = GetMutableDefault<UModelingToolsModeCustomizationSettings>();
					ModelingEditorSettings->LastMeshSelectionLocalFrameMode = static_cast<int>(LocalFrameMode);
					ModelingEditorSettings->SaveConfig();
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([WeakThis, LocalFrameMode]()
				{
					if (!WeakThis.IsValid())
					{
						return false;
					}
					return WeakThis->SelectionTransformTweaker->GetLocalFrameMode() == LocalFrameMode;
				}));
		};
	
	CommandList->MapAction(ToolManagerCommands.SelectionLocalFrameMode_Geometry,
		ToggleFromGeometryAction(EModelingSelectionInteraction_LocalFrameMode::FromGeometry));
	CommandList->MapAction(ToolManagerCommands.SelectionLocalFrameMode_Object,
		ToggleFromGeometryAction( EModelingSelectionInteraction_LocalFrameMode::FromObject));
	
	// Register Selection Hit Back Faces Toggle
	FUIAction ToggleHitBackFacesAction = FUIAction(
		FExecuteAction::CreateLambda([WeakThis]
		{
			UModelingToolsModeCustomizationSettings* ModelingEditorSettings = GetMutableDefault<UModelingToolsModeCustomizationSettings>();
			ModelingEditorSettings->bMeshSelectionHitBackFaces = !ModelingEditorSettings->bMeshSelectionHitBackFaces;
			WeakThis->SelectionManager->SetHitBackFaces(ModelingEditorSettings->bMeshSelectionHitBackFaces);
			ModelingEditorSettings->SaveConfig();
		}),
		FCanExecuteAction(),
		FIsActionChecked::CreateLambda([WeakThis]()
		{
			if (!WeakThis.IsValid())
			{
				return false;
			}
			return WeakThis->SelectionManager->GetHitBackFaces();
		}));
	CommandList->MapAction(ToolManagerCommands.SelectionHitBackFaces, ToggleHitBackFacesAction);

	// Register Soft Selection Toggle
	FUIAction ToggleSoftSelectionAction = FUIAction(
		FExecuteAction::CreateLambda([WeakThis]
		{
			if (!WeakThis.IsValid())
			{
				return;
			}
			bool bIsSoftSelectionEnabled = WeakThis->SelectionManager->IsSoftSelectionEnabled();
			WeakThis->SelectionManager->SetSoftSelectionEnabled(!bIsSoftSelectionEnabled);
		}),
		FCanExecuteAction(),
		FIsActionChecked::CreateLambda([WeakThis]()
		{
			if (!WeakThis.IsValid())
			{
				return false;
			}
			return WeakThis->SelectionManager->IsSoftSelectionEnabled();
		}));
	CommandList->MapAction(ToolManagerCommands.SelectionEnableSoftSelection, ToggleSoftSelectionAction);

	// Register Morph Target operations
	FUIAction MirrorEditingMorphTargetAction = FUIAction(
		FExecuteAction::CreateLambda([WeakThis]
		{
			if (!WeakThis.IsValid() || !WeakThis->GetToolManager() || !WeakThis->GetToolManager()->GetContextTransactionsAPI())
			{
				return;
			}
				
			FName MorphTargetName = WeakThis->GetEditingMorphTarget();
			FText Title = FText::Format( LOCTEXT("MirrorEditingMorphTransaction", "Mirror {0}"), FText::FromName(MorphTargetName));
			IToolsContextTransactionsAPI* TransactionsAPI = WeakThis->GetToolManager()->GetContextTransactionsAPI();
			TransactionsAPI->BeginUndoTransaction(Title);
				
			WeakThis->HandleMirrorMorphTarget(MorphTargetName);
				
			TransactionsAPI->EndUndoTransaction();
		}),
		FCanExecuteAction::CreateLambda([WeakThis]()
		{
			if (!WeakThis.IsValid())
			{
				return false;
			}
			return WeakThis->GetEditingMorphTarget() != NAME_None && WeakThis->IsGeometrySelectionActive();
		}));
	CommandList->MapAction(FSkeletalMeshModelingToolsCommands::Get().MirrorEditingMorphTarget, MirrorEditingMorphTargetAction);
	
	// set up selection type toggles
	auto RegisterSelectionMode = [WeakThis](UGeometrySelectionManager::EMeshTopologyMode TopoMode, UE::Geometry::EGeometryElementType ElementMode, TSharedPtr<FUICommandInfo> UICommand)
	{
		WeakThis->Toolkit->GetToolkitCommands()->MapAction(UICommand,
			FExecuteAction::CreateLambda([WeakThis, TopoMode, ElementMode]() {
				if ( WeakThis.IsValid() && WeakThis->GetToolManager() && WeakThis->GetToolManager()->GetContextTransactionsAPI())
				{
					IToolsContextTransactionsAPI* TransactionsAPI = WeakThis->GetToolManager()->GetContextTransactionsAPI();
					TransactionsAPI->BeginUndoTransaction(LOCTEXT("ChangeSelectionMode", "Selection Mode"));
					WeakThis->SelectionManager->SetMeshSelectionTypeAndMode(ElementMode, TopoMode,  TopoMode != UGeometrySelectionManager::EMeshTopologyMode::None);
					TransactionsAPI->EndUndoTransaction();
					
					if (UModelingToolsModeCustomizationSettings* ModelingEditorSettings = GetMutableDefault<UModelingToolsModeCustomizationSettings>())
					{
						ModelingEditorSettings->LastMeshSelectionTopologyMode = static_cast<int>(TopoMode);
						ModelingEditorSettings->LastMeshSelectionElementType = static_cast<int>(ElementMode);
						ModelingEditorSettings->SaveConfig();
					}
					
					
				}
			}),
			FCanExecuteAction::CreateLambda([WeakThis]()
			{
				if (!WeakThis.IsValid())
				{
					return false;
				}
				return WeakThis->bAllowGeometrySelection;
			}),
			FIsActionChecked::CreateLambda([WeakThis, TopoMode, ElementMode]()
				{
					if (!WeakThis.IsValid() || !WeakThis->SelectionManager)
					{
						return false;
					}
					return WeakThis->SelectionManager->GetMeshTopologyMode() == TopoMode && WeakThis->SelectionManager->GetSelectionElementType() == ElementMode;
				}),
			EUIActionRepeatMode::RepeatDisabled);
	};
	{
		RegisterSelectionMode(UGeometrySelectionManager::EMeshTopologyMode::None, UGeometrySelectionManager::EGeometryElementType::Face, ToolManagerCommands.MeshSelectionModeAction_NoSelection);
		RegisterSelectionMode(UGeometrySelectionManager::EMeshTopologyMode::Triangle, UGeometrySelectionManager::EGeometryElementType::Face, ToolManagerCommands.MeshSelectionModeAction_MeshTriangles);
		RegisterSelectionMode(UGeometrySelectionManager::EMeshTopologyMode::Triangle, UGeometrySelectionManager::EGeometryElementType::Vertex, ToolManagerCommands.MeshSelectionModeAction_MeshVertices);
		RegisterSelectionMode(UGeometrySelectionManager::EMeshTopologyMode::Triangle, UGeometrySelectionManager::EGeometryElementType::Edge, ToolManagerCommands.MeshSelectionModeAction_MeshEdges);
		RegisterSelectionMode(UGeometrySelectionManager::EMeshTopologyMode::Polygroup, UGeometrySelectionManager::EGeometryElementType::Face, ToolManagerCommands.MeshSelectionModeAction_GroupFaces);
		RegisterSelectionMode(UGeometrySelectionManager::EMeshTopologyMode::Polygroup, UGeometrySelectionManager::EGeometryElementType::Vertex, ToolManagerCommands.MeshSelectionModeAction_GroupCorners);
		RegisterSelectionMode(UGeometrySelectionManager::EMeshTopologyMode::Polygroup, UGeometrySelectionManager::EGeometryElementType::Edge, ToolManagerCommands.MeshSelectionModeAction_GroupEdges);
	}
}

void USkeletalMeshModelingToolsEditorMode::PopulateViewportToolbar()
{
	using namespace SkeletalMeshModelingToolsEditorModeLocals;
	FToolMenuOwnerScoped ScopeOwner(ViewportToolbarExtensionOwnerName);
	UToolMenu* const Menu = UToolMenus::Get()->ExtendMenu("AnimationEditor.ViewportToolbar");

	TWeakObjectPtr<USkeletalMeshModelingToolsEditorMode> WeakThis(this);
	
	FToolMenuSection& MeshElementSelectionMenu = Menu->FindOrAddSection("Left");
	FToolMenuEntry Entry = FToolMenuEntry::InitSubMenu(
		"Mesh Element Selection",
		LOCTEXT("MeshElementSelectionSubmenuLabel", "Mesh Element Selection"),
		LOCTEXT("MeshElementSelectionSubmenuTooltip", "Mesh Element Selection settings in the viewport"),
		FNewToolMenuDelegate::CreateLambda([WeakThis, WeakCommandList = Toolkit->GetToolkitCommands().ToWeakPtr()](UToolMenu* Submenu) -> void
		{
			FToolMenuSection& MeshElementSelectionOptionsSection =
			Submenu->FindOrAddSection("Element Selection", LOCTEXT("ElementSelectionLabel", "Element Selection"));
			if (const TSharedPtr<const FUICommandList>& CommandList = WeakCommandList.Pin())
			{
				auto CreateToolMenuEntry = [&CommandList, &MeshElementSelectionOptionsSection](const TSharedPtr<FUICommandInfo>& Command)
				{
					FToolMenuEntry MESMode = FToolMenuEntry::InitMenuEntryWithCommandList( Command, CommandList );
					MESMode.SetShowInToolbarTopLevel(true); // add button to toolbar
					MeshElementSelectionOptionsSection.AddEntry(MESMode);
				};

				// add all Mesh Element Selection modes
				CreateToolMenuEntry(FModelingToolsManagerCommands::Get().MeshSelectionModeAction_NoSelection);
				MeshElementSelectionOptionsSection.AddSeparator(NAME_None);
				CreateToolMenuEntry(FModelingToolsManagerCommands::Get().MeshSelectionModeAction_MeshVertices);
				CreateToolMenuEntry(FModelingToolsManagerCommands::Get().MeshSelectionModeAction_MeshEdges);
				CreateToolMenuEntry(FModelingToolsManagerCommands::Get().MeshSelectionModeAction_MeshTriangles);
				MeshElementSelectionOptionsSection.AddSeparator(NAME_None);
				CreateToolMenuEntry(FModelingToolsManagerCommands::Get().MeshSelectionModeAction_GroupCorners);
				CreateToolMenuEntry(FModelingToolsManagerCommands::Get().MeshSelectionModeAction_GroupEdges);
				CreateToolMenuEntry(FModelingToolsManagerCommands::Get().MeshSelectionModeAction_GroupFaces);

				// Section for Selection Edits
				{
					FToolMenuSection& SelectionEditsSection =
						Submenu->FindOrAddSection("SelectionEdits", LOCTEXT("SelectionEditsLabel", "Selection Edits"));

					SelectionEditsSection.AddEntry(
					FToolMenuEntry::InitMenuEntryWithCommandList(
						FModelingToolsManagerCommands::Get().BeginSelectionAction_SelectAll, CommandList));
					SelectionEditsSection.AddEntry(
					FToolMenuEntry::InitMenuEntryWithCommandList(
						FModelingToolsManagerCommands::Get().BeginSelectionAction_ExpandToConnected, CommandList));
					SelectionEditsSection.AddEntry(
					FToolMenuEntry::InitMenuEntryWithCommandList(
						FModelingToolsManagerCommands::Get().BeginSelectionAction_Invert, CommandList));
					SelectionEditsSection.AddEntry(
					FToolMenuEntry::InitMenuEntryWithCommandList(
						FModelingToolsManagerCommands::Get().BeginSelectionAction_InvertConnected, CommandList));
					SelectionEditsSection.AddEntry(
					FToolMenuEntry::InitMenuEntryWithCommandList(
						FModelingToolsManagerCommands::Get().BeginSelectionAction_Expand, CommandList));
					SelectionEditsSection.AddEntry(
					FToolMenuEntry::InitMenuEntryWithCommandList(
						FModelingToolsManagerCommands::Get().BeginSelectionAction_Contract, CommandList));
				}

				
				// Section for Local Frame Mode setting
				{
					FToolMenuSection& LocalFrameModeSection =
						Submenu->FindOrAddSection("Local Frame Mode", LOCTEXT("LocalFrameModeLabel", "Local Frame Mode"));
					LocalFrameModeSection.AddEntry(
						FToolMenuEntry::InitMenuEntryWithCommandList(
							FModelingToolsManagerCommands::Get().SelectionLocalFrameMode_Geometry, CommandList));
					LocalFrameModeSection.AddEntry(
						FToolMenuEntry::InitMenuEntryWithCommandList(
							FModelingToolsManagerCommands::Get().SelectionLocalFrameMode_Object, CommandList));
				}

				// Section for Selection Filters
				{
					FToolMenuSection& SelectionFilterSection =
						Submenu->FindOrAddSection("Selection Filters", LOCTEXT("SelectionFiltersLabel", "Selection Filters"));
					SelectionFilterSection.AddEntry(
							FToolMenuEntry::InitMenuEntryWithCommandList(
								FModelingToolsManagerCommands::Get().SelectionHitBackFaces, CommandList));
				}

				// Section for Selection Filters
				{
					FToolMenuSection& SoftSelectionSection =
						Submenu->FindOrAddSection("Soft Selection", LOCTEXT("SoftSelectionLabel", "Soft Selection"));
					SoftSelectionSection.AddEntry(
							FToolMenuEntry::InitMenuEntryWithCommandList(
								FModelingToolsManagerCommands::Get().SelectionEnableSoftSelection, CommandList));


					
					TSharedRef<SWidget> SoftSelectionRadiusWidget =
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(0.9f)
						[
							SNew(SSpinBox<double>)
								.MinValue(0.0f)
								.Value_Lambda(
									[WeakThis]() -> double 
									{
										if (!WeakThis.IsValid())
										{
											return 0;
										}
										return WeakThis->SelectionManager->GetSoftSelectionRadius();
									}
								)
								.OnValueChanged_Lambda(
									[WeakThis](double InValue)
									{
										if (WeakThis.IsValid())
										{
											WeakThis->SelectionManager->SetSoftSelectionRadius(InValue);
										}
									}
								)
						]
						+ SHorizontalBox::Slot()
						.FillWidth(0.1f);

						SoftSelectionSection.AddEntry(FToolMenuEntry::InitWidget(
							"SoftSelectionRadius", SoftSelectionRadiusWidget, LOCTEXT("SoftSelectionRadiusLabel", "Radius")));
				}

				// Section for Morph Target
				{
					FToolMenuSection& MorphTargetSection =
						Submenu->FindOrAddSection("Morph Target", LOCTEXT("MorphTargetLabel", "Morph Target"));
					MorphTargetSection.AddEntry(
							FToolMenuEntry::InitMenuEntryWithCommandList(
								FSkeletalMeshModelingToolsCommands::Get().MirrorEditingMorphTarget, CommandList));
				}
			}
		})
	);

	Entry.ToolBarData.ResizeParams.ClippingPriority = 950;
	Entry.ToolBarData.LabelOverride = FText();
	Entry.InsertPosition = FToolMenuInsert("Transform", EToolMenuInsertType::After);
	Entry.Icon = FSlateIcon(FModelingToolsEditorModeStyle::GetStyleSetName(), "ModelingToolsManagerCommands.MeshElementSelection");

	MeshElementSelectionMenu.AddDynamicEntry(TEXT("Mesh Element Selection"),
		FNewToolMenuSectionDelegate::CreateLambda([Entry](FToolMenuSection& InSection)
		{
			// Only extending the menu for skeletal mesh editor
			const USkeletalMeshToolMenuContext* Context = InSection.FindContext<USkeletalMeshToolMenuContext>();
			if (Context && Context->SkeletalMeshEditor.IsValid())
			{
				InSection.AddEntry(Entry);
			}
		}));
}

void USkeletalMeshModelingToolsEditorMode::RemoveViewportToolbarExtensions()
{
	UToolMenus::Get()->UnregisterOwnerByName(SkeletalMeshModelingToolsEditorModeLocals::ViewportToolbarExtensionOwnerName);
}

void USkeletalMeshModelingToolsEditorMode::OnBuildViewportInteractions(UViewportInteractionsBehaviorSource* Source)
{
	Source->AddInteraction<USkeletalMeshModelingToolsClickSelection>();
	
	USkeletalMeshModelingToolsGeometryFrustumSelection* GeometryFrustumSelection =
		Source->AddInteraction<USkeletalMeshModelingToolsGeometryFrustumSelection>();
	GeometryFrustumSelection->BindSelectionManager(SelectionManager);

	USkeletalMeshModelingToolsGeometryClickSelection* GeometryClickSelection =
		Source->AddInteraction<USkeletalMeshModelingToolsGeometryClickSelection>();
	GeometryClickSelection->BindSelectionManager(SelectionManager);

	USkeletalMeshModelingToolsGeometryHoverInteraction* GeometryHoverInteraction =
		Source->AddInteraction<USkeletalMeshModelingToolsGeometryHoverInteraction>();
	GeometryHoverInteraction->BindSelectionManager(SelectionManager);

	USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction* GeometrySoftSelectDrag =
		Source->AddInteraction<USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction>();
	GeometrySoftSelectDrag->BindSelectionManager(SelectionManager);
}

void USkeletalMeshModelingToolsEditorMode::PostBuildViewportInteractions(const UViewportInteractionsBehaviorSource* Source)
{
	// Since viewport interactions are rebuilt whenever an editor mode is changed (including modes that can coexists like the persona skeleton selection edit mode)
	// we have to check again to make sure the correct interactions are enabled when that happens
	ToggleGeometrySelectionViewportInteractions(IsGeometrySelectionActive());
}

bool USkeletalMeshModelingToolsEditorMode::IsGeometrySelectionActive() const
{
	return bAllowGeometrySelection && SelectionManager->GetMeshTopologyMode() != UGeometrySelectionManager::EMeshTopologyMode::None;
}

bool USkeletalMeshModelingToolsEditorMode::HasActiveGeometrySelection() const
{
	return IsGeometrySelectionActive() && SelectionManager->HasSelection();
}

void USkeletalMeshModelingToolsEditorMode::ToggleGeometrySelectionViewportInteractions(bool bEnable)
{
	if (GetModeManager()->GetInteractiveToolsContext()->UsesViewportInteractions())
	{
		UViewportInteractionsBehaviorSource* BehaviorSource = GetModeManager()->GetInteractiveToolsContext()->GetViewportInteractionsBehaviorSource();
		
		BehaviorSource->FindInteraction(USkeletalMeshModelingToolsGeometryFrustumSelection::StaticClass())->SetEnabled(bEnable);
		BehaviorSource->FindInteraction(USkeletalMeshModelingToolsGeometryClickSelection::StaticClass())->SetEnabled(bEnable);
		BehaviorSource->FindInteraction(USkeletalMeshModelingToolsGeometryHoverInteraction::StaticClass())->SetEnabled(bEnable);
		BehaviorSource->FindInteraction(USkeletalMeshModelingToolsGeometrySoftSelectRadiusDragInteraction::StaticClass())->SetEnabled(bEnable);
				
		BehaviorSource->FindInteraction(USkeletalMeshModelingToolsClickSelection::StaticClass())->SetEnabled(!bEnable);
		BehaviorSource->FindInteraction(UViewportMoveYawInteraction::StaticClass())->SetEnabled(!bEnable);	
	}	
}


USkeletalMeshModelingToolsEditorMode::FSkeletonStateFactors USkeletalMeshModelingToolsEditorMode::GetSkeletonStateFactors()
{
	FSkeletonStateFactors Factors;
	Factors.bIsGeometrySelectionActive = IsGeometrySelectionActive();
	Factors.DesiredSkeletonState = DesiredSkeletonState;

	return Factors;
}

void USkeletalMeshModelingToolsEditorMode::CreateToolkit()
{
	TSharedPtr<FSkeletalMeshModelingToolsEditorModeToolkit> NewToolKit = MakeShareable(new FSkeletalMeshModelingToolsEditorModeToolkit);
	Toolkit = NewToolKit;
	TypedToolkit = NewToolKit;
}

bool USkeletalMeshModelingToolsEditorMode::IsCompatibleWith(FEditorModeID OtherModeID) const
{
	if (OtherModeID == FPersonaEditModes::SkeletonSelection)
	{
		return true;
	}
	
	return Super::IsCompatibleWith(OtherModeID);
}

void USkeletalMeshModelingToolsEditorMode::Tick(FEditorViewportClient* ViewportClient, float DeltaTime)
{
	Super::Tick(ViewportClient, DeltaTime);

	if (GetCurrentEditingCache())
	{
		GetCurrentEditingCache()->Tick();
	}

	CacheChangeCountWatcher.CheckAndUpdate();
	SkeletonTreeHostStateUpdater.CheckAndUpdate();
	CacheSkeletonChangeCountWatcher.CheckAndUpdate();
	GeometrySelectionStateWatcher.CheckAndUpdate();
	SkeletonStateUpdater.CheckAndUpdate();
}

bool USkeletalMeshModelingToolsEditorMode::HandleClick(FEditorViewportClient* InViewportClient, HHitProxy *HitProxy, const FViewportClick &Click)
{
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->HandleClick(HitProxy))
	{
		return true;
	}
	
	// Making sure we can still select bones from viewport even if FPersonaEditModes::SkeletonSelection is deactivated
	if (TSharedPtr<ISkeletalMeshEditorBinding> EditorBindingPtr = GetEditorBinding())
	{
		TArray<FName> Selected;
		if (HitProxy && EditorBindingPtr->GetNameFunction())
		{
			if (TOptional<FName> BoneName = EditorBindingPtr->GetNameFunction()(HitProxy))
			{
				Selected.Emplace(*BoneName);
			}
		}

		GetModeBinding()->GetNotifier()->HandleNotification(Selected, ESkeletalMeshNotifyType::BonesSelected);
	}
	
	return Super::HandleClick(InViewportClient, HitProxy, Click);
}

void USkeletalMeshModelingToolsEditorMode::PostUndo()
{
	Super::PostUndo();

}

bool USkeletalMeshModelingToolsEditorMode::ComputeBoundingBoxForViewportFocus(AActor* Actor, UPrimitiveComponent* PrimitiveComponent, FBox& InOutBox) const
{
	// if Tool supports custom Focus box, use that first
	if (GetToolManager()->HasAnyActiveTool())
	{
		UInteractiveTool* Tool = GetToolManager()->GetActiveTool(EToolSide::Mouse);
		IInteractiveToolCameraFocusAPI* FocusAPI = Cast<IInteractiveToolCameraFocusAPI>(Tool);
		if (FocusAPI && FocusAPI->SupportsWorldSpaceFocusBox())
		{
			InOutBox = FocusAPI->GetWorldSpaceFocusBox();
			return true;
		}
	}

	if (GetCurrentEditingCache())
	{
		TArray<FName> Selection = GetCurrentEditingCache()->GetSelectedBones();
	
		// focus using selected bones in skel mesh editor
		if (!Selection.IsEmpty())
		{
			const FReferenceSkeleton& RefSkeleton = GetCurrentEditingCache()->GetEditingMeshComponent()->GetRefSkeleton();
			TArray<FTransform> WorldTransforms = GetCurrentEditingCache()->GetComponentSpaceBoneTransforms();
			FTransform MeshTransform = GetCurrentEditingCache()->GetTransform();
			for (FTransform& Transform : WorldTransforms)
			{
				Transform *= MeshTransform;
			}
		
			TArray<FName> AllChildren;

			for (const FName& BoneName: Selection)
			{
				const int32 BoneIndex = RefSkeleton.FindBoneIndex(BoneName);
				if (BoneIndex > INDEX_NONE && WorldTransforms.IsValidIndex(BoneIndex))
				{
					// enlarge box
					InOutBox += WorldTransforms[BoneIndex].GetLocation();

					// get direct children
					TArray<int32> Children;
					RefSkeleton.GetDirectChildBones(BoneIndex, Children);
					Algo::Transform(Children, AllChildren, [&RefSkeleton](int ChildrenIndex)
					{
						return RefSkeleton.GetBoneName(ChildrenIndex);
					});
				}
			}

			// enlarge box using direct children
			for (const FName& BoneName: AllChildren)
			{
				const int32 BoneIndex = RefSkeleton.FindBoneIndex(BoneName);
				if (BoneIndex > INDEX_NONE && WorldTransforms.IsValidIndex(BoneIndex))
				{
					InOutBox += WorldTransforms[BoneIndex].GetLocation();	
				}
			}
		
			return true; 
		}
	}

	
	return Super::ComputeBoundingBoxForViewportFocus(Actor, PrimitiveComponent, InOutBox);
}

void USkeletalMeshModelingToolsEditorMode::OnToolStarted(UInteractiveToolManager* Manager, UInteractiveTool* Tool)
{
	FSkeletalMeshModelingToolsActionCommands::UpdateToolCommandBinding(Tool, Toolkit->GetToolkitCommands(), false);
	if (TryGetExtensionToolCommandGetter(Manager, Tool, ExtensionToolCommandsGetter) && ensure(ExtensionToolCommandsGetter))
	{
		ExtensionToolCommandsGetter().BindCommandsForCurrentTool(Toolkit->GetToolkitCommands(), Tool);
	}
}

void USkeletalMeshModelingToolsEditorMode::OnToolPostBuild( UInteractiveToolManager* InToolManager, EToolSide InSide, UInteractiveTool* InBuiltTool,
	UInteractiveToolBuilder* InToolBuilder, const FToolBuilderState& ToolState)
{
	// Tools can decide for themselves if they want to enable bone manipulation
	ToggleBoneManipulation(false);

	// Disable element selection modes while tool is active
	bAllowGeometrySelection = false;
}

void USkeletalMeshModelingToolsEditorMode::OnToolEndedWithStatus(UInteractiveToolManager* Manager, UInteractiveTool* Tool,
	EToolShutdownType ShutdownType)
{
	FSkeletalMeshModelingToolsActionCommands::UpdateToolCommandBinding(Tool, Toolkit->GetToolkitCommands(), true);
	if (ExtensionToolCommandsGetter)
	{
		ExtensionToolCommandsGetter().UnbindActiveCommands(Toolkit->GetToolkitCommands());
		ExtensionToolCommandsGetter = nullptr;
	}
	
	ToggleBoneManipulation(true);

	bAllowGeometrySelection = true;
}

void USkeletalMeshModelingToolsEditorMode::OnToolContextRender(IToolsContextRenderAPI* ToolsContextRenderAPI)
{
	SelectionManager->DebugRender(ToolsContextRenderAPI);
}

void USkeletalMeshModelingToolsEditorMode::OnToolContextDrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* ToolsContextRenderAPI)
{

}

bool USkeletalMeshModelingToolsEditorMode::ShouldToolStartBeAllowed(const FString& ToolIdentifier) const
{
	// in the base mode, this returns false if the level editor is in PIE or simulated
	// we allow all skeletal mesh editing tools to be started while running in PIE / simulate
	return true;
}



bool USkeletalMeshModelingToolsEditorMode::InputDelta(FEditorViewportClient* InViewportClient, FViewport* InViewport, FVector& InDrag,
	FRotator& InRot, FVector& InScale)
{
	const ECoordSystem CoordSystem = InViewportClient->GetWidgetCoordSystemSpace();	
	if (SelectionTransformTweaker->IsEditingTransform())
	{
		SelectionTransformTweaker->TweakTransform(InDrag, InRot, InScale, CoordSystem == COORD_World);
	}
	
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->GetSkeletonPoser()->IsRecordingPoseChange())
	{
		// Actually change bone transform
		const EAxisList::Type CurrentAxis = InViewportClient->GetCurrentWidgetAxis();
		
		if (CurrentAxis != EAxisList::Type::None)
		{
			URefSkeletonPoser* Poser = GetCurrentEditingCache()->GetSkeletonPoser();

			int32 BoneIndex = GetCurrentEditingCache()->GetFirstSelectedBoneIndex();
			const FTransform& ComponentTransform = GetCurrentEditingCache()->GetTransform();
			const FTransform& ComponentSpaceTransform = Poser->GetComponentSpaceTransform(BoneIndex);
			FTransform BoneGlobal = ComponentSpaceTransform * ComponentTransform;

			FTransform BaseTransform = BoneGlobal;
			if (TOptional<FTransform> Additive = Poser->GetBoneAdditiveTransform(BoneIndex))
			{
				BaseTransform = BoneGlobal.GetRelativeTransformReverse(*Additive);
			}

			Poser->ModifyBoneAdditiveTransform(BoneIndex,
				[&BaseTransform, &InDrag, &InRot, &InScale, &CoordSystem](FTransform& InTransform)
				{
					FVector Offset = BaseTransform.TransformVector(InDrag);

					FVector RotAxis;
					float RotAngle;
					InRot.Quaternion().ToAxisAndAngle(RotAxis, RotAngle);

					FVector4 BoneSpaceAxis = BaseTransform.TransformVectorNoScale(RotAxis);

					//Calculate the new delta rotation
					FQuat DeltaQuat(BoneSpaceAxis, RotAngle);
					DeltaQuat.Normalize();

					FQuat NewRotation = (InTransform * FTransform(DeltaQuat)).GetRotation();

					FVector4 BoneSpaceScaleOffset;

					if (CoordSystem == COORD_World)
					{
						BoneSpaceScaleOffset = BaseTransform.TransformVector(InScale);
					}
					else
					{
						BoneSpaceScaleOffset = InScale;
					}

					InTransform.SetTranslation(InTransform.GetTranslation() + Offset);
					InTransform.SetRotation(NewRotation);
					InTransform.SetScale3D(InTransform.GetScale3D() + BoneSpaceScaleOffset);
				});

			return true;
		}	
	}

	return false;
}

void USkeletalMeshModelingToolsEditorMode::DrawHUD(FEditorViewportClient* ViewportClient, FViewport* Viewport, const FSceneView* View,
	FCanvas* Canvas)
{
	if (GetCurrentEditingCache())
	{
		// Draw bone name
		GetCurrentEditingCache()->DrawHUD(ViewportClient, Viewport, View, Canvas);
	}
	
}

bool USkeletalMeshModelingToolsEditorMode::AllowWidgetMove()
{
	if (HasActiveGeometrySelection())
	{
		return true;
	}
	
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->IsDynamicMeshSkeletonEnabled())
	{
		return ShouldDrawWidget();
	}
	return Super::AllowWidgetMove();
}

bool USkeletalMeshModelingToolsEditorMode::ShouldDrawWidget() const
{
	if (HasActiveGeometrySelection())
	{
		return true;
	}
	
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->IsDynamicMeshSkeletonEnabled())
	{
		if (GetCurrentEditingCache()->IsDynamicMeshBoneManipulationEnabled() && GetCurrentEditingCache()->GetFirstSelectedBoneIndex() != INDEX_NONE )
		{
			return true;
		}

		return false;
	}

	return Super::ShouldDrawWidget();
}

bool USkeletalMeshModelingToolsEditorMode::UsesTransformWidget() const
{
	// This function determines if the GetWidgetLocation() of this editor mode should be used
	if (HasActiveGeometrySelection())
	{
		return true;
	}
	
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->IsDynamicMeshSkeletonEnabled())
	{
		return true;
	}
	
	return false;
}

FVector USkeletalMeshModelingToolsEditorMode::GetWidgetLocation() const
{
	if (HasActiveGeometrySelection())
	{
		return SelectionTransformTweaker->GetSelectionFrameTransform().GetLocation();
	}
	
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->IsDynamicMeshSkeletonEnabled())
	{
		int32 BoneIndex = GetCurrentEditingCache()->GetFirstSelectedBoneIndex();
		URefSkeletonPoser* Poser = GetCurrentEditingCache()->GetSkeletonPoser();
		FTransform ComponentTransform = GetCurrentEditingCache()->GetTransform();
		if (BoneIndex != INDEX_NONE)
		{
			FTransform ComponentSpaceTransform = Poser->GetComponentSpaceTransform(BoneIndex);
		
			FTransform WorldSpaceTransform = ComponentSpaceTransform * ComponentTransform;

			return WorldSpaceTransform.GetLocation();
		}
	
		return ComponentTransform.GetLocation();
	}

	return Super::GetWidgetLocation();
}



bool USkeletalMeshModelingToolsEditorMode::GetCustomDrawingCoordinateSystem(FMatrix& InMatrix, void* InData)
{
	if (HasActiveGeometrySelection())
	{
		InMatrix = SelectionTransformTweaker->GetSelectionFrameTransform().ToMatrixNoScale().RemoveTranslation();
		return true;
	}
	
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->IsDynamicMeshSkeletonEnabled())
	{
		const bool bIsParentMode = Owner ? Owner->GetCoordSystem() == COORD_Parent : false;
	
		const FReferenceSkeleton& RefSkeleton = GetCurrentEditingCache()->GetEditingMeshComponent()->GetRefSkeleton();
		int32 BoneIndex = GetCurrentEditingCache()->GetFirstSelectedBoneIndex();
		URefSkeletonPoser* Poser = GetCurrentEditingCache()->GetSkeletonPoser();
		FTransform ComponentTransform = GetCurrentEditingCache()->GetTransform();
		if (RefSkeleton.IsValidIndex(BoneIndex))
		{
			if (bIsParentMode)
			{
				const int32 ParentIndex = RefSkeleton.GetParentIndex(BoneIndex);
				if (ParentIndex != INDEX_NONE)
				{
					BoneIndex = ParentIndex;
				}
			}
		
			FTransform BoneGlobalTransform = Poser->GetComponentSpaceTransform(BoneIndex) * ComponentTransform;	

			InMatrix = BoneGlobalTransform.ToMatrixNoScale().RemoveTranslation();
			return true;
		}

		return false;
	}
	
	return Super::GetCustomDrawingCoordinateSystem(InMatrix, InData);
}

bool USkeletalMeshModelingToolsEditorMode::GetCustomInputCoordinateSystem(FMatrix& InMatrix, void* InData)
{
	if (HasActiveGeometrySelection())
	{
		return GetCustomDrawingCoordinateSystem(InMatrix, InData);	
	}
	
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->IsDynamicMeshSkeletonEnabled())
	{
		return GetCustomDrawingCoordinateSystem(InMatrix, InData);
	}

	return Super::GetCustomInputCoordinateSystem(InMatrix, InData);
}

USkeletalMeshBackedDynamicMeshComponent* USkeletalMeshModelingToolsEditorMode::GetComponent(UObject* SourceObject)
{
	if (!GetCurrentEditingCache())
	{
		return nullptr;
	}
	
	return GetCurrentEditingCache()->GetEditingMeshComponent();
}

bool USkeletalMeshModelingToolsEditorMode::ShouldCommitToSkeletalMeshOnToolCommit()
{
	return ApplyMode == EApplyMode::ApplyOnToolExit;
}

bool USkeletalMeshModelingToolsEditorMode::BeginTransform(const FGizmoState& InState)
{
	if (HasActiveGeometrySelection())
	{
		SelectionTransformTweaker->BeginTransformEdit();
	}
	
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->IsDynamicMeshBoneManipulationEnabled())
	{
		if (GetCurrentEditingCache()->GetFirstSelectedBoneIndex() != INDEX_NONE)
		{
			GetCurrentEditingCache()->GetSkeletonPoser()->BeginPoseChange();
			return true;
		}
	}
	
	return false;
}

bool USkeletalMeshModelingToolsEditorMode::EndTransform(const FGizmoState& InState)
{
	if (SelectionTransformTweaker->IsEditingTransform())
	{
		SelectionTransformTweaker->EndTransformEdit();

		return true;
	}
	
	if (GetCurrentEditingCache() && GetCurrentEditingCache()->GetSkeletonPoser()->IsRecordingPoseChange())
	{
		GetCurrentEditingCache()->GetSkeletonPoser()->EndPoseChange();
		
		return true;
	}
	return false;	
}


TSharedPtr<ISkeletalMeshEditorBinding> USkeletalMeshModelingToolsEditorMode::GetModeBinding()
{
	if (!ModeBinding.IsValid())
	{
		ModeBinding = MakeShared<FSkeletalMeshModelingToolsEditorModeBinding>(this);
	}

	return ModeBinding;
}

void USkeletalMeshModelingToolsEditorMode::SetEditorBinding(const TWeakPtr<ISkeletalMeshEditor>& InSkeletalMeshEditor)
{
	if (!InSkeletalMeshEditor.IsValid())
	{
		return;
	}
	
	EditorBinding = InSkeletalMeshEditor.Pin()->GetBinding();
	Editor = InSkeletalMeshEditor;
	Editor.Pin()->OnPreSaveAsset().AddUObject(this, &USkeletalMeshModelingToolsEditorMode::ApplyChanges);
	Editor.Pin()->OnPreSaveAssetAs().AddUObject(this, &USkeletalMeshModelingToolsEditorMode::ApplyChanges);

	SkeletalMesh = InSkeletalMeshEditor.Pin()->GetPersonaToolkit()->GetMesh();
	SkeletalMesh->GetOnPreMeshChange().AddUObject(this, &USkeletalMeshModelingToolsEditorMode::HandleSkeletalMeshPreChange);
	SkeletalMesh->GetOnMeshChanged().AddUObject(this, &USkeletalMeshModelingToolsEditorMode::HandleSkeletalMeshChanged);
	SkeletonReader = NewObject<USkeletonModifier>();
	SkeletonReader->SetReferenceSkeleton(SkeletalMesh->GetRefSkeleton());
	SkeletonReader->SetReadOnly(true);
	
	if (USkeletalMeshEditorContextObject* ContextObject = UE::SkeletalMeshEditorUtils::GetEditorContextObject(GetInteractiveToolsContext()))
	{
		ContextObject->Init(this);
	}
	
	OnInitializedDelegate.Broadcast();
}

TSharedPtr<ISkeletalMeshEditorBinding> USkeletalMeshModelingToolsEditorMode::GetEditorBinding()
{
	if (!EditorBinding.IsValid())
	{
		return nullptr;
	}
	
	return EditorBinding.Pin();
}

TSharedPtr<ISkeletalMeshEditor> USkeletalMeshModelingToolsEditorMode::GetEditor()
{
	if (!Editor.IsValid())
	{
		return nullptr;
	}

	return Editor.Pin();
}

USkeletalMesh* USkeletalMeshModelingToolsEditorMode::GetSkeletalMesh() const
{
	return SkeletalMesh.Get();
}

void USkeletalMeshModelingToolsEditorMode::HandleSkeletalMeshPreChange()
{
	if (GetCurrentEditingCache())
	{
		GetCurrentEditingCache()->ApplyChanges();
	}
}

void USkeletalMeshModelingToolsEditorMode::HandleSkeletalMeshChanged()
{
	if (GetCurrentEditingCache())
	{
		if (!GetCurrentEditingCache()->IsApplyingChanges())
		{
			int32 ChangeCount = GetCurrentEditingCache()->GetEditingMeshComponent()->GetChangeCount();
			if (ChangeCount > 0)
			{
				FText Message = FText::Format(LOCTEXT("ExternalAssetChangeDiscardPendingToolChanges", "{0} change(s) discarded due to untracked external asset change"), ChangeCount);
				GetToolManager()->DisplayMessage(Message, EToolMessageLevel::UserWarning);
				ShowEditorMessage(ELogVerbosity::Type::Warning, Message);
			}
			
			RecreateEditingCache(GetEditingLOD());
		}
	}
}

bool USkeletalMeshModelingToolsEditorMode::CanSetEditingLOD()
{
	return !GetToolManager()->HasAnyActiveTool();
}

void USkeletalMeshModelingToolsEditorMode::SetEditingLOD(EMeshLODIdentifier InEditingLOD)
{
	if (GetCurrentEditingCache())
	{
		GetCurrentEditingCache()->ApplyChanges();
	}
	RecreateEditingCache(InEditingLOD);

	if (GetCurrentEditingCache())
	{
		SkeletonReader->ExternalUpdate(GetCurrentEditingCache()->GetEditingMeshComponent()->GetRefSkeleton());

		TObjectPtr<UToolTargetManager> TargetManager = GetInteractiveToolsContext(EToolsContextScope::EdMode)->TargetManager;
		if (USkeletalMeshComponentToolTargetFactory* SkeletalMeshTargetFactory = TargetManager->FindFirstFactoryByType<USkeletalMeshComponentToolTargetFactory>())
		{
			SkeletalMeshTargetFactory->SetActiveEditingLOD(InEditingLOD);
		}
	}
}

EMeshLODIdentifier USkeletalMeshModelingToolsEditorMode::GetEditingLOD()
{
	if (!GetCurrentEditingCache())
	{
		return EMeshLODIdentifier::LOD0;
	}
	return GetCurrentEditingCache()->GetLOD();
}

void USkeletalMeshModelingToolsEditorMode::RecreateEditingCache(EMeshLODIdentifier InLOD)
{
	if (CurrentEditingCache)
	{
		CurrentEditingCache->Destroy();
		EditingCacheNotifierBindScope.Reset();
	}
	
	if (!Editor.IsValid())
	{
		return;
	}

	if (!ensure(GetSkelMeshComponent()) || !ensure(GetSkelMeshComponent()->GetSkeletalMeshAsset()))
	{
		UE_LOG(LogSkeletalMeshModelingTools, Error, TEXT("Failed to create editing cache for Skeletal Mesh"));
		return;
	}
	
	TSharedRef<IPersonaPreviewScene> PreviewScene = Editor.Pin()->GetPersonaToolkit()->GetPreviewScene();
	UWorld* PreviewWorld = PreviewScene->GetWorld();
	
	CurrentEditingCache = NewObject<USkeletalMeshEditingCache>();

	
	USkeletalMeshEditingCache::FDelegates Delegates;
	Delegates.ToggleSkeletalMeshBoneManipulationDelegate.BindUObject(this, &USkeletalMeshModelingToolsEditorMode::ToggleSkeletalMeshBoneManipulation);
	Delegates.IsSkeletalMeshBoneManipulationEnabledDelegate.BindUObject(this, &USkeletalMeshModelingToolsEditorMode::IsSkeletalMeshBoneManipulationEnabled);
	
	Delegates.OnGetSkeletalMeshSkeletonNotifierDelegate.BindLambda([WeakThis = TWeakObjectPtr<USkeletalMeshModelingToolsEditorMode>(this)]()
		{
			// Skeletal Mesh Skeleton bone selection state is governed by the skeleton tree in the base editor
			if (WeakThis.IsValid())
			{
				return WeakThis->GetEditorBinding()->GetNotifier();
			}

			return TSharedPtr<ISkeletalMeshNotifier>();
		});
	CurrentEditingCache->Spawn(PreviewWorld, GetSkelMeshComponent(), InLOD, Delegates);


	using namespace UE::SkeletalMeshEditorUtils;
	EditingCacheNotifierBindScope.Reset(new FSkeletalMeshNotifierBindScope(GetModeBinding()->GetNotifier(), CurrentEditingCache->GetNotifier()));

	CurrentEditingCache->GetNotifier()->HandleNotification({}, ESkeletalMeshNotifyType::HierarchyChanged);
	CurrentEditingCache->GetNotifier()->HandleNotification(GetSelectedBones(), ESkeletalMeshNotifyType::BonesSelected);
	
	SelectionManager->ClearActiveTargets();
	SelectionManager->AddActiveTarget(FGeometryIdentifier::PrimitiveComponent(CurrentEditingCache->GetPreviewMeshComponent(), FGeometryIdentifier::EObjectType::DynamicMeshComponent));
}



USkeletalMeshEditingCache* USkeletalMeshModelingToolsEditorMode::GetCurrentEditingCache() const
{
	return CurrentEditingCache;
}

bool USkeletalMeshModelingToolsEditorMode::HasUnappliedChanges() const
{
	if (!GetCurrentEditingCache())
	{
		return false;
	}
	
	return GetCurrentEditingCache()->GetEditingMeshComponent()->IsDirty();
}

void USkeletalMeshModelingToolsEditorMode::ApplyChanges()
{
	if (!GetCurrentEditingCache())
	{
		return;
	}
	GetCurrentEditingCache()->ApplyChanges();
}

void USkeletalMeshModelingToolsEditorMode::DiscardChanges()
{
	if (!GetCurrentEditingCache())
	{
		return;
	}
	
	GetCurrentEditingCache()->DiscardChanges();
}

USkeletalMeshModelingToolsEditorMode::EApplyMode USkeletalMeshModelingToolsEditorMode::GetApplyMode() const
{
	return ApplyMode;
}

void USkeletalMeshModelingToolsEditorMode::SetApplyMode(EApplyMode InApplyMode)
{
	ApplyMode = InApplyMode;
	if (ApplyMode == EApplyMode::ApplyManually)
	{
		GetInteractiveToolsContext()->ToolManager->SetToolSwitchMode(EToolManagerToolSwitchMode::AcceptIfAble);
	}
	else
	{
		GetInteractiveToolsContext()->ToolManager->SetToolSwitchMode(EToolManagerToolSwitchMode::CancelIfAble);
	}
}

void USkeletalMeshModelingToolsEditorMode::HideSkeletonForTool()
{
	DesiredSkeletonState.bVisible = false;
}

void USkeletalMeshModelingToolsEditorMode::ShowSkeletonForTool()
{
	DesiredSkeletonState.bVisible = true;
}

ISkeletalMeshEditingInterface* USkeletalMeshModelingToolsEditorMode::GetSkeletonInterface(UInteractiveTool* InTool)
{
	if (!IsValid(InTool) || !InTool->Implements<USkeletalMeshEditingInterface>())
	{
		return nullptr;
	}
	return static_cast<ISkeletalMeshEditingInterface*>(InTool->GetInterfaceAddress(USkeletalMeshEditingInterface::StaticClass()));
}


void USkeletalMeshModelingToolsEditorMode::ToggleSkeletalMeshBoneManipulation(bool bEnable)
{
	if (Owner)
	{
		if(bEnable)
		{
			Owner->ActivateMode(FPersonaEditModes::SkeletonSelection);
		}
		else
		{
			Owner->DeactivateMode(FPersonaEditModes::SkeletonSelection);
		}
	}
}

bool USkeletalMeshModelingToolsEditorMode::IsSkeletalMeshBoneManipulationEnabled()
{
	if (Owner)
	{
		return Owner->IsModeActive(FPersonaEditModes::SkeletonSelection);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
