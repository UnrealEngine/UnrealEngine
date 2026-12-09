// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/DataflowSimulationScene.h"
#include "Dataflow/DataflowSimulationManager.h"
#include "Dataflow/DataflowSimulationControls.h"
#include "Dataflow/DataflowSimulationVisualization.h"
#include "Dataflow/DataflowEditor.h"
#include "Dataflow/DataflowInstance.h"
#include "Components/PrimitiveComponent.h"
#include "Chaos/CacheManagerActor.h"
#include "Misc/TransactionObjectEvent.h"
#include "EngineUtils.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "AssetEditorModeManager.h"
#include "AssetViewerSettings.h"
#include "Engine/Selection.h"

#include "Dataflow/Interfaces/DataflowInterfaceGeometryCachable.h"
#include "Dataflow/DataflowSimulationGeometryCache.h"
#include "IContentBrowserSingleton.h"
#include "ContentBrowserModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/BillboardComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GeometryCache.h"
#include "Dataflow/DataflowElement.h"

#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"


#if WITH_EDITOR
#include "Misc/FileHelper.h"
#include "Misc/ScopedSlowTask.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowSimulationScene)
#define LOCTEXT_NAMESPACE "FDataflowSimulationScene"

namespace DataflowSimulationScene::Private
{
	/** The component on the preview actor that can produce a geometry cache, if there is one. */
	IDataflowGeometryCachable* FindGeometryCachable(const AActor* PreviewActor)
	{
		if (!PreviewActor)
		{
			return nullptr;
		}
		TInlineComponentArray<UPrimitiveComponent*> PrimComponents;
		PreviewActor->GetComponents(PrimComponents);
		for (UPrimitiveComponent* PrimComponent : PrimComponents)
		{
			if (IDataflowGeometryCachable* const GeometryCachable = Cast<IDataflowGeometryCachable>(PrimComponent))
			{
				return GeometryCachable;
			}
		}
		return nullptr;
	}

	void ShowErrorToastMessage(const FText& Text, const FText& SubText, const float Duration)
	{
		FNotificationInfo ToastInfo(Text);
		ToastInfo.ExpireDuration = Duration;
		ToastInfo.bFireAndForget = true;
		ToastInfo.SubText = SubText;
		ToastInfo.bUseLargeFont = true;

		TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(ToastInfo);
		if (Notification.IsValid())
		{
			Notification->SetCompletionState(SNotificationItem::ECompletionState::CS_Fail);
		}
	}

	void ShowSuccessToastMessage(const FText& Text, const FText& SubText, const float Duration)
	{
		FNotificationInfo ToastInfo(Text);
		ToastInfo.ExpireDuration = Duration;
		ToastInfo.bFireAndForget = true;
		ToastInfo.SubText = SubText;
		ToastInfo.bUseLargeFont = true;

		TSharedPtr<SNotificationItem> Notification = FSlateNotificationManager::Get().AddNotification(ToastInfo);
		if (Notification.IsValid())
		{
			Notification->SetCompletionState(SNotificationItem::ECompletionState::CS_Success);
		}
	}

	UChaosCacheCollection* GetTransientCacheCollection()
	{
		static const FName BaseName = TEXT("TempDataflowCacheCache");

		const UChaosCacheCollection* DefaultCacheAsset = LoadObject<UChaosCacheCollection>(nullptr, TEXT("/Dataflow/CC_DefaultChaosCache.CC_DefaultChaosCache"));
		if (DefaultCacheAsset)
		{
			return Cast<UChaosCacheCollection>(StaticDuplicateObject(DefaultCacheAsset, GetTransientPackage(), BaseName));
		}
		return NewObject<UChaosCacheCollection>(GetTransientPackage(), BaseName);
	}

	static void OverrideBlueprintBoolProperty(AActor* PreviewActor, FName PropertyName, bool bValue)
	{
		if (PreviewActor)
		{
			if (const FProperty* Property = PreviewActor->GetClass()->FindPropertyByName(PropertyName))
			{
				if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
				{
					BoolProperty->SetPropertyValue_InContainer(PreviewActor, bValue);
				}
			}
		}
	}
}
//
// Simulation Scene
//

FDataflowSimulationScene::FDataflowSimulationScene(FPreviewScene::ConstructionValues ConstructionValues, UDataflowEditor* InEditor)
	: FDataflowPreviewSceneBase(ConstructionValues, InEditor, FName("RootActor"))
{
	SceneDescription = NewObject<UDataflowSimulationSceneDescription>();
	SceneDescription->SetSimulationScene(this);

	SimulationGenerator = MakeShared<UE::Dataflow::FDataflowSimulationGenerator>();

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.Name = FName("Simulation Components");
	
	AChaosCacheManager* const CacheManager = GetWorld()->SpawnActor<AChaosCacheManager>(SpawnParameters);
	CacheManager->SetEditorIconVisibility(false);
	RootSceneActor = CacheManager;

	if(GetEditorContent())
	{
#if WITH_EDITORONLY_DATA
		if(const UDataflow* DataflowAsset = GetEditorContent()->GetDataflowAsset())
		{
			SceneDescription->CacheParams = DataflowAsset->PreviewCacheParams;
			SceneDescription->CacheAsset = Cast<UChaosCacheCollection>(DataflowAsset->PreviewCacheAsset.LoadSynchronous());
			if (SceneDescription->CacheAsset == nullptr)
			{
				SceneDescription->CacheAsset = DataflowSimulationScene::Private::GetTransientCacheCollection();
			}
			SceneDescription->SetBlueprintClass(DataflowAsset->PreviewBlueprintClass);
			SceneDescription->BlueprintTransform = DataflowAsset->PreviewBlueprintTransform; 
			SceneDescription->GeometryCacheAsset = Cast<UGeometryCache>(DataflowAsset->PreviewGeometryCacheAsset.LoadSynchronous());
			SceneDescription->EmbeddedSkeletalMesh = Cast<USkeletalMesh>(DataflowAsset->PreviewEmbeddedSkeletalMesh.LoadSynchronous());
			SceneDescription->EmbeddedStaticMesh = Cast<UStaticMesh>(DataflowAsset->PreviewEmbeddedStaticMesh.LoadSynchronous());
		}
		if(SceneDescription->GetBlueprintClass() == nullptr)
		{
			SceneDescription->SetBlueprintClass(GetEditorContent()->GetPreviewClass());
		}
#endif
	}

#if WITH_EDITOR
	OnObjectsReinstancedHandle = FCoreUObjectDelegates::OnObjectsReinstanced.AddRaw(this, &FDataflowSimulationScene::OnObjectsReinstanced);
	OnObjectPropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FDataflowSimulationScene::OnEditorContentPropertyChanged);
