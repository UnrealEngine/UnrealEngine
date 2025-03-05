// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowEditorViewportClientBase.h"
#include "Dataflow/DataflowEditorPreviewSceneBase.h"
#include "EditorModeManager.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "AssetViewerSettings.h"

#define LOCTEXT_NAMESPACE "DataflowEditorViewportClientBase"

FDataflowEditorViewportClientBase::FDataflowEditorViewportClientBase(FEditorModeTools* InModeTools,
                                                             FPreviewScene* InPreviewScene,  const bool bCouldTickScene,
                                                             const TWeakPtr<SEditorViewport> InEditorViewportWidget)
	: FEditorViewportClient(InModeTools, InPreviewScene, InEditorViewportWidget)
{
	BehaviorSet = NewObject<UInputBehaviorSet>();

	// The ClickDragBehavior is used to intercept non-alt left-mouse-button drag inputs, but still allow single-click for select/deselect operation
	const TObjectPtr<ULocalClickDragInputBehavior> ClickDragBehavior = NewObject<ULocalClickDragInputBehavior>();
	ClickDragBehavior->Initialize();

	// We'll have the priority of our viewport behaviors be lower (i.e. higher numerically) than both the gizmo default and the tool default
	constexpr int ViewportBehaviorPriority = FMath::Max(FInputCapturePriority::DEFAULT_GIZMO_PRIORITY, FInputCapturePriority::DEFAULT_TOOL_PRIORITY) + 1;
	ClickDragBehavior->SetDefaultPriority(ViewportBehaviorPriority);

	ClickDragBehavior->ModifierCheckFunc = [](const FInputDeviceState& InputState) 
	{
		return !FInputDeviceState::IsAltKeyDown(InputState);
	};

	ClickDragBehavior->CanBeginClickDragFunc = [](const FInputDeviceRay& InputDeviceRay)
	{
		return FInputRayHit(TNumericLimits<float>::Max()); // bHit is true. Depth is max to lose the standard tiebreaker.
	};

	ClickDragBehavior->OnClickPressFunc = [this](const FInputDeviceRay& ClickPos)
	{
		HHitProxy* const HitProxy = Viewport->GetHitProxy(ClickPos.ScreenPosition[0], ClickPos.ScreenPosition[1]);
		OnViewportClicked(HitProxy);
	};

	BaseBehaviors.Add(ClickDragBehavior);
	BehaviorSet->Add(ClickDragBehavior);

	ModeTools->GetInteractiveToolsContext()->InputRouter->RegisterSource(this);

	DataflowPreviewScene = static_cast<FDataflowPreviewSceneBase*>(InPreviewScene);

	RegisterDelegates();
}

FDataflowEditorViewportClientBase::~FDataflowEditorViewportClientBase()
{
	DeregisterDelegates();
}

const UInputBehaviorSet* FDataflowEditorViewportClientBase::GetInputBehaviors() const
{
	return BehaviorSet;
}

void FDataflowEditorViewportClientBase::AddReferencedObjects(FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(Collector);
	Collector.AddReferencedObjects(BaseBehaviors);
	Collector.AddReferencedObject(BehaviorSet);
}

void FDataflowEditorViewportClientBase::RegisterDelegates()
{
	// Remove any existing delegate in case this function is called twice
	UAssetViewerSettings::Get()->OnAssetViewerSettingsChanged().Remove(OnAssetViewerSettingsChangedDelegateHandle);

	auto SyncEngineShowFlags = [this]()
	{
		checkf(DataflowPreviewScene, TEXT("Expected valid DataflowPreviewScene pointer"));
		const int32 CurrentProfileIndex = DataflowPreviewScene->GetCurrentProfileIndex();

		const UAssetViewerSettings* const DefaultSettings = UAssetViewerSettings::Get();

		checkf(DefaultSettings && DefaultSettings->Profiles.IsValidIndex(CurrentProfileIndex), TEXT("Invalid default settings pointer or current profile index"));

		const FPreviewSceneProfile& Profile = DefaultSettings->Profiles[CurrentProfileIndex];
		EngineShowFlags.Grid = Profile.bShowGrid;
		DrawHelper.bDrawGrid = Profile.bShowGrid;

		if (Profile.bPostProcessingEnabled)
		{
			EngineShowFlags.EnableAdvancedFeatures();
		}
		else
		{
			EngineShowFlags.DisableAdvancedFeatures();
		}
	};

	// Run the lambda once to get things in sync
	SyncEngineShowFlags();

	OnAssetViewerSettingsChangedDelegateHandle = UAssetViewerSettings::Get()->OnAssetViewerSettingsChanged().AddLambda([this, SyncEngineShowFlags](const FName& InPropertyName)
	{
		if ((InPropertyName == GET_MEMBER_NAME_CHECKED(FPreviewSceneProfile, bShowGrid)) ||
			(InPropertyName == GET_MEMBER_NAME_CHECKED(FPreviewSceneProfile, bPostProcessingEnabled)) ||
			(InPropertyName == NAME_None))		// NAME_None is passed in when the current profile changes
		{
			SyncEngineShowFlags();
		}
	});
}

void FDataflowEditorViewportClientBase::DeregisterDelegates()
{
	UAssetViewerSettings::Get()->OnAssetViewerSettingsChanged().Remove(OnAssetViewerSettingsChangedDelegateHandle);
}

#undef LOCTEXT_NAMESPACE 