#endif

	CreateSimulationScene();

	// Recompute NumFrames from the persisted CacheParams.TimeRange on open (no timeline delegate is bound yet to broadcast to).
	RecomputeNumFrames();

	// apply settings
	if (const UDataflowSimulationSettings* Settings = InEditor->FindEditorSettings<UDataflowSimulationSettings>())
	{
		SetSimulationEnabled(Settings->bIsSimulationPlayingByDefault);

		// Initialize the locked state from the enabled state (matches RebuildSimulationScene). When the scene opens paused,
		// this locks it into cache-playback so scrubbing the timeline replays the recorded cache instead of only animating.
		SetSimulationLocked(!IsSimulationEnabled());

		SceneDescription->CacheParams.bEnableAsyncCaching = Settings->bIsAsyncCachingSupported;
		if (Settings->bIsAsyncCachingSupported)
		{
			SceneDescription->CacheParams.bAsyncCaching = Settings->bIsAsyncCachingEnabledByDefault;
		}
		else
		{
			SceneDescription->CacheParams.bAsyncCaching = false;
		}

		SceneDescription->CacheParams.bEnableStopCacheOnNonFinite = Settings->bIsStopCacheOnNonFiniteSupported;
		SceneDescription->CacheParams.bEnableRestartSimulation = Settings->bIsRestartSimulationSupported;

		SceneDescription->bIsGeometryCacheOutputSupported = Settings->bIsGeometryCacheOutputSupported;
	}
}

void FDataflowSimulationScene::OnObjectsReinstanced(const TMap<UObject*, UObject*>& ObjectsMap)
{
	if(UObject* const* InstancedActor = ObjectsMap.Find(PreviewActor))
	{
		if(*InstancedActor)
		{
			PreviewActor = Cast<AActor>(*InstancedActor);
		}
	}
}

FDataflowSimulationScene::~FDataflowSimulationScene()
{
	ResetSimulationScene();

	// Make sure we clear the simulation scene from the scene description 
	// This may cause a crash accesing a dangling pointer when the preview blueprint is force deleted 
	// (see JIRA UE-351651)
	if (IsValid(SceneDescription))
	{
		SceneDescription->SetSimulationScene(nullptr);
	}

#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReinstanced.Remove(OnObjectsReinstancedHandle);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(OnObjectPropertyChangedHandle);
#endif
}

void FDataflowSimulationScene::OnEditorContentPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	// AnimationAsset lives on UDataflowSkeletalContent (our editor content), not on the preview actor
	// or its components. Filter for our specific content.
	if (!Object || Object != GetEditorContent())
	{
		return;
	}

	// When the animation asset changes on the dataflow content, update CacheParams.TimeRange and rebuild the scene.
	// Note: Cannot use GET_MEMBER_NAME_CHECKED because AnimationAsset is a protected member of UDataflowSkeletalContent.
	static const FName AnimationAssetPropertyName(TEXT("AnimationAsset")); // Must stay in sync with the UPROPERTY name in UDataflowSkeletalContent.
	if (Event.GetPropertyName() == AnimationAssetPropertyName)
	{
		// Rebuild first so the new PreviewActor has the updated animation,
		// then read the animation length and update CacheParams.TimeRange + timeline
		ResetSimulationScene();
		CreateSimulationScene();
		UpdateTimelinedataFromAnimations();
	}
}

void FDataflowSimulationScene::UnbindSceneSelection()
{
	if(PreviewActor)
	{
		TInlineComponentArray<UPrimitiveComponent*> PrimComponents;
		PreviewActor->GetComponents(PrimComponents);

		for(UPrimitiveComponent* PrimComponent : PrimComponents)
		{
			PrimComponent->SelectionOverrideDelegate.Unbind();
		}
	}
}

void FDataflowSimulationScene::ResetSimulationScene()
{
	// Release any selected components before the PreviewActor is deleted from the scene
	if (USelection* const SelectedComponents = Selection.GetComponentSelection())
	{
		SelectedComponents->DeselectAll();
	}

	// Destroy the spawned root actor
	if(PreviewActor && GetWorld())
	{
		PreviewActor->ForEachComponent<UActorComponent>(true, [this](UActorComponent* ActorComponent)
		{
			RemoveSceneObject(ActorComponent);
		});
		RemoveSceneObject(PreviewActor);
		
		GetWorld()->EditorDestroyActor(PreviewActor, true);
			
		// Since deletion can be delayed, rename to avoid future name collision
		// Call UObject::Rename directly on actor to avoid AActor::Rename which unnecessarily sunregister and re-register components
		PreviewActor->UObject::Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_AllowPackageLinkerMismatch);
	}
	RemoveSceneObject(RootSceneActor);

	bPreviewSceneDirty = true;
	
	// Unbind the scene selection
	UnbindSceneSelection();
}

void  FDataflowSimulationScene::SetSimulationLocked(const bool bSimulationLocked)
{
	bIsSimulationLocked = bSimulationLocked;

	if (IsValid(PreviewActor))
	{
		// 5.8 hotfix : Send the state of bIsSimulationLocked to the preview blueprint so that special logic can be set for that (see UE-388201)
		const FName IsInCacheModeName("IsInCacheMode");
		DataflowSimulationScene::Private::OverrideBlueprintBoolProperty(PreviewActor, IsInCacheModeName, bIsSimulationLocked);

		// Notify a freshly spawned preview actor (the simulation Blueprint) of the current simulation enabled state
		if (PreviewWorld)
		{
			if (const UDataflowSimulationManager* const SimulationManager = PreviewWorld->GetSubsystem<UDataflowSimulationManager>())
			{
				SimulationManager->NotifyActorOfCurrentSimulationEnabled(PreviewActor);
			}
		}
	}

	// Keep the viewport mode indicator in sync with the lock state.
	PreviewMode = bSimulationLocked ? EDataflowPreviewMode::CachePlayback
		: (IsSimulationEnabled() ? EDataflowPreviewMode::LiveSimulation : EDataflowPreviewMode::Animation);
}

bool FDataflowSimulationScene::IsCacheTrackEnabled() const
{
	// "Cache track enabled" == "viewport is locked to the cache" — one bit of state, exposed under a UI-friendlier name.
	return bIsSimulationLocked;
}

void FDataflowSimulationScene::SetCacheTrackEnabled(bool bEnabled)
{
	// Cache poses are driven by SetStartTime, which UpdateSimulationCache only calls while bIsSimulationLocked
	// is true; flipping the lock is enough. Also refresh the mode text so the viewport indicator matches.
	if (HasRecordedCache())
	{
		SetSimulationLocked(bEnabled);
		PreviewMode = bEnabled ? EDataflowPreviewMode::CachePlayback : EDataflowPreviewMode::LiveSimulation;
	}
}

bool FDataflowSimulationScene::HasRecordedCache() const
{
	if (SceneDescription && SceneDescription->CacheAsset)
	{
		return SceneDescription->CacheAsset->GetMaxNumFrames() > 0;
	}
	return false;
}

void FDataflowSimulationScene::PauseSimulationScene() const
{
	if(!bIsSimulationLocked)
	{
		GetWorld()->GetSubsystem<UDataflowSimulationManager>()->SetSimulationEnabled(false);
		UE::Dataflow::PauseSkeletonAnimation(PreviewActor);
	}
}

void FDataflowSimulationScene::StartSimulationScene() const
{
	if(!bIsSimulationLocked)
	{
		GetWorld()->GetSubsystem<UDataflowSimulationManager>()->SetSimulationEnabled(true);
		UE::Dataflow::StartSkeletonAnimation(PreviewActor);
	}
}

void FDataflowSimulationScene::StepSimulationScene() const
{
	if(!bIsSimulationLocked)
	{
		GetWorld()->GetSubsystem<UDataflowSimulationManager>()->SetSimulationEnabled(true);
		GetWorld()->GetSubsystem<UDataflowSimulationManager>()->SetSimulationStepping(true);
		UE::Dataflow::StepSkeletonAnimation(PreviewActor);
	}
}

bool FDataflowSimulationScene::HasCachingEnabled() const
{
	return (SceneDescription && (SceneDescription->CacheAsset != nullptr));
}

bool FDataflowSimulationScene::IsSimulationEnabled() const
{
	if(!bIsSimulationLocked)
	{
		return GetWorld()->GetSubsystem<UDataflowSimulationManager>()->GetSimulationEnabled();
	}
	return false;
}

void FDataflowSimulationScene::SetSimulationEnabled(bool bEnable) const
{
	GetWorld()->GetSubsystem<UDataflowSimulationManager>()->SetSimulationEnabled(bEnable);
}

void FDataflowSimulationScene::RebuildSimulationScene()
{
	// Unregister components, cache manager, selection...
	ResetSimulationScene();

	// Register components, cache manager, selection...
	CreateSimulationScene();

	// Reset the simulation dirty flag
	if(const TObjectPtr<UDataflowBaseContent>& EditorContent = GetEditorContent())
	{
		EditorContent->SetSimulationDirty(false);
	}

	// Set the locked simulation flag to the inverse of simulation state
	SetSimulationLocked(!IsSimulationEnabled());

	// Update simulation visualizations
	for (const TPair<FName, TUniquePtr<UE::Dataflow::IDataflowSimulationVisualization>>& Visualization : UE::Dataflow::FDataflowSimulationVisualizationRegistry::GetInstance().GetVisualizations())
	{
		if (Visualization.Value.IsValid())
		{
			Visualization.Value->SimulationSceneUpdated(this);
		}
	}
}

void FDataflowSimulationScene::BindSceneSelection()
{
	if(PreviewActor)
	{
		TInlineComponentArray<UPrimitiveComponent*> PrimComponents;
		PreviewActor->GetComponents(PrimComponents);
		
		for(UPrimitiveComponent* PrimComponent : PrimComponents)
		{
			PrimComponent->SelectionOverrideDelegate =
				UPrimitiveComponent::FSelectionOverride::CreateRaw(this, &FDataflowPreviewSceneBase::IsComponentSelected);
		}
	}
}

void FDataflowSimulationScene::UpdateTimelinedataFromAnimations()
{
	float MaxAnimLength = 0.0f;
	if (PreviewActor)
	{
		PreviewActor->ForEachComponent<USkeletalMeshComponent>(true, 
			[&MaxAnimLength](USkeletalMeshComponent* SkeletalMeshComponent)
			{
				if (UAnimSingleNodeInstance* AnimInstance = SkeletalMeshComponent->GetSingleNodeInstance())
				{
					MaxAnimLength = FMath::Max(MaxAnimLength, AnimInstance->GetLength());
				}
			});
	}

	if (MaxAnimLength > 0.0f)
	{
		// Set the time range to start at 0 and end at the animation length.
		// Enforce a minimum time range of one frame so the timeline remains usable with very short animations.
		// Use SetTimeRange to keep CacheParams.TimeRange in sync.
		SetTimeRange(FVector2f(0.0f, FMath::Max(MaxAnimLength, DeltaTime)));
	}
	else
	{
		// No animation - reset to the cache params time range
		SetTimeRange(SceneDescription->CacheParams.TimeRange);
	}

	BroadcastTimeRangeUpdated();
}

void FDataflowSimulationScene::RecomputeNumFrames()
{
	const float ActualLength = TimeRange[1] - TimeRange[0];
	NumFrames = FMath::Max(1, (ActualLength > 0) ? FMath::Floor((ActualLength + UE_SMALL_NUMBER) * SceneDescription->CacheParams.FrameRate) + 1 : 1);
}

void FDataflowSimulationScene::BroadcastTimeRangeUpdated()
{
	RecomputeNumFrames();
	if (OnTimeRangeUpdated.IsBound())
	{
		OnTimeRangeUpdated.Broadcast(*this);
	}
}

void FDataflowSimulationScene::CreateSimulationScene()
{
	const int32 PreviewLOD = GetPreviewLOD();

	if(SimulationGenerator && SceneDescription && GetWorld())
	{
		SimulationGenerator->SetCacheParams(SceneDescription->CacheParams);
		SimulationGenerator->SetCacheAsset(SceneDescription->CacheAsset);
		SimulationGenerator->SetBlueprintClass(SceneDescription->GetBlueprintClass());
		SimulationGenerator->SetBlueprintTransform(SceneDescription->BlueprintTransform);
		SimulationGenerator->SetBlueprintVariables(SceneDescription->BlueprintVariables);
		SimulationGenerator->SetDataflowContent(GetEditorContent());

		TimeRange = SceneDescription->CacheParams.TimeRange;
		NumFrames = (TimeRange[1] > TimeRange[0]) ? FMath::Floor((TimeRange[1] - TimeRange[0] + UE_SMALL_NUMBER) * SceneDescription->CacheParams.FrameRate) + 1 : 1;
		
		DeltaTime = (SceneDescription->CacheParams.FrameRate > 0) ? 1.f / SceneDescription->CacheParams.FrameRate: 0.f;
		PreviewActor = UE::Dataflow::SpawnSimulatedActor(SceneDescription->GetBlueprintClass(), Cast<AChaosCacheManager>(RootSceneActor),
			SceneDescription->CacheAsset, false, GetEditorContent(), SceneDescription->BlueprintTransform, SceneDescription->BlueprintVariables);
		SimulationGenerator->SetDeltaTime(DeltaTime);
		// Setup all the skelmesh animations.
		UE::Dataflow::SetupSkeletonAnimation(PreviewActor, SceneDescription->bSkeletalMeshVisibility);

		if(PreviewActor)
		{
			PreviewActor->ForEachComponent<UActorComponent>(true, [this](UActorComponent* ActorComponent)
			{
				AddSceneObject(ActorComponent, false);
			});
			AddSceneObject(PreviewActor, false);

			// Notify a freshly spawned preview actor (the simulation Blueprint) of the current simulation enabled state
			if (PreviewWorld)
			{
				if (const UDataflowSimulationManager* const SimulationManager = PreviewWorld->GetSubsystem<UDataflowSimulationManager>())
				{
					SimulationManager->NotifyActorOfCurrentSimulationEnabled(PreviewActor);
				}
			}
		}
		AddSceneObject(RootSceneActor, false);

		// Note: Do not force-enable simulation here. The simulation enabled state is managed by:
		// - The constructor (applies bIsSimulationPlayingByDefault after CreateSimulationScene)
		// - User actions (play/pause/step buttons, cache recording)
		// Force-enabling here would auto-start simulation on every property change (e.g. setting CacheAsset),
		// overriding the user's current play/pause state.

		// Pause the animation
		UE::Dataflow::PauseSkeletonAnimation(PreviewActor);
	}

	bPreviewSceneDirty = true;
	
	// update the selection binding since we are constantly editing the graph
	BindSceneSelection();

	SetPreviewLOD(PreviewLOD);
}

void FDataflowSimulationScene::RecordSimulationCache()
{
	if(AChaosCacheManager* CacheManager = Cast<AChaosCacheManager>(RootSceneActor))
	{
		if(SceneDescription->CacheParams.bAsyncCaching)
		{
			if(SimulationGenerator.IsValid())
			{
				SimulationGenerator->RequestGeneratorAction(UE::Dataflow::EDataflowGeneratorActions::StartGenerate);
				// Async recording fills the cache in the background; the viewport replays it as it scrubs.
				SetSimulationLocked(true);
			}
		}
		else
		{
			bIsRecordingCache = true;
			// Recording is a preview mode SetSimulationLocked() does not derive, override it right after.
			SetSimulationLocked(false);
			// Synchronous recording runs the live solver in the viewport while writing into the cache.
			PreviewMode = EDataflowPreviewMode::Recording;
		
			SimulationTime = TimeRange[0] - DeltaTime;
			GetWorld()->GetSubsystem<UDataflowSimulationManager>()->SetSimulationEnabled(true);

			CacheManager->CacheMode = ECacheMode::Record;
			CacheManager->SetStopCacheOnNonFinite(SceneDescription->CacheParams.bStopCacheOnNonFinite);
			CacheManager->SetObservedComponentProperties(CacheManager->CacheMode);
			CacheManager->BeginEvaluate();
		}
	}
}

bool FDataflowSimulationScene::IsRecordingCache() const
{
	// Sync recording drives the viewport (bIsRecordingCache); async recording runs on the generator.
	return bIsRecordingCache || (SimulationGenerator.IsValid() && SimulationGenerator->IsSimulating());
}

void FDataflowSimulationScene::StopRecordingCache()
{
	// Async path: forward to the generator's cancel entry point.
	if (SimulationGenerator.IsValid() && SimulationGenerator->IsSimulating())
	{
		SimulationGenerator->RequestCancel();
		return;
	}

	// Sync path: mimic the natural finish that UpdateSimulationCache runs when SimulationTime hits TimeRange[1].
	// Doing it inline avoids waiting for the next tick, so the button reads as "stopped" right after the click.
	if (bIsRecordingCache)
	{
		if (AChaosCacheManager* const CacheManager = Cast<AChaosCacheManager>(RootSceneActor))
		{
			bIsRecordingCache = false;
			SetSimulationLocked(true);

			CacheManager->EndEvaluate();
			if (UWorld* const World = GetWorld())
			{
				if (UDataflowSimulationManager* const SimManager = World->GetSubsystem<UDataflowSimulationManager>())
				{
					SimManager->SetSimulationEnabled(false);
				}
			}

			CacheManager->CacheMode = ECacheMode::None;
			CacheManager->SetObservedComponentProperties(CacheManager->CacheMode);
			CacheManager->BeginEvaluate();
		}
	}
}

void FDataflowSimulationScene::UpdateSimulationCache()
{
	if(AChaosCacheManager* CacheManager = Cast<AChaosCacheManager>(RootSceneActor))
	{
		if(!bIsRecordingCache)
		{
			if(bIsSimulationLocked)
			{
				// Update the cached simulation at some point in time
				// We need to add delta time because the CHaos Cache Actor incremenet by Dt before recording the first frame
				// The chaos cache manager replays are compensating with this issue and fixing it would break existing caches
				// so we nee dto fix how we replay in Dataflow
				const float ScrollBarTime = SimulationTime - TimeRange[0] + DeltaTime;
				if (ScrollBarTime != CacheManager->StartTime)
				{
					CacheManager->SetStartTime(ScrollBarTime);
				}
			}
		}
		else
		{
			SimulationTime += DeltaTime;
			// End recording at the time range end, or early if an observed adapter exploded (stop-on-non-finite).
			if(SimulationTime >= TimeRange[1]+UE_SMALL_NUMBER || CacheManager->ShouldStopRecording())
			{
				bIsRecordingCache = false;
				// Recording finished: the cache is now replayable, so the viewport is in cache playback.
				SetSimulationLocked(true);

				CacheManager->EndEvaluate();
				GetWorld()->GetSubsystem<UDataflowSimulationManager>()->SetSimulationEnabled(false);
						
				CacheManager->CacheMode = ECacheMode::None;
				CacheManager->SetObservedComponentProperties(CacheManager->CacheMode);
				CacheManager->BeginEvaluate();
			}
		}
	}
}

void FDataflowSimulationScene::SetTimeRange(const FVector2f& NewTimeRange)
{
	TimeRange = NewTimeRange;
	if (SceneDescription)
	{
		SceneDescription->CacheParams.TimeRange = NewTimeRange;
	}
}

void FDataflowSimulationScene::SetPreviewLOD(int32 InLOD)
{
	CurrentPreviewLOD = InLOD;

	if (PreviewActor)
	{
		PreviewActor->ForEachComponent<UActorComponent>(true, [this](UActorComponent* Component)
		{
			if (ILODSyncInterface* const LODInterface = Cast<ILODSyncInterface>(Component))
			{
				LODInterface->SetForceStreamedLOD(CurrentPreviewLOD);
				LODInterface->SetForceRenderedLOD(CurrentPreviewLOD);
			}
		});
	}
}

int32 FDataflowSimulationScene::GetPreviewLOD() const
{
	return CurrentPreviewLOD;
}

FBox FDataflowSimulationScene::GetBoundingBox() const
{
	FBox SceneBounds(ForceInitToZero);
	USelection* const SelectedComponents = Selection.GetComponentSelection();

	TArray<TWeakObjectPtr<UObject>> SelectedObjects;
	const int32 NumSelected = SelectedComponents ? SelectedComponents->GetSelectedObjects(SelectedObjects) : 0;

	if (NumSelected > 0)
	{
		for (const TWeakObjectPtr<const UObject> SelectedObject : SelectedObjects)
		{
			if (const UPrimitiveComponent* const SelectedComponent = Cast<const UPrimitiveComponent>(SelectedObject))
			{
				// Skip billboards: they carry an oversized (-256, 256) bounds.
				const UBillboardComponent* BillboardComponent = Cast<UBillboardComponent>(SelectedComponent);
				if (BillboardComponent == nullptr)
				{
					SceneBounds += SelectedComponent->Bounds.GetBox();
				}
			}
		}
	}

	// Fall back to the whole preview actor when no selection produced a valid box.
	const bool bInvalidBounds = SceneBounds.GetExtent().IsNearlyZero(UE_SMALL_NUMBER);
	if (bInvalidBounds && PreviewActor)
	{
		PreviewActor->ForEachComponent<UPrimitiveComponent>(true, [&SceneBounds](UPrimitiveComponent* PrimComponent)
		{
			const UBillboardComponent* BillboardComponent = Cast<UBillboardComponent>(PrimComponent);
			if (BillboardComponent == nullptr)
			{
				SceneBounds += PrimComponent->Bounds.GetBox();
			}
		});
	}
	return SceneBounds;
}

void FDataflowSimulationScene::TickDataflowScene(const float DeltaSeconds)
{
	if(const TObjectPtr<UDataflowBaseContent>& EditorContent = GetEditorContent())
	{
		if (const TObjectPtr<UDataflow> DataflowGraph = EditorContent->GetDataflowAsset())
		{
			if(!bIsSimulationLocked && (UE::Dataflow::ShouldResetWorld(DataflowGraph, GetWorld(), LastTimeStamp) || EditorContent->IsSimulationDirty()))
			{
				EditorContent->OnContentDataChanged.Broadcast(PreviewActor);
			}
		}

		// Update the simulation cache at the simulation time
		UpdateSimulationCache();
		
		// Update all the skelmesh animations at the simulation time
		UE::Dataflow::UpdateSkeletonAnimation(PreviewActor, SimulationTime);

		// Compute the modified elapsed time after updating the simulation cache (loading/recording) if necessary
		const float ElapsedTime = bIsRecordingCache ? DeltaTime  : DeltaSeconds;

		// Advance the world ticking if necessary
		if (ElapsedTime > 0.0f)
		{
			GetWorld()->Tick(ELevelTick::LEVELTICK_All, ElapsedTime);
		}
	}
}

void FDataflowSimulationScene::AddReferencedObjects(FReferenceCollector& Collector)
{
	FDataflowPreviewSceneBase::AddReferencedObjects(Collector);

	Collector.AddReferencedObject(SceneDescription);
	Collector.AddReferencedObject(PreviewActor);
}

void FDataflowSimulationScene::SceneDescriptionPropertyChanged(const FName& PropertyName)
{
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UDataflowSimulationSceneDescription, CacheParams))
	{
		if(SimulationGenerator)
		{
			SimulationGenerator->SetCacheParams(SceneDescription->CacheParams);
		}

		// Recording uses the scene's TimeRange, so a Preview Properties edit that changes CacheParams.TimeRange
		// (e.g. shortening the recorded window for a geometry-collection scene) must propagate to the scene and
		// refresh the timeline widget. Without this the property edit only reaches the generator, and the
		// viewport/record button keep using the stale animation-derived range.
		if (SceneDescription && TimeRange != SceneDescription->CacheParams.TimeRange)
		{
			TimeRange = SceneDescription->CacheParams.TimeRange;
			BroadcastTimeRangeUpdated();
		}
	}
	else if(PropertyName == GET_MEMBER_NAME_CHECKED(UDataflowSimulationSceneDescription, CacheAsset))
	{
		if(SimulationGenerator)
		{
			SimulationGenerator->SetCacheAsset(SceneDescription->CacheAsset);
		}
	}
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	else if(PropertyName == GET_MEMBER_NAME_CHECKED(UDataflowSimulationSceneDescription, BlueprintClass))
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	{
		if(SimulationGenerator)
		{
			SimulationGenerator->SetBlueprintClass(SceneDescription->GetBlueprintClass());
			SimulationGenerator->SetBlueprintVariables(SceneDescription->BlueprintVariables);
		}
	}
	else if(PropertyName == GET_MEMBER_NAME_CHECKED(UDataflowSimulationSceneDescription, BlueprintTransform))
	{
		if(SimulationGenerator)
		{
			SimulationGenerator->SetBlueprintTransform(SceneDescription->BlueprintTransform);
		}
	}
	else if(PropertyName == GET_MEMBER_NAME_CHECKED(UDataflowSimulationSceneDescription, BlueprintVariables))
	{
		WritePreviewPropertiesToDataflowOwner();
		if(SimulationGenerator)
		{
			SimulationGenerator->SetBlueprintVariables(SceneDescription->BlueprintVariables);
		}
	}
	if(GetEditorContent())
	{
		if(UDataflow* DataflowAsset = GetEditorContent()->GetDataflowAsset())
		{
#if WITH_EDITORONLY_DATA
			DataflowAsset->PreviewCacheParams = SceneDescription->CacheParams;
			DataflowAsset->PreviewCacheAsset = {};
			if (SceneDescription->CacheAsset && SceneDescription->CacheAsset->IsAsset())
			{
				DataflowAsset->PreviewCacheAsset = SceneDescription->CacheAsset;
			}
			DataflowAsset->PreviewBlueprintClass = SceneDescription->GetBlueprintClass();
			DataflowAsset->PreviewBlueprintTransform = SceneDescription->BlueprintTransform;
			DataflowAsset->PreviewGeometryCacheAsset = SceneDescription->GeometryCacheAsset;
			DataflowAsset->PreviewEmbeddedSkeletalMesh = SceneDescription->EmbeddedSkeletalMesh;
			DataflowAsset->PreviewEmbeddedStaticMesh = SceneDescription->EmbeddedStaticMesh;
			DataflowAsset->MarkPackageDirty();
#endif
		}
	}
	
	// Unregister components, cache manager, selection...
	ResetSimulationScene();

	// Register components, cache manager, selection...
	CreateSimulationScene();

	// Re-derive the time range from the animation length only when the preview actor is swapped (blueprint class), so unrelated property edits keep the current range.
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UDataflowSimulationSceneDescription, BlueprintClass) || 
		PropertyName == GET_MEMBER_NAME_CHECKED(UDataflowSimulationSceneDescription, BlueprintVariables))
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	{
		UpdateTimelinedataFromAnimations();
	}
	else
	{
		BroadcastTimeRangeUpdated();
	}
}

void FDataflowSimulationScene::ReadPreviewPropertiesFromDataflowOwner()
{
	if (SceneDescription)
	{
		if (const UDataflowBaseContent* const EditorContent = GetEditorContent())
		{
			if (const IDataflowInstanceInterface* const DataflowInstanceInterface = UE::Dataflow::InstanceUtils::GetDataflowInterfaceFromObject(EditorContent->GetDataflowOwner()))
			{
				const FDataflowInstance& DataflowInstance = DataflowInstanceInterface->GetDataflowInstance();
				SceneDescription->BlueprintVariables.CopyMatchingValuesByName(DataflowInstance.GetPreviewBlueprintVariableOverrides());  // When reading, match the asset variables
			}
		}
	}
}

void FDataflowSimulationScene::WritePreviewPropertiesToDataflowOwner() const
{
	if (SceneDescription)
	{
		if (const UDataflowBaseContent* const EditorContent = GetEditorContent())
		{
			UObject* const DataflowOwner = EditorContent->GetDataflowOwner();
			if (IDataflowInstanceInterface* const DataflowInstanceInterface = UE::Dataflow::InstanceUtils::GetDataflowInterfaceFromObject(DataflowOwner))
			{
				FDataflowInstance& DataflowInstance = DataflowInstanceInterface->GetDataflowInstance();
				DataflowInstance.GetPreviewBlueprintVariableOverrides() = SceneDescription->BlueprintVariables;  // When writing, clobber the asset variables
				DataflowOwner->MarkPackageDirty();
			}
		}
	}
}

bool UDataflowSimulationSceneDescription::IsSelfGeometryCacheSource() const
{
	if (!SimulationScene)
	{
		return false;
	}
	const IDataflowGeometryCachable* const GeometryCachable = DataflowSimulationScene::Private::FindGeometryCachable(SimulationScene->GetPreviewActor());
	return GeometryCachable && GeometryCachable->GetGeometryCacheSkinnedAsset() != nullptr;
}

void UDataflowSimulationSceneDescription::GenerateGeometryCache()
{
	const FText Title = LOCTEXT("DataflowEditor_GenerateGeometryCache_Title", "Generate Geometry Cache");
	constexpr float MessageDuration = 6.f;
	FText Message;
	if (TryGenerateGeometryCache(Message))
	{
		DataflowSimulationScene::Private::ShowSuccessToastMessage(Title, Message, MessageDuration);
	}
	else
	{
		DataflowSimulationScene::Private::ShowErrorToastMessage(Title, Message, MessageDuration);
	}
}

bool UDataflowSimulationSceneDescription::TryGenerateGeometryCache(FText& OutMessage)
{
	if (!ensure(SimulationScene))
	{
		OutMessage = LOCTEXT("DataflowEditor_GenerateGeometryCache_NoSimulationScene", "The simulation scene is closed.");
		return false;
	}
	if (!bIsGeometryCacheOutputSupported)
	{
		OutMessage = LOCTEXT("DataflowEditor_GenerateGeometryCache_Message", "Writing to a geometry cache is not supported for this type of asset");
		return false;
	}

	SimulationScene->ResetSimulationScene();
	SimulationScene->CreateSimulationScene();
	const int32 NumFrames = SimulationScene->GetNumFrames();
	float Time = 0;
	TObjectPtr<AActor> GetRootActor = SimulationScene->GetRootActor();
	TObjectPtr<AActor> PreviewActor = SimulationScene->GetPreviewActor();
	const bool UseSkeletalMesh = EmbeddedSkeletalMesh != nullptr;
	const bool UseStaticMesh = EmbeddedStaticMesh != nullptr;

	// Validate inputs, reporting the specific reason on failure. Only an embedded mesh replays a recorded Chaos cache;
	// a component that bakes its own mesh simulates live and needs none.
	if (!IsSelfGeometryCacheSource() && !CacheAsset)
	{
		OutMessage = LOCTEXT("DataflowEditor_GenerateGeometryCache_NoCache", "No recorded simulation cache. Record a simulation first.");
		return false;
	}
	if (!GeometryCacheAsset)
	{
		OutMessage = LOCTEXT("DataflowEditor_GenerateGeometryCache_NoGeometryCache", "No Geometry Cache asset assigned. Use 'New Geometry Cache' to create one.");
		return false;
	}
	if (!GetRootActor || !PreviewActor)
	{
		OutMessage = LOCTEXT("DataflowEditor_GenerateGeometryCache_NoScene", "Preview scene is not ready.");
		return false;
	}

	IDataflowGeometryCachable* const GeometryCachable = DataflowSimulationScene::Private::FindGeometryCachable(PreviewActor);
	if (!GeometryCachable)
	{
		UE_LOGF(LogDataflowSimulationGeometryCache, Error, "No GeometryCachable Component in the Preview Actor");
		OutMessage = LOCTEXT("DataflowEditor_GenerateGeometryCache_NoCachable", "The preview actor has no component that can produce a geometry cache.");
		return false;
	}

	// Query the cachable interface for an optional skinned asset, if none found the embedded Skeletal mesh or mesh will be used 
	const USkinnedAsset* const SelfSkinnedAsset = GeometryCachable->GetGeometryCacheSkinnedAsset();
	const bool bUseSelfMesh = SelfSkinnedAsset != nullptr;

	if (!bUseSelfMesh && !UseSkeletalMesh && !UseStaticMesh)
	{
		OutMessage = LOCTEXT("DataflowEditor_GenerateGeometryCache_NoEmbeddedMesh", "No Embedded Skeletal Mesh or Embedded Static Mesh assigned.");
		return false;
	}

	const FString MeshName = bUseSelfMesh ? SelfSkinnedAsset->GetName()
		: UseSkeletalMesh ? EmbeddedSkeletalMesh->GetName()
		: EmbeddedStaticMesh->GetName();

	RenderPositions.SetNum(NumFrames);
	int32 MaxPositions = 0;

	// The live bake drives the solver itself, so the simulation has to be running for the world tick to advance it.
	const bool bWasSimulationEnabled = SimulationScene->GetWorld()->GetSubsystem<UDataflowSimulationManager>()->GetSimulationEnabled();
	const bool bWasSimulationLocked = SimulationScene->IsSimulationLocked();
	if (bUseSelfMesh)
	{
		SimulationScene->SetSimulationLocked(false);
		SimulationScene->SetSimulationEnabled(true);
	}

	// A live bake blocks the game thread for the whole time range, so report progress through a cancellable slow task thatrefreshed per frame
#if WITH_EDITOR
	const bool bIsBakeProgressEnabled = bUseSelfMesh;
	constexpr bool bShowCancelButton = true;
	FScopedSlowTask BakeProgress(float(NumFrames), FText::Format(LOCTEXT("DataflowEditor_GenerateGeometryCache_Progress", "Generating geometry cache from '{0}'"), FText::FromString(MeshName)), bIsBakeProgressEnabled);
	BakeProgress.MakeDialog(bShowCancelButton);
#endif

	TUniquePtr<IDataflowGeometryCachable::IState> State = GeometryCachable->BeginGeometryCacheGeneration();

	bool bCancelled = false;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
#if WITH_EDITOR
		BakeProgress.EnterProgressFrame(1.f, FText::Format(LOCTEXT("DataflowEditor_GenerateGeometryCache_ProgressFrame", "Frame {0} of {1}"), FText::AsNumber(Frame + 1), FText::AsNumber(NumFrames)));
		if (BakeProgress.ShouldCancel())
		{
			bCancelled = true;
			break;
		}
#endif

		GeometryCachable->AdvanceGeometryCacheFrame();
		if (bUseSelfMesh)
		{
			// Nothing to replay, so advance the scene the way the viewport does: pose the animation, then tick the world to run the solver, and read back the mesh it deformed.
			UE::Dataflow::UpdateSkeletonAnimation(PreviewActor, SimulationScene->GetTimeRange()[0] + Time);
			if (UWorld* const PreviewWorld = SimulationScene->GetWorld())
			{
				PreviewWorld->Tick(ELevelTick::LEVELTICK_All, SimulationScene->GetDeltaTime());
			}
			RenderPositions[Frame] = GeometryCachable->GetGeometryCachePositions();
		}
		else
		{
			Cast<AChaosCacheManager>(GetRootActor)->SetStartTime(Time); // cache time range is [0, (NumFrames-1)*dt]
			RenderPositions[Frame] = UseSkeletalMesh
				? GeometryCachable->GetGeometryCachePositions(EmbeddedSkeletalMesh)
				: GeometryCachable->GetGeometryCachePositions(EmbeddedStaticMesh);
		}
		MaxPositions = FMath::Max(MaxPositions, RenderPositions[Frame].Num());
		Time += SimulationScene->GetDeltaTime();
	}

	GeometryCachable->EndGeometryCacheGeneration(MoveTemp(State));

	if (bUseSelfMesh)
	{
		SimulationScene->SetSimulationEnabled(bWasSimulationEnabled);
		SimulationScene->SetSimulationLocked(bWasSimulationLocked);
	}

	// Leave the geometry cache untouched on cancel, rather than writing a partial bake.
	if (bCancelled)
	{
		OutMessage = LOCTEXT("DataflowEditor_GenerateGeometryCache_Cancelled", "Generation cancelled. The geometry cache was not modified.");
		return false;
	}

	// For an embedded mesh this means it has no bindings on this asset; for a self-cached one, that the simulation produced nothing to read back.
	if (MaxPositions == 0)
	{
		UE_LOGF(LogDataflowSimulationGeometryCache, Error, "No deformed positions produced for '%ls'.", *MeshName);
		OutMessage = bUseSelfMesh
			? FText::Format(LOCTEXT("DataflowEditor_GenerateGeometryCache_NoSelfPositions", "No deformed positions produced for '{0}'. The simulation may not have run. See the log."), FText::FromString(MeshName))
			: FText::Format(LOCTEXT("DataflowEditor_GenerateGeometryCache_NoPositions", "No deformed positions produced for '{0}'. It may not be embedded in this asset, or differ from the mesh used to generate bindings. See the log."), FText::FromString(MeshName));
		return false;
	}

	auto SaveGeometryCache = [this, &GeometryCachable, &MeshName, &OutMessage](const USkinnedAsset& SkinnedMeshAsset)
		{
			const TOptional<TArray<int32>> OptionalMap = GeometryCachable->GetMeshImportVertexMap(SkinnedMeshAsset);
			if (!OptionalMap)
			{
				UE_LOGF(LogDataflowSimulationGeometryCache, Error, "Failed to get MeshImportVertexMap for '%ls'. See the log for more info.", *MeshName);
				OutMessage = FText::Format(LOCTEXT("DataflowEditor_GenerateGeometryCache_NoSelfVertexMap", "Could not get the import vertex map for '{0}'."), FText::FromString(MeshName));
				return false;
			}
			const TArray<int32>& Map = OptionalMap.GetValue();
			TArray<uint32> ImportedVertexNumbers = TArray<uint32>(reinterpret_cast<const uint32*>(Map.GetData()), Map.Num());
			UE::DataflowSimulationGeometryCache::SaveGeometryCache(*GeometryCacheAsset, float(CacheParams.FrameRate), SkinnedMeshAsset, ImportedVertexNumbers, RenderPositions);
			return true;
		};

	bool bSaveGeometrySuccess = true;
	if (bUseSelfMesh)
	{
		bSaveGeometrySuccess = SaveGeometryCache(*SelfSkinnedAsset);
	}
	else if (UseSkeletalMesh)
	{
		bSaveGeometrySuccess = SaveGeometryCache(*EmbeddedSkeletalMesh);
	}
	else // UseStaticMesh
	{
		UE::DataflowSimulationGeometryCache::SaveGeometryCache(*GeometryCacheAsset, float(CacheParams.FrameRate), *EmbeddedStaticMesh, RenderPositions);
	}
	if (bSaveGeometrySuccess == false)
	{
		return false;
	}

	// SaveGeometryCache bails without a track when the asset has no render data, or when every frame was rejected for not matching its LOD 0 vertex count.
	// Catch that here rather than reporting a success over an empty asset.
	if (GeometryCacheAsset->Tracks.IsEmpty())
	{
		UE_LOGF(LogDataflowSimulationGeometryCache, Error, "Wrote no geometry cache track for '%ls' (%d frames, %d vertices per frame). The read-back vertex count likely differs from the asset's LOD 0.", *MeshName, NumFrames, MaxPositions);
		OutMessage = FText::Format(LOCTEXT("DataflowEditor_GenerateGeometryCache_NoTracks", "Wrote no data for '{0}'. The geometry cache is empty. See the log."), FText::FromString(MeshName));
		return false;
	}

	if (!UE::DataflowSimulationGeometryCache::SavePackage(*GeometryCacheAsset))
	{
		OutMessage = FText::Format(LOCTEXT("DataflowEditor_GenerateGeometryCache_SaveFailed", "Wrote {1} frames into geometry cache '{0}' but could not save it. Check it out or save it manually."), FText::FromString(GeometryCacheAsset->GetName()), FText::AsNumber(NumFrames));
		return false;
	}

	// "Simulated" rather than "generated" on the live path, so it is clear the Cache Collection was not the source.
	OutMessage = bUseSelfMesh
		? FText::Format(LOCTEXT("DataflowEditor_GenerateGeometryCache_SimulatedSuccess", "Simulated {1} frames of '{2}' into geometry cache '{0}'."), FText::FromString(GeometryCacheAsset->GetName()), FText::AsNumber(NumFrames), FText::FromString(MeshName))
		: FText::Format(LOCTEXT("DataflowEditor_GenerateGeometryCache_Success", "Generated geometry cache '{0}' ({1} frames) from '{2}'."), FText::FromString(GeometryCacheAsset->GetName()), FText::AsNumber(NumFrames), FText::FromString(MeshName));
	return true;
}

namespace UE::Dataflow::Private
{
	template<class T>
	T* CreateOrLoad(const FString& PackageName)
	{
		const FName AssetName(FPackageName::GetLongPackageAssetName(PackageName));
		if (UPackage* const Package = CreatePackage(*PackageName))
		{
			LoadPackage(nullptr, *PackageName, LOAD_Quiet | LOAD_EditorOnly);
			T* Asset = FindObject<T>(Package, *AssetName.ToString());
			if (!Asset)
			{
				Asset = NewObject<T>(Package, *AssetName.ToString(), RF_Public | RF_Standalone | RF_Transactional);
				Asset->MarkPackageDirty();
				FAssetRegistryModule::AssetCreated(Asset);
			}
			return Asset;
		}
		return nullptr;
	}

	TObjectPtr<UGeometryCache> NewGeometryCacheDialog(const UObject* NamingAsset = nullptr)
	{
		FSaveAssetDialogConfig Config;
		{
			if (NamingAsset)
			{
				const FString PackageName = NamingAsset->GetOutermost()->GetName();
				Config.DefaultPath = FPackageName::GetLongPackagePath(PackageName);
				Config.DefaultAssetName = FString::Printf(TEXT("GeometryCache_%s"), *NamingAsset->GetName());
			}
			Config.AssetClassNames.Add(UGeometryCache::StaticClass()->GetClassPathName());
			Config.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::Disallow;
			Config.DialogTitleOverride = LOCTEXT("ExportGeometryCacheDialogTitle", "Export Geometry Cache As");
		}

		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");

#if WITH_EDITOR
		FString NewPackageName;
		FText OutError;
		for (bool bFilenameValid = false; !bFilenameValid; bFilenameValid = FFileHelper::IsFilenameValidForSaving(NewPackageName, OutError))
		{
			const FString AssetPath = ContentBrowserModule.Get().CreateModalSaveAssetDialog(Config);
			if (AssetPath.IsEmpty())
			{
				return nullptr;
			}
			NewPackageName = FPackageName::ObjectPathToPackageName(AssetPath);
		}
		return CreateOrLoad<UGeometryCache>(NewPackageName);
#else
		return nullptr;
#endif
	}
};

void UDataflowSimulationSceneDescription::NewGeometryCache()
{
	if (!bIsGeometryCacheOutputSupported)
	{
		const FText Title = LOCTEXT("DataflowEditor_NewGeometryCache_Title", "Dataflow Editor");
		const FText Message = LOCTEXT("DataflowEditor_NewGeometryCache_Message", "Writing to a geometry cache is not supported for this type of asset");
		constexpr float MessageDuration = 5.f;
		DataflowSimulationScene::Private::ShowErrorToastMessage(Title, Message, MessageDuration);

		return;
	}

	const UObject* const NamingAsset = CacheAsset? CacheAsset.Get() : nullptr;
	GeometryCacheAsset = UE::Dataflow::Private::NewGeometryCacheDialog(NamingAsset);
}

UGeometryCache* UDataflowSimulationSceneDescription::CreateGeometryCache(const FString& PackageName)
{
	GeometryCacheAsset = UE::Dataflow::Private::CreateOrLoad<UGeometryCache>(PackageName);
	return GeometryCacheAsset;
}

void UDataflowSimulationSceneDescription::SetSimulationScene(FDataflowSimulationScene* InSimulationScene)
{
	SimulationScene = InSimulationScene;
}

void UDataflowSimulationSceneDescription::SetBlueprintClass(TSubclassOf<AActor> InBlueprintClass)
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (BlueprintClass != InBlueprintClass)
	{
		OnBlueprintClassPreChanged();
		BlueprintClass = InBlueprintClass;
		OnBlueprintClassPostChanged();
	}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

const TSubclassOf<AActor>& UDataflowSimulationSceneDescription::GetBlueprintClass() const
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	return BlueprintClass;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UDataflowSimulationSceneDescription::PreEditChange(FProperty* PropertyAboutToChange)
{
	Super::PreEditChange(PropertyAboutToChange);

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (PropertyAboutToChange && PropertyAboutToChange->GetFName() == GET_MEMBER_NAME_CHECKED(UDataflowSimulationSceneDescription, BlueprintClass))
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	{
		OnBlueprintClassPreChanged();
	}
}

void UDataflowSimulationSceneDescription::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UDataflowSimulationSceneDescription, BlueprintClass))
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	{
		OnBlueprintClassPostChanged();
	}

	if (SimulationScene)
	{
		SimulationScene->SceneDescriptionPropertyChanged(PropertyChangedEvent.GetMemberPropertyName());
	}

	DataflowSimulationSceneDescriptionChanged.Broadcast();
}

void UDataflowSimulationSceneDescription::PostTransacted(const FTransactionObjectEvent& TransactionEvent)
{
	Super::PostTransacted(TransactionEvent);

	// On Undo/Redo, PostEditChangeProperty just gets an empty FPropertyChangedEvent. However this function gets enough info to figure out which property changed
	// ~FDataflowSimulationScene clears SimulationScene, but the transaction buffer keeps this description alive
	// past it, so undo can still land here with no scene left to update (see JIRA UE-386989)
	if (SimulationScene && TransactionEvent.GetEventType() == ETransactionObjectEventType::UndoRedo && TransactionEvent.HasPropertyChanges())
	{
		const TArray<FName>& PropertyNames = TransactionEvent.GetChangedProperties();
		for (const FName& PropertyName : PropertyNames)
		{
			SimulationScene->SceneDescriptionPropertyChanged(PropertyName);
		}
	}
}

void UDataflowSimulationSceneDescription::BeginDestroy()
{
	Super::BeginDestroy();
	UnregisterOnBlueprintCompiledDelegate();
}

void UDataflowSimulationSceneDescription::OnBlueprintClassPreChanged()
{
	UnregisterOnBlueprintCompiledDelegate();
}

void UDataflowSimulationSceneDescription::OnBlueprintClassPostChanged()
{
	const UBlueprintGeneratedClass* const BlueprintGeneratedClass = Cast<const UBlueprintGeneratedClass>(GetBlueprintClass());
	UBlueprint* const Blueprint = BlueprintGeneratedClass ? Cast<UBlueprint>(BlueprintGeneratedClass->ClassGeneratedBy) : nullptr;
	UpdateBlueprintVariables(Blueprint);  // Always call UpdateBlueprintVariables, even with a null Blueprint, so it correctly resets the variables
	RegisterOnBlueprintCompiledDelegate();
}

void UDataflowSimulationSceneDescription::UpdateBlueprintVariables(UBlueprint* Blueprint)
{
	BlueprintVariables.Reset();
	if (const UBlueprintGeneratedClass* const BlueprintGeneratedClass = Blueprint ? Cast<UBlueprintGeneratedClass>(Blueprint->GeneratedClass) : nullptr)
	{
		const UObject* const ClassDefaultObject = BlueprintGeneratedClass->GetDefaultObject();
		for (const FBPVariableDescription& BPVariableDescription : Blueprint->NewVariables)
		{
			if (BPVariableDescription.HasMetaData("BlueprintPrivate") &&
				BPVariableDescription.GetMetaData("BlueprintPrivate") == TEXT("true"))
			{
				continue;
			}

			if (const FProperty* const Property = BlueprintGeneratedClass->FindPropertyByName(BPVariableDescription.VarName))
			{
				const FName VarGuidAsName(BPVariableDescription.VarGuid.ToString());  // VarGuid instead of the VarName, because the variable name can change and FInstancedPropertyBag::SanitizePropertyName
				BlueprintVariables.AddProperty(VarGuidAsName, Property);
				// Seed the bag with the blueprint class default
				if (ClassDefaultObject)
				{
					BlueprintVariables.SetValue(VarGuidAsName, Property, ClassDefaultObject);
				}
			}
		}
	}
	// Must re-sync properties when the blueprint has changed
	if (SimulationScene)
	{
		SimulationScene->ReadPreviewPropertiesFromDataflowOwner();
	}
}

void UDataflowSimulationSceneDescription::RegisterOnBlueprintCompiledDelegate()
{
	if (const UBlueprintGeneratedClass* const BlueprintGeneratedClass = Cast<const UBlueprintGeneratedClass>(GetBlueprintClass()))
	{
		if (UBlueprint* const Blueprint = Cast<UBlueprint>(BlueprintGeneratedClass->ClassGeneratedBy))
		{
			Blueprint->OnCompiled().RemoveAll(this);
			Blueprint->OnCompiled().AddUObject(this, &UDataflowSimulationSceneDescription::UpdateBlueprintVariables);
		}
	}
}

void UDataflowSimulationSceneDescription::UnregisterOnBlueprintCompiledDelegate()
{
	if (const UBlueprintGeneratedClass* const BlueprintGeneratedClass = Cast<const UBlueprintGeneratedClass>(GetBlueprintClass()))
	{
		if (UBlueprint* const Blueprint = Cast<UBlueprint>(BlueprintGeneratedClass->ClassGeneratedBy))
		{
			Blueprint->OnCompiled().RemoveAll(this);
		}
	}
}


#undef LOCTEXT_NAMESPACE

