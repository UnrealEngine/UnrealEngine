// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GridSampleGrassEntityComponent.h"

#include "Algo/Compare.h"

#include "Entity.h"
#include "Bounded.h"
#include "MeshEntityComponent.h"
#include "UObject/Package.h"
#include "Engine/World.h"
#include "ExecutionEngine.h"
#include "ExecutionManager.h"
#include "GridSampleGrassComponent.h"
#include "GridSampleGrassExclusion.h"
#include "GridSampleGrassExclusionEntityComponent.h"
#include "HAL/IConsoleManager.h"
#include "Math/InterpCurve.h"
#include "Misc/App.h"
#include "TransformEntityComponent.h"
#include "UObject/UObjectGlobals.h"
#include "VerseStm.h"
#include "Modules/ModuleManager.h"
#if WITH_EDITOR
#include "RenderingAvailable.h"
#include "AssetRegistry/AssetData.h"
#include "VerseAssetEditorUtils.h"
#include "ComponentVisualizer.h"
#include "ComponentVisualizers/EntityComponentVisualizer.h"
#include "Editor/UnrealEdEngine.h"
#include "EditorViewportClient.h"
#include "UnrealEdGlobals.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "ScopedTransaction.h"
#include "SceneManagement.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "DetailLayoutBuilder.h"
#include "IDetailPropertyRow.h"
#include "IDetailCustomization.h"
#include "PropertyHandle.h"
#include "PropertyEditorModule.h"
#include "VerseVM/VVMNames.h"
#endif

#include "GridSampleGrassSceneGraph.GridSampleGrass.gen.ipp"
#include "GridSampleGrass.grid_sample_grass_outline.gen.ipp"
#include "GridSampleGrass.grid_sample_grass_tuning.gen.ipp"
#include "GridSampleGrass.grid_sample_grass_preset.gen.ipp"
#include "GridSampleGrass.grid_sample_grass_component.gen.ipp"

bool GridSampleGrassSceneGraph::IsGrassEnabled()
{
	static const IConsoleVariable* Enabled = IConsoleManager::Get().FindConsoleVariable(TEXT("r.GridSampleGrass"));
	return Enabled && Enabled->GetInt() != 0;
}

static void StartMeshPolling(UObject* Owner, FTSTicker::FDelegateHandle& Handle, FTickerDelegate Refresh)
{
	check(IsInGameThread());
	FTSTicker::RemoveTicker(Handle);
	constexpr float Interval = 1.0f;
	static uint32 NextPhase = 0;
	const float InitialDelay = Interval * (1 + NextPhase++ % 16) / 16.0f;
	Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Owner, [Owner, &Handle, Refresh, InitialDelay](float DeltaSeconds)
	{
		Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(Owner, [&Handle, Refresh](float DeltaSeconds)
		{
			// Store the next handle first, so removing the component during refresh cancels it too.
			Handle = FTSTicker::GetCoreTicker().AddTicker(Refresh, Interval);
			Refresh.Execute(DeltaSeconds);
			return false;
		}), InitialDelay);
		Refresh.Execute(DeltaSeconds);
		return false;
	}));
}

TArray<GridSampleGrassSceneGraph::FMeshObserver::FRenderCheck> GridSampleGrassSceneGraph::FMeshObserver::RenderChecks;
FTSTicker::FDelegateHandle GridSampleGrassSceneGraph::FMeshObserver::RenderTickerHandle;

bool GridSampleGrassSceneGraph::FMeshObserver::TickRenderOverrides(float DeltaSeconds)
{
	check(IsInGameThread());
	if (IsGrassEnabled() && !IsGarbageCollecting() && !UE::IsSavingPackage())
	{
		static uint64 CheckSerial = 0;
		++CheckSerial;
		// Keep the common check contiguous, so static prefabs only need their mesh's override flag.
		for (FRenderCheck& Check : RenderChecks)
		{
			verse::mesh_component* Mesh = Check.Mesh.Get();
			if (!Mesh || (!Mesh->HasRenderPoseOverride() && !Check.bHadRenderOverride))
			{
				continue;
			}
			Check.bHadRenderOverride = Mesh->HasRenderPoseOverride();
			if (UpdateRenderOverrides(*Mesh, *Check.Subscription) && Check.Observer->LastRenderCheck != CheckSerial)
			{
				Check.Observer->LastRenderCheck = CheckSerial;
				FUpdateConnectorWeak Signal(Check.Observer->ChangeSignal);
				if (Signal.IsActive())
				{
					// Signal queues work, so owner callbacks run later and cannot change this list mid-check.
					FExecutionManager::Get().Signal(Signal);
				}
			}
		}
	}
	return true;
}

void GridSampleGrassSceneGraph::FMeshObserver::Start(verse::component* InOwner, bool bInIncludeDescendants, FSimpleDelegate InRefresh)
{
	check(IsInGameThread());
	if (IsActive() && Owner == InOwner && bIncludeDescendants == bInIncludeDescendants)
	{
		return;
	}
	Stop();
	Owner = InOwner;
	bIncludeDescendants = bInIncludeDescendants;
	Refresh = MoveTemp(InRefresh);
	StartMeshPolling(InOwner, PollTickerHandle, FTickerDelegate::CreateWeakLambda(InOwner, [this](float DeltaSeconds)
	{
		Scan();
		return true;
	}));
	Scan();
}

void GridSampleGrassSceneGraph::FMeshObserver::ClearSubscriptions()
{
	for (FMeshSubscription& Subscription : Meshes)
	{
		if (verse::mesh_component* Mesh = Subscription.Mesh.Get())
		{
			Mesh->GetOnEnabledChangedDelegate().Remove(Subscription.EnabledChangedHandle);
		}
		if (Subscription.RenderCheckIndex != INDEX_NONE)
		{
			RenderChecks.RemoveAtSwap(Subscription.RenderCheckIndex, EAllowShrinking::No);
			if (RenderChecks.IsValidIndex(Subscription.RenderCheckIndex))
			{
				RenderChecks[Subscription.RenderCheckIndex].Subscription->RenderCheckIndex = Subscription.RenderCheckIndex;
			}
		}
	}
	if (RenderChecks.IsEmpty())
	{
		FTSTicker::RemoveTicker(RenderTickerHandle);
		RenderTickerHandle.Reset();
	}
	Meshes.Reset();
	TransformSources.Reset();
	if (UpdateConnector.IsConnected())
	{
		FExecutionManager::Get().Unregister(UpdateConnector);
	}
	if (ChangeSignal.IsConnected())
	{
		FExecutionManager::Get().Unregister(ChangeSignal);
	}
}

void GridSampleGrassSceneGraph::FMeshObserver::Stop()
{
	if (Owner.IsExplicitlyNull())
	{
		return;
	}
	check(IsInGameThread());
	FTSTicker::RemoveTicker(PollTickerHandle);
	PollTickerHandle.Reset();
	ClearSubscriptions();
	Owner.Reset();
	Refresh.Unbind();
}

bool GridSampleGrassSceneGraph::FMeshObserver::UpdateRenderOverrides(const verse::mesh_component& Mesh, FMeshSubscription& Subscription)
{
	// Where the mesh is drawn, kept only while that is not where it is simulated.
	const TOptional<FTransform> RenderTransform = Mesh.HasRenderPoseOverride() ? TOptional<FTransform>(Mesh.GetRenderTransform()) : TOptional<FTransform>();
	const bool bRenderTransformChanged = RenderTransform.IsSet() != Subscription.RenderTransform.IsSet() || (RenderTransform.IsSet() && !RenderTransform->Equals(*Subscription.RenderTransform, UE_DOUBLE_SMALL_NUMBER));
	if (bRenderTransformChanged)
	{
		Subscription.RenderTransform = RenderTransform;
		return true;
	}
	return false;
}

void GridSampleGrassSceneGraph::FMeshObserver::Scan()
{
	if (IsGarbageCollecting() || UE::IsSavingPackage())
	{
		return;
	}
	verse::component* Component = Owner.Get();
	if (!Component || !Component->IsInScene() || !Component->GetEntity())
	{
		Stop();
		return;
	}
	if (!IsGrassEnabled())
	{
		return;
	}
	TArray<TWeakObjectPtr<verse::mesh_component>> NewMeshes;
	TArray<FUpdateConnectorWeak> NewTransformSources;
	const auto GatherEntity = [&NewMeshes, &NewTransformSources](verse::entity* Entity)
	{
		FForEachEntityComponentHelper::ForEachComponent(Entity, [&NewMeshes, &NewTransformSources, Entity](verse::component* Candidate)
		{
			if (verse::mesh_component* Mesh = Cast<verse::mesh_component>(Candidate); Mesh && !Mesh->IsEditorOnly())
			{
				// Watch disabled meshes too, so enabling one does not wait for the fallback scan.
				NewMeshes.Add(Mesh);
				if (verse::transform_component* Transform = Entity->GetComponentByType<verse::transform_component>())
				{
					NewTransformSources.AddUnique(Transform->GetTransformChangedConnector());
				}
			}
			return true;
		});
		return true;
	};
	if (bIncludeDescendants)
	{
		FForEachEntityHelper::ForEachEntityAndDescendants(Component->GetEntity(), GatherEntity);
	}
	else
	{
		GatherEntity(Component->GetEntity());
	}
	const bool bSameMeshes = Algo::Compare(Meshes, NewMeshes, [](const FMeshSubscription& Subscription, const TWeakObjectPtr<verse::mesh_component>& Mesh)
	{
		return Subscription.Mesh == Mesh;
	});
	if (!ChangeSignal.IsConnected() || !bSameMeshes || TransformSources != NewTransformSources)
	{
		ClearSubscriptions();
		Meshes.Reserve(NewMeshes.Num());
		TransformSources = MoveTemp(NewTransformSources);
		// Keep refreshes event driven even if all mesh transform sources disappear.
		ChangeSignal = FExecutionManager::Get().RegisterSyncNode(TEXT("GridSampleGrass.MeshChanged"), true, FUpdateDependencies());
		FUpdateDependencies Dependencies;
		Dependencies.SignaledBy = TransformSources;
		Dependencies.SignaledBy.Add(ChangeSignal);
		UpdateConnector = UWorldExecutionSubsystem::GetEndFrameOrGlobal(Component->GetWorld()).RegisterFunction(TEXT("GridSampleGrass.MeshUpdate"), [Callback = Refresh](float DeltaSeconds)
		{
			AutoRTFM::OnCommit([Callback]()
			{
				if (IsGrassEnabled())
				{
					Callback.ExecuteIfBound();
				}
			});
		}, Dependencies);
		for (const TWeakObjectPtr<verse::mesh_component>& WeakMesh : NewMeshes)
		{
			verse::mesh_component* Mesh = WeakMesh.Get();
			if (!Mesh)
			{
				continue;
			}
			const auto SignalRefresh = [WeakOwner = Owner, Signal = FUpdateConnectorWeak(ChangeSignal)](verse::mesh_component&)
			{
				AutoRTFM::OnCommit([WeakOwner, Signal]() mutable
				{
					if (WeakOwner.IsValid() && Signal.IsActive())
					{
						FExecutionManager::Get().Signal(Signal);
					}
				});
			};
			Meshes.Add({WeakMesh, Mesh->GetOnEnabledChangedDelegate().AddWeakLambda(Component, SignalRefresh)});
		}
	}
	// Register after the array is complete, so subscription addresses stay fixed until cleanup.
	for (FMeshSubscription& Subscription : Meshes)
	{
		if (verse::mesh_component* Mesh = Subscription.Mesh.Get())
		{
			if (Subscription.RenderCheckIndex == INDEX_NONE)
			{
				Subscription.RenderCheckIndex = RenderChecks.Add({Subscription.Mesh, this, &Subscription, false});
			}
			UpdateRenderOverrides(*Mesh, Subscription);
			RenderChecks[Subscription.RenderCheckIndex].bHadRenderOverride = Mesh->HasRenderPoseOverride();
		}
	}
	if (!RenderChecks.IsEmpty() && !RenderTickerHandle.IsValid())
	{
		RenderTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&FMeshObserver::TickRenderOverrides));
	}
	// Mesh assets and bounds can change without a transform or enabled notification.
	const FSimpleDelegate Callback = Refresh;
	AutoRTFM::OnCommit([Callback]() { Callback.ExecuteIfBound(); });
}

void FGridSampleGrassEntityOutline::Sample(TArray<FVector2D>& OutPoints, int32 SamplesPerSegment) const
{
	OutPoints.Reset();
	// Leave room for exclusions so a single grass outline is not dropped.
	constexpr int32 MaxInclusionVertices = GridSampleGrassExclusion::MaxCoverageVertices - GridSampleGrassExclusion::ReservedExclusionVertices;
	if ((!bSmooth && Points.Num() <= MaxInclusionVertices) || Points.Num() < 3 || Points.ContainsByPredicate([](const FVector2D& Point) { return Point.ContainsNaN(); }))
	{
		OutPoints = Points;
		return;
	}
	FInterpCurveVector2D Curve;
	Curve.Points.Reserve(Points.Num());
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		// Keys are already ordered, so no insertion search is needed.
		Curve.Points.Emplace((float)Index, Points[Index]);
		Curve.Points.Last().InterpMode = bSmooth ? CIM_CurveAuto : CIM_Linear;
	}
	Curve.SetLoopKey((float)Points.Num());
	Curve.AutoSetTangents(0.0f, false);
	const int32 NumSamples = (int32)FMath::Min<int64>((int64)Points.Num() * FMath::Clamp(SamplesPerSegment, 1, 32), MaxInclusionVertices);
	OutPoints.Reserve(NumSamples);
	for (int32 Index = 0; Index < NumSamples; ++Index)
	{
		OutPoints.Add(Curve.Eval((float)((double)Index * Points.Num() / NumSamples), FVector2D::ZeroVector));
	}
}

namespace verse
{
GRID_SAMPLE_GRASS_COMPONENT_IMPL();

UClass* grid_sample_grass_preset::GetAssetStaticClass() const { return UGridSampleGrassPreset::StaticClass(); }

void GridSampleGrass::MakeDefaultTuning(FGridSampleGrassTuning& Tuning)
{
	Tuning = GetDefault<UGridSampleGrassComponent>()->Tuning;
}

void grid_sample_grass_component::OnInitializedInternal()
{
	Super::OnInitializedInternal();
	TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);
}

void grid_sample_grass_component::OnUninitializingInternal()
{
	TransformComponent.Reset();
	Super::OnUninitializingInternal();
}

void grid_sample_grass_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();
	StartGrass();
}

void grid_sample_grass_component::StartGrass()
{
	UWorld* World = GetWorld();
	if (!FApp::CanEverRender() || !World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	FieldSubsystem = World->GetSubsystem<UGridSampleGrassFieldSubsystem>();
	UpdateMeshTracking();
	if (FieldSubsystem.IsValid())
	{
		FieldSubsystem->AddMember(this, FGridSampleGrassGatherMember::CreateUObject(this, &ThisClass::GatherFieldMember), FGridSampleGrassReportIssue::CreateUObject(this, &ThisClass::SetMemberIssue));
	}
	// Follow final transforms in both editor and game worlds, including late prefab movement.
	FUpdateDependencies Dependencies;
	Dependencies.SignaledBy.Add(TransformComponent->GetTransformChangedConnector());
	TransformConnector = UWorldExecutionSubsystem::GetEndFrameOrGlobal(World).RegisterObject(this, (TUObjectExecuteFn)&ThisClass::UpdateTransform, Dependencies);
#if WITH_EDITOR
	PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &ThisClass::OnObjectPropertyChanged);
#endif
}

#if WITH_EDITOR
UE::RenderCore::FOnRenderingAvailableRegistration grid_sample_grass_component::RenderingAvailableRegistration(ERenderingAvailablePhase::Dependents, &grid_sample_grass_component::HandleRenderingAvailable);

void grid_sample_grass_component::HandleRenderingAvailable()
{
	// StaticClass falls back to UObject while the Verse class is unbound, which the iterator would downcast.
	if (StaticClass() == UObject::StaticClass())
	{
		return;
	}

	UE::RenderCore::RedoForAllObjects<grid_sample_grass_component>([](grid_sample_grass_component& Component)
	{
		// The transform connector is registered once the start got past the render check.
		if (!Component.IsInScene() || Component.TransformConnector.IsConnected())
		{
			return;
		}
		// The start follows the transform component found when the component initialized, which can have been removed from the
		// entity since, even if it is still alive.
		const entity* OwningEntity = Component.GetEntity();
		if (OwningEntity && Component.TransformComponent.IsValid() && Component.TransformComponent.Get() == OwningEntity->GetTransformComponent())
		{
			Component.StartGrass();
		}
	});
}
#endif // WITH_EDITOR

void grid_sample_grass_component::OnRemovingFromSceneInternal()
{
	StopGrass();
	Super::OnRemovingFromSceneInternal();
}

void grid_sample_grass_component::BeginDestroy()
{
	StopGrass();
	Super::BeginDestroy();
}

void grid_sample_grass_component::StopGrass()
{
	MeshObserver.Stop();
	if (BoundPreset.IsValid())
	{
		BoundPreset->GetOnAssetPathNameReplicated().RemoveAll(this);
		BoundPreset.Reset();
	}
	if (TransformConnector.IsConnected())
	{
		FExecutionManager::Get().Unregister(TransformConnector);
	}
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
	PropertyChangedHandle.Reset();
#endif
	if (FieldSubsystem.IsValid())
	{
		FieldSubsystem->RemoveMember(this);
	}
	FieldSubsystem.Reset();
	MemberIssue = EGridSampleGrassMemberIssue::None;
}

void grid_sample_grass_component::RefreshGrass()
{
	// A rolled-back Verse setting must not change the rendered field.
	AutoRTFM::OnCommit([WeakThis = TWeakObjectPtr<grid_sample_grass_component>(this)]
	{
		if (grid_sample_grass_component* Component = WeakThis.Get(); Component && Component->FieldSubsystem.IsValid())
		{
			Component->UpdateMeshTracking();
			Component->FieldSubsystem->MarkMemberDirty(Component);
		}
	});
}

void grid_sample_grass_component::UpdateTransform(float DeltaSeconds) { RefreshGrass(); }

UGridSampleGrassComponent* grid_sample_grass_component::GetField() const
{
	return FieldSubsystem.IsValid() ? FieldSubsystem->FindMemberField(*this) : nullptr;
}

void grid_sample_grass_component::GatherFieldMember(FGridSampleGrassMemberData& Data)
{
	MemberIssue = EGridSampleGrassMemberIssue::None;
	const TOptional<TNonNullPtr<grid_sample_grass_preset>>& Preset = _Preset.Get();
	grid_sample_grass_preset* Asset = Preset.IsSet() ? Preset.GetValue().Get() : nullptr;
	if (BoundPreset.Get() != Asset)
	{
		if (BoundPreset.IsValid())
		{
			BoundPreset->GetOnAssetPathNameReplicated().RemoveAll(this);
		}
		BoundPreset = Asset;
		if (Asset)
		{
			// The asset path can arrive after the replicated component property.
			Asset->GetOnAssetPathNameReplicated().AddUObject(this, &ThisClass::RefreshGrass);
		}
	}
	if (!Preset.IsSet() && !LocalPreset)
	{
		LocalPreset = NewObject<UGridSampleGrassPreset>(this, NAME_None, RF_Transient);
		LocalPreset->Tuning = _Tuning.Get();
	}
	Data.Preset = Preset.IsSet() ? GetPresetAsset() : LocalPreset.Get();
	MemberIssue = Preset.IsSet() && !Data.Preset.IsValid() ? EGridSampleGrassMemberIssue::PresetUnavailable : EGridSampleGrassMemberIssue::None;
	Data.bEnabled = _Enabled.Get() && IsInScene().IsSet();
	Data.bLandscape = _UseLandscapeHeight.Get();
	Data.bHideBelowField = _HideBelowField.Get();
	Data.HideBelowFieldOffsetCm = (float)_HideBelowFieldOffsetCm.Get();
#if WITH_EDITOR
	Data.bEnabled &= GetWorld()->IsGameWorld() || !bHiddenInEditor;
#endif
	if (Data.bEnabled && TransformComponent.IsValid())
	{
		Data.Issue = BuildOutline(Data.Outline);
	}
	else
	{
		Data.bEnabled = false;
	}
}

FTransform grid_sample_grass_component::GetGrassTransform() const
{
	return TransformComponent.IsValid() ? TransformComponent->GetGlobalFTransform() : FTransform::Identity;
}

FGridSampleGrassEntityOutline grid_sample_grass_component::MakeDefaultOutline() const
{
	FVector2D Min(-_HalfWidthCm.Get(), -_HalfDepthCm.Get());
	FVector2D Max(_HalfWidthCm.Get(), _HalfDepthCm.Get());
	if (_UseOwnerBounds.Get() && OwnerBounds.IsValid)
	{
		Min = FVector2D(OwnerBounds.Min);
		Max = FVector2D(OwnerBounds.Max);
	}
	if (Min.X >= Max.X || Min.Y >= Max.Y)
	{
		return {};
	}
	FGridSampleGrassEntityOutline Outline;
	Outline.Points = {Min, {Max.X, Min.Y}, Max, {Min.X, Max.Y}};
	return Outline;
}

void grid_sample_grass_component::SampleOutline(TArray<FVector2D>& OutPoints) const
{
	// Rendering and the editor preview use the same outline and sampling settings.
	const FGridSampleGrassEntityOutline Outline = _Outline.Get().Points.IsEmpty() ? MakeDefaultOutline() : _Outline.Get();
	const UGridSampleGrassPreset* Preset = GetPresetAsset();
	Outline.Sample(OutPoints, Preset ? Preset->Tuning.CoverageSplineSamplesPerSegment : _Tuning.Get().CoverageSplineSamplesPerSegment);
}

EGridSampleGrassMemberIssue grid_sample_grass_component::BuildOutline(FGridSampleGrassMemberOutline& OutOutline) const
{
	const FTransform Frame = GetGrassTransform();
	const FVector Scale = Frame.GetScale3D();
	TArray<FVector2D> Points;
	SampleOutline(Points);
	FVector2D Extent(1.0);
	for (FVector2D& Point : Points)
	{
		// The shared actor outline builder takes centimeters without transform scale.
		Point *= FVector2D(Scale.X, Scale.Y);
		Extent.X = FMath::Max(Extent.X, FMath::Abs(Point.X));
		Extent.Y = FMath::Max(Extent.Y, FMath::Abs(Point.Y));
	}
	return OutOutline.Build(Frame, Extent, MoveTemp(Points));
}

void grid_sample_grass_component::SetOutline(const FGridSampleGrassEntityOutline& Outline)
{
	_Outline.Set(Outline, this);
	RefreshGrass();
}

void grid_sample_grass_component::OnRep__Outline() { RefreshGrass(); }

void grid_sample_grass_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	grid_sample_grass_component* Grass = CastChecked<grid_sample_grass_component>(InThis);
	Collector.AddReferencedObject(Grass->LocalPreset, InThis);
#if WITH_EDITOR
	Collector.AddReferencedObject(Grass->OutlinePreview, InThis);
#endif
}

UGridSampleGrassPreset* grid_sample_grass_component::GetPresetAsset() const
{
	const TOptional<TNonNullPtr<grid_sample_grass_preset>>& Preset = _Preset.Get();
	return Preset.IsSet() ? Preset.GetValue()->Get<UGridSampleGrassPreset>() : nullptr;
}

void grid_sample_grass_component::SetPresetAsset(UGridSampleGrassPreset* Preset)
{
	TOptional<TNonNullPtr<grid_sample_grass_preset>> Reference;
	if (Preset)
	{
#if WITH_EDITOR
		// The asset picker records overrides so prefab saves keep the selected preset.
		grid_sample_grass_preset* Wrapper = CastChecked<grid_sample_grass_preset>(UE::VerseAssetsEditor::NewVerseAsset(this, grid_sample_grass_preset::StaticClass(), FAssetData(Preset)));
#else
		grid_sample_grass_preset* Wrapper = NewObject<grid_sample_grass_preset>(this, NAME_None, RF_Transactional);
		Wrapper->SetAssetPath(Preset->GetPathName());
#endif
		Reference = TNonNullPtr<grid_sample_grass_preset>(Wrapper);
	}
	SetPreset(Eaccessor{}, Reference);
}

#if WITH_EDITOR
void grid_sample_grass_component::SetLocalTuning(const FGridSampleGrassTuning& Tuning)
{
	_Tuning.Set(Tuning, this);
	OnTuningChanged();
}

#endif

void grid_sample_grass_component::OnTuningChanged()
{
	AutoRTFM::OnCommit([WeakThis = TWeakObjectPtr<grid_sample_grass_component>(this)]
	{
		if (grid_sample_grass_component* Component = WeakThis.Get())
		{
			if (Component->LocalPreset)
			{
				Component->LocalPreset->Tuning = Component->_Tuning.Get();
				// Rebuild the rendered field too, so edits to local settings appear immediately.
				UGridSampleGrassFieldSubsystem::NotifyPresetChanged(Component->LocalPreset);
			}
			Component->RefreshGrass();
		}
	});
}

bool grid_sample_grass_component::GetUseOwnerBounds(Eaccessor) { return _UseOwnerBounds.Get(); }
void grid_sample_grass_component::SetUseOwnerBounds(Eaccessor, bool Value)
{
	_UseOwnerBounds.Set(Value, this);
	RefreshGrass();
}
void grid_sample_grass_component::OnRep__UseOwnerBounds() { RefreshGrass(); }

FBox grid_sample_grass_component::GatherOwnerBounds() const
{
	FBox Bounds(ForceInit);
	if (!_UseOwnerBounds.Get() || !_Outline.Get().Points.IsEmpty() || !GetEntity() || !TransformComponent.IsValid())
	{
		return Bounds;
	}
	const FTransform Frame = TransformComponent->GetGlobalFTransform();
	for (const GridSampleGrassSceneGraph::FMeshObserver::FMeshSubscription& Entry : MeshObserver.GetMeshes())
	{
		if (mesh_component* Mesh = Entry.Mesh.Get(); Mesh && Mesh->IsInScene() && Mesh->IsEnabled())
		{
			FBoundedBox LocalBounds;
			Mesh->GetBoundedLocalBox(LocalBounds);
			if (LocalBounds.bValid)
			{
				// Matrix composition preserves the shear from rotation under nonuniform owner scale.
				Bounds += FBoundedBox::ToFBox(LocalBounds).TransformBy(Mesh->GetRenderTransform().ToMatrixWithScale() * Frame.ToInverseMatrixWithScale());
			}
		}
	}
	return Bounds;
}

void grid_sample_grass_component::UpdateMeshTracking()
{
	if (_Enabled.Get() && _UseOwnerBounds.Get() && _Outline.Get().Points.IsEmpty() && IsInScene())
	{
		MeshObserver.Start(this, true, FSimpleDelegate::CreateUObject(this, &ThisClass::UpdateOwnerBounds));
	}
	else
	{
		MeshObserver.Stop();
		OwnerBounds.Init();
	}
}

void grid_sample_grass_component::UpdateOwnerBounds()
{
	if (GridSampleGrassSceneGraph::IsGrassEnabled() && !IsGarbageCollecting() && !UE::IsSavingPackage())
	{
		const FBox Bounds = GatherOwnerBounds();
		if (Bounds.IsValid != OwnerBounds.IsValid || (Bounds.IsValid && !Bounds.Equals(OwnerBounds, 0.01)))
		{
			OwnerBounds = Bounds;
			RefreshGrass();
		}
	}
}

TOptional<TNonNullPtr<grid_sample_grass_preset>> grid_sample_grass_component::GetPreset(Eaccessor) { return _Preset.Get(); }
void grid_sample_grass_component::SetPreset(Eaccessor, const TOptional<TNonNullPtr<grid_sample_grass_preset>>& Value)
{
	_Preset.Set(Value, this);
	RefreshGrass();
}
void grid_sample_grass_component::OnRep__Preset() { RefreshGrass(); }

void grid_sample_grass_component::Enable()
{
	SetEnabled(true);
}
void grid_sample_grass_component::Disable()
{
	SetEnabled(false);
}
TOptional<EVerseTrue> grid_sample_grass_component::IsEnabled() const
{
	return _Enabled.Get() ? TOptional<EVerseTrue>(EVerseTrue::Value) : TOptional<EVerseTrue>();
}

void grid_sample_grass_component::SetEnabled(bool Value)
{
	if (_Enabled.Get() != Value)
	{
		_Enabled.Set(Value, this);
		RefreshGrass();
	}
}
void grid_sample_grass_component::OnRep__Enabled() { RefreshGrass(); }

double grid_sample_grass_component::GetHalfWidthCm(Eaccessor) { return _HalfWidthCm.Get(); }
void grid_sample_grass_component::SetHalfWidthCm(Eaccessor, double Value)
{
	_HalfWidthCm.Set(Value, this);
	RefreshGrass();
}
void grid_sample_grass_component::OnRep__HalfWidthCm() { RefreshGrass(); }

double grid_sample_grass_component::GetHalfDepthCm(Eaccessor) { return _HalfDepthCm.Get(); }
void grid_sample_grass_component::SetHalfDepthCm(Eaccessor, double Value)
{
	_HalfDepthCm.Set(Value, this);
	RefreshGrass();
}
void grid_sample_grass_component::OnRep__HalfDepthCm() { RefreshGrass(); }

bool grid_sample_grass_component::GetUseLandscapeHeight(Eaccessor) { return _UseLandscapeHeight.Get(); }
void grid_sample_grass_component::SetUseLandscapeHeight(Eaccessor, bool Value)
{
	_UseLandscapeHeight.Set(Value, this);
	RefreshGrass();
}
void grid_sample_grass_component::OnRep__UseLandscapeHeight() { RefreshGrass(); }

bool grid_sample_grass_component::GetHideBelowField(Eaccessor) { return _HideBelowField.Get(); }
void grid_sample_grass_component::SetHideBelowField(Eaccessor, bool Value)
{
	_HideBelowField.Set(Value, this);
	RefreshGrass();
}
void grid_sample_grass_component::OnRep__HideBelowField() { RefreshGrass(); }

double grid_sample_grass_component::GetHideBelowFieldOffsetCm(Eaccessor) { return _HideBelowFieldOffsetCm.Get(); }
void grid_sample_grass_component::SetHideBelowFieldOffsetCm(Eaccessor, double Value)
{
	_HideBelowFieldOffsetCm.Set(Value, this);
	RefreshGrass();
}
void grid_sample_grass_component::OnRep__HideBelowFieldOffsetCm() { RefreshGrass(); }

#if WITH_EDITOR
FText grid_sample_grass_component::GetPlacementIssue() const
{
	if (!_Enabled.Get())
	{
		return NSLOCTEXT("GridSampleGrass", "EntityDisabled", "This grass patch is disabled. Enable it to render grass.");
	}
	if (bHiddenInEditor)
	{
		return NSLOCTEXT("GridSampleGrass", "EntityHidden", "This grass patch is hidden in the editor.");
	}
	return GridSampleGrassEditing::GetMemberIssueText(MemberIssue);
}

FText grid_sample_grass_component::GetShapeSource() const
{
	if (!_Outline.Get().Points.IsEmpty())
	{
		return NSLOCTEXT("GridSampleGrass", "ShapeCustomOutline", "Custom outline. Owner bounds and manual dimensions are inactive until the outline is cleared.");
	}
	if (_UseOwnerBounds.Get())
	{
		return OwnerBounds.IsValid
			? NSLOCTEXT("GridSampleGrass", "ShapeOwnerBounds", "Owner mesh bounds. Uses a rectangle around the entity and child meshes, not their exact silhouettes.")
			: NSLOCTEXT("GridSampleGrass", "ShapeManualFallback", "No usable owner mesh bounds. Using the manual half width and half depth below.");
	}
	return NSLOCTEXT("GridSampleGrass", "ShapeManualRectangle", "Manual rectangle. Full width and depth are twice the half dimensions below, before entity scale.");
}

UGridSampleGrassOutlineComponent* grid_sample_grass_component::GetOutlinePreview()
{
	if (!OutlinePreview)
	{
		// The editor bridge needs a component for picking. Shape data stays on the entity.
		OutlinePreview = NewObject<UGridSampleGrassOutlineComponent>(this, NAME_None, RF_Transient);
	}
	return OutlinePreview;
}

void grid_sample_grass_component::EditOutline(const FGridSampleGrassEntityOutline& Outline, EPropertyChangeType::Type ChangeType)
{
	GridSampleGrassEditing::EditProperty(*this, Verse::Names::VersePropToUEFName(TEXT("_Outline")), [this, &Outline]() { SetOutline(Outline); }, ChangeType);
}

void grid_sample_grass_component::SetHiddenInEditor(bool bHidden)
{
	bHiddenInEditor = bHidden;
	RefreshGrass();
}

void grid_sample_grass_component::PostEditUndo()
{
	Super::PostEditUndo();
	OwnerBounds = GatherOwnerBounds();
	OnTuningChanged();
}

void grid_sample_grass_component::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	FGridSampleGrassTuning Tuning = _Tuning.Get();
	GridSampleGrassEditing::SanitizeTuning(Tuning);
	GridSampleGrassEditing::RefreshResolvedSummaries(Tuning);
	_Tuning.Set(Tuning, this);
	OwnerBounds = GatherOwnerBounds();
	if (!(Event.ChangeType & EPropertyChangeType::Interactive) && (!Event.MemberProperty || Event.MemberProperty->GetFName() == Verse::Names::VersePropToUEFName(TEXT("_Tuning"))))
	{
		OnTuningChanged();
	}
	Super::PostEditChangeProperty(Event);
	RefreshGrass();
}

void grid_sample_grass_component::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	const TOptional<TNonNullPtr<grid_sample_grass_preset>>& Preset = _Preset.Get();
	// The wrapper broadcasts when its asset path is edited. Preset tuning has its own notification.
	if (Preset.IsSet() && Object == Preset.GetValue().Get())
	{
		RefreshGrass();
	}
}
#endif
}

#if WITH_EDITOR
namespace
{
	struct HGridSampleGrassOutlinePoint : HComponentVisProxy
	{
		DECLARE_HIT_PROXY();
		HGridSampleGrassOutlinePoint(const UActorComponent* Component, int32 InIndex) : HComponentVisProxy(Component, HPP_Foreground), Index(InIndex) {}
		int32 Index;
	};
	IMPLEMENT_HIT_PROXY(HGridSampleGrassOutlinePoint, HComponentVisProxy);

	/** The component an outline belongs to, either a grass patch or a grass exclusion. */
	struct FGridSampleGrassOutlineOwner
	{
		explicit FGridSampleGrassOutlineOwner(UObject* Object) : Grass(Cast<verse::grid_sample_grass_component>(Object)), Exclusion(Cast<verse::grid_sample_grass_exclusion_component>(Object)) {}
		bool IsValid() const { return Grass || Exclusion; }
		bool ShowsOutline() const { return Grass || Exclusion->HasCustomOutlineShape(); }
		FTransform GetFrame() const { return Grass ? Grass->GetGrassTransform() : Exclusion->GetOutlineTransform(); }
		const FGridSampleGrassEntityOutline& GetOutline() const { return Grass ? Grass->GetOutline() : Exclusion->GetOutline(); }
		UActorComponent* GetPreview() const { return Grass ? Grass->GetOutlinePreview() : Exclusion->GetOutlinePreview(); }
		void Edit(const FGridSampleGrassEntityOutline& Outline, EPropertyChangeType::Type ChangeType = EPropertyChangeType::ValueSet) const { Grass ? Grass->EditOutline(Outline, ChangeType) : Exclusion->EditOutline(Outline, ChangeType); }
		void Sample(TArray<FVector2D>& OutPoints) const { Grass ? Grass->SampleOutline(OutPoints) : Exclusion->SampleOutline(OutPoints); }
		bool HasIssue() const
		{
			FGridSampleGrassMemberOutline Validated;
			return Grass && Grass->BuildOutline(Validated) != EGridSampleGrassMemberIssue::None;
		}
		verse::grid_sample_grass_component* Grass;
		verse::grid_sample_grass_exclusion_component* Exclusion;
	};

	class FGridSampleGrassOutlineVisualizer final : public FComponentVisualizer
	{
	public:
		virtual bool ShouldAutoSelectElementOnHandleClick() const override { return false; }
		virtual UActorComponent* GetEditedComponent() const override { return GetOwner().IsValid() ? GetOwner().GetPreview() : nullptr; }
		virtual void EndEditing() override
		{
			Transaction.Reset();
			Edited.Reset();
			SelectedPoint = INDEX_NONE;
		}

		virtual void DrawVisualization(const UActorComponent* Component, const FSceneView*, FPrimitiveDrawInterface* PDI) override
		{
			// Saving a prefab rebuilds its placed copies, and the editor can still ask to draw the old one for a frame.
			if (!Component)
			{
				return;
			}
			const FGridSampleGrassOutlineOwner Source(Component->GetOuter());
			if (!Source.IsValid() || !Source.ShowsOutline())
			{
				return;
			}
			TArray<FVector2D> Points;
			Source.Sample(Points);
			const FTransform Frame = Source.GetFrame();
			if (Frame.ContainsNaN() || Points.ContainsByPredicate([](const FVector2D& Point) { return Point.ContainsNaN(); }))
			{
				return;
			}
			const FColor Color = Source.HasIssue() ? FColor::Red : FColor(90, 220, 110);
			for (int32 Index = 0; Index < Points.Num(); ++Index)
			{
				PDI->DrawLine(Frame.TransformPosition(FVector(Points[Index], 0.0)), Frame.TransformPosition(FVector(Points[(Index + 1) % Points.Num()], 0.0)), Color, SDPG_Foreground, 2.0f);
			}
			const FGridSampleGrassEntityOutline& Outline = Source.GetOutline();
			for (int32 Index = 0; Index < Outline.Points.Num(); ++Index)
			{
				PDI->SetHitProxy(new HGridSampleGrassOutlinePoint(Component, Index));
				PDI->DrawPoint(Frame.TransformPosition(FVector(Outline.Points[Index], 0.0)), Edited.Get() == Component->GetOuter() && Index == SelectedPoint ? FColor::Orange : FColor::White, 12.0f, SDPG_Foreground);
				PDI->SetHitProxy(nullptr);
			}
		}

		virtual bool VisProxyHandleClick(FEditorViewportClient*, HComponentVisProxy* Proxy, const FViewportClick&) override
		{
			if (!Proxy || !Proxy->IsA(HGridSampleGrassOutlinePoint::StaticGetType()) || !Proxy->Component.IsValid())
			{
				return false;
			}
			Edited = Proxy->Component->GetOuter();
			SelectedPoint = static_cast<HGridSampleGrassOutlinePoint*>(Proxy)->Index;
			return HasPoint();
		}

		virtual bool GetWidgetLocation(const FEditorViewportClient*, FVector& Location) const override
		{
			if (!HasPoint())
			{
				return false;
			}
			const FGridSampleGrassOutlineOwner Owner = GetOwner();
			Location = Owner.GetFrame().TransformPosition(FVector(Owner.GetOutline().Points[SelectedPoint], 0.0));
			return true;
		}

		virtual bool GetCustomInputCoordinateSystem(const FEditorViewportClient* ViewportClient, FMatrix& Matrix) const override
		{
			// World space keeps the world axes, a drag along them still lands in the outline plane.
			if (!HasPoint() || !ViewportClient || ViewportClient->GetWidgetCoordSystemSpace() != COORD_Local)
			{
				return false;
			}
			Matrix = GetOwner().GetFrame().ToMatrixNoScale();
			return true;
		}

		virtual bool HandleInputDelta(FEditorViewportClient*, FViewport*, FVector& Translate, FRotator&, FVector&) override
		{
			if (!HasPoint())
			{
				return false;
			}
			if (!Translate.IsNearlyZero())
			{
				if (!Transaction)
				{
					Transaction = MakeUnique<FScopedTransaction>(NSLOCTEXT("GridSampleGrass", "MoveOutlinePoint", "Move Grass Outline Point"));
				}
				const FGridSampleGrassOutlineOwner Owner = GetOwner();
				FGridSampleGrassEntityOutline Outline = Owner.GetOutline();
				Outline.Points[SelectedPoint] += FVector2D(Owner.GetFrame().InverseTransformVector(Translate));
				Owner.Edit(Outline, EPropertyChangeType::Interactive);
			}
			return true;
		}

		virtual void TrackingStopped(FEditorViewportClient*, bool bMoved) override
		{
			if (bMoved && HasPoint())
			{
				GetOwner().Edit(FGridSampleGrassEntityOutline(GetOwner().GetOutline()));
			}
			Transaction.Reset();
		}

		virtual bool HandleInputKey(FEditorViewportClient*, FViewport*, FKey Key, EInputEvent Event) override
		{
			if (Key != EKeys::Delete || Event != IE_Pressed || !HasPoint())
			{
				return false;
			}
			const FGridSampleGrassOutlineOwner Owner = GetOwner();
			if (Owner.GetOutline().Points.Num() > 3)
			{
				const FScopedTransaction DeleteTransaction(NSLOCTEXT("GridSampleGrass", "DeleteOutlinePoint", "Delete Grass Outline Point"));
				FGridSampleGrassEntityOutline Outline = Owner.GetOutline();
				Outline.Points.RemoveAt(SelectedPoint);
				Owner.Edit(Outline);
				SelectedPoint = INDEX_NONE;
			}
			return true;
		}

	private:
		FGridSampleGrassOutlineOwner GetOwner() const { return FGridSampleGrassOutlineOwner(Edited.Get()); }
		bool HasPoint() const
		{
			const FGridSampleGrassOutlineOwner Owner = GetOwner();
			return Owner.IsValid() && Owner.ShowsOutline() && Owner.GetOutline().Points.IsValidIndex(SelectedPoint);
		}
		TWeakObjectPtr<UObject> Edited;
		int32 SelectedPoint = INDEX_NONE;
		TUniquePtr<FScopedTransaction> Transaction;
	};

	class FGridSampleGrassEntityDetails final : public IDetailCustomization
	{
	public:
		explicit FGridSampleGrassEntityDetails(TSharedRef<IDetailCustomization> InPresetDetails) : PresetDetails(MoveTemp(InPresetDetails)) {}

		virtual void CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder) override
		{
			PresetDetails->CustomizeDetails(DetailBuilder);
			AddGrassProperties(*DetailBuilder);
		}

		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
		{
			PresetDetails->CustomizeDetails(DetailBuilder);
			AddGrassProperties(DetailBuilder);
		}

	private:
		enum class EOutlineAction { Create, AddPoint, Clear };

		static void AddGrassProperties(IDetailLayoutBuilder& DetailBuilder)
		{
			TArray<TWeakObjectPtr<UObject>> Objects;
			DetailBuilder.GetObjectsBeingCustomized(Objects);
			bool bHasLocalTuning = false;
			for (const TWeakObjectPtr<UObject>& Object : Objects)
			{
				if (const verse::grid_sample_grass_component* Grass = Cast<verse::grid_sample_grass_component>(Object.Get()))
				{
					// Match the display-name category created by Scene Graph, which also adds hidden properties.
					DetailBuilder.HideCategory(*Grass->GetClass()->GetDisplayNameText().ToString());
					bHasLocalTuning |= !Grass->HasPresetReference();
				}
			}
			IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("Grass"));
			const auto GetStatus = [Objects](bool bShape)
			{
				FText Result;
				bool bFirst = true;
				for (const TWeakObjectPtr<UObject>& Object : Objects)
				{
					if (const verse::grid_sample_grass_component* Grass = Cast<verse::grid_sample_grass_component>(Object.Get()))
					{
						const FText Text = bShape ? Grass->GetShapeSource() : Grass->GetPlacementIssue();
						if (!bFirst && !Result.EqualTo(Text))
						{
							return NSLOCTEXT("GridSampleGrass", "MixedGrassStatus", "Multiple values. Select one grass component to see its status.");
						}
						Result = Text;
						bFirst = false;
					}
				}
				return Result;
			};
			Category.AddCustomRow(NSLOCTEXT("GridSampleGrass", "GrassStatus", "Grass Status"))
			.Visibility(TAttribute<EVisibility>::CreateLambda([GetStatus]() { return GetStatus(false).IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; }))
			.WholeRowContent()[SNew(STextBlock).Text_Lambda([GetStatus]() { return GetStatus(false); }).AutoWrapText(true).Font(IDetailLayoutBuilder::GetDetailFont())];
			Category.AddCustomRow(NSLOCTEXT("GridSampleGrass", "ShapeSource", "Shape Source"))
			.WholeRowContent()[SNew(STextBlock).Text_Lambda([GetStatus]() { return GetStatus(true); }).AutoWrapText(true).Font(IDetailLayoutBuilder::GetDetailFont())];
			const auto ChangeOutline = [Objects](EOutlineAction Action)
			{
				const FScopedTransaction Transaction(NSLOCTEXT("GridSampleGrass", "EditGrassOutline", "Edit Grass Outline"));
				for (const TWeakObjectPtr<UObject>& Object : Objects)
				{
					if (verse::grid_sample_grass_component* Grass = Cast<verse::grid_sample_grass_component>(Object.Get()))
					{
						FGridSampleGrassEntityOutline Outline = Grass->GetOutline();
						if (Action == EOutlineAction::Create && Outline.Points.IsEmpty())
						{
							Outline = Grass->MakeDefaultOutline();
						}
						else if (Action == EOutlineAction::AddPoint && Outline.Points.Num() >= 3)
						{
							int32 Longest = 0;
							for (int32 Index = 1; Index < Outline.Points.Num(); ++Index)
							{
								if (FVector2D::DistSquared(Outline.Points[Index], Outline.Points[(Index + 1) % Outline.Points.Num()]) > FVector2D::DistSquared(Outline.Points[Longest], Outline.Points[(Longest + 1) % Outline.Points.Num()]))
								{
									Longest = Index;
								}
							}
							Outline.Points.Insert((Outline.Points[Longest] + Outline.Points[(Longest + 1) % Outline.Points.Num()]) * 0.5, Longest + 1);
						}
						else if (Action == EOutlineAction::Clear)
						{
							Outline.Points.Reset();
						}
						else
						{
							continue;
						}
						Grass->EditOutline(Outline);
					}
				}
				return FReply::Handled();
			};
			Category.AddCustomRow(NSLOCTEXT("GridSampleGrass", "OutlineActions", "Outline"))
			.WholeRowContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(NSLOCTEXT("GridSampleGrass", "CreateOutline", "Create Outline")).OnClicked_Lambda([ChangeOutline]() { return ChangeOutline(EOutlineAction::Create); })]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)[SNew(SButton).Text(NSLOCTEXT("GridSampleGrass", "AddOutlinePoint", "Add Point")).ToolTipText(NSLOCTEXT("GridSampleGrass", "AddOutlinePointTip", "Split the longest edge, then drag the new point into place.")).OnClicked_Lambda([ChangeOutline]() { return ChangeOutline(EOutlineAction::AddPoint); })]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(NSLOCTEXT("GridSampleGrass", "ClearOutline", "Clear Outline")).OnClicked_Lambda([ChangeOutline]() { return ChangeOutline(EOutlineAction::Clear); })]
			];
			for (const TCHAR* Name : { TEXT("_Enabled"), TEXT("_Outline"), TEXT("_UseOwnerBounds"), TEXT("_HalfWidthCm"), TEXT("_HalfDepthCm"), TEXT("_UseLandscapeHeight"), TEXT("_HideBelowField"), TEXT("_HideBelowFieldOffsetCm"), TEXT("_Tuning") })
			{
				if (FCString::Strcmp(Name, TEXT("_Tuning")) == 0 && !bHasLocalTuning)
				{
					continue;
				}
				TSharedRef<IPropertyHandle> Property = DetailBuilder.GetProperty(Verse::Names::VersePropToUEFName(Name), verse::grid_sample_grass_component::StaticClass());
				if (Property->IsValidHandle())
				{
					IDetailPropertyRow& Row = Category.AddProperty(Property);
					const bool bOwnerBounds = FCString::Strcmp(Name, TEXT("_UseOwnerBounds")) == 0;
					const bool bDimensions = FCString::Strcmp(Name, TEXT("_HalfWidthCm")) == 0 || FCString::Strcmp(Name, TEXT("_HalfDepthCm")) == 0;
					// Grey the offset out while the hide is off, like the actor's edit condition.
					const bool bHideOffset = FCString::Strcmp(Name, TEXT("_HideBelowFieldOffsetCm")) == 0;
					if (bOwnerBounds || bDimensions || bHideOffset)
					{
						Row.IsEnabled(TAttribute<bool>::CreateLambda([Objects, bOwnerBounds, bHideOffset]()
						{
							for (const TWeakObjectPtr<UObject>& Object : Objects)
							{
								if (const verse::grid_sample_grass_component* Grass = Cast<verse::grid_sample_grass_component>(Object.Get()))
								{
									if (bOwnerBounds ? !Grass->GetOutline().Points.IsEmpty() : bHideOffset ? !Grass->IsHideBelowFieldEnabled() : !Grass->UsesManualDimensions())
									{
										return false;
									}
								}
							}
							return true;
						}));
					}
				}
			}
		}

		TSharedRef<IDetailCustomization> PresetDetails;
	};

	/** Lists the exclusion settings that apply to the chosen shape, with the outline buttons. */
	class FGridSampleGrassExclusionDetails : public IDetailCustomization
	{
	public:
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
		{
			TArray<TWeakObjectPtr<UObject>> Objects;
			DetailBuilder.GetObjectsBeingCustomized(Objects);
			const auto ResetOutline = [Objects]()
			{
				const FScopedTransaction Transaction(NSLOCTEXT("GridSampleGrass", "EditExclusionOutline", "Edit Grass Exclusion Outline"));
				for (const TWeakObjectPtr<UObject>& Object : Objects)
				{
					// Exclusions that follow their meshes keep any outline they have stored.
					if (verse::grid_sample_grass_exclusion_component* Exclusion = Cast<verse::grid_sample_grass_exclusion_component>(Object.Get()); Exclusion && Exclusion->HasCustomOutlineShape())
					{
						FGridSampleGrassEntityOutline Outline;
						if (Exclusion->MakeMeshOutline(Outline))
						{
							Exclusion->EditOutline(Outline);
						}
					}
				}
				return FReply::Handled();
			};
			const auto GetOutlineVisibility = [Objects]()
			{
				for (const TWeakObjectPtr<UObject>& Object : Objects)
				{
					const verse::grid_sample_grass_exclusion_component* Exclusion = Cast<verse::grid_sample_grass_exclusion_component>(Object.Get());
					if (Exclusion && Exclusion->HasCustomOutlineShape())
					{
						return EVisibility::Visible;
					}
				}
				return EVisibility::Collapsed;
			};
			UClass* ExclusionClass = verse::grid_sample_grass_exclusion_component::StaticClass();
			// Scene Graph lists every property under the component's display name. Replace that list, the deprecated settings are no longer offered.
			DetailBuilder.HideCategory(*ExclusionClass->GetDisplayNameText().ToString());
			IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("Grass Exclusion"));
			const auto AddRow = [&DetailBuilder, &Category, ExclusionClass](const TCHAR* Name) -> IDetailPropertyRow*
			{
				const TSharedRef<IPropertyHandle> Property = DetailBuilder.GetProperty(Verse::Names::VersePropToUEFName(Name), ExclusionClass);
				return Property->IsValidHandle() ? &Category.AddProperty(Property) : nullptr;
			};
			AddRow(TEXT("Enabled"));
			AddRow(TEXT("ShapeSource"));
			Category.AddCustomRow(NSLOCTEXT("GridSampleGrass", "ExclusionOutlineActions", "Outline"))
			.Visibility(TAttribute<EVisibility>::CreateLambda(GetOutlineVisibility))
			.WholeRowContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SButton).Text(NSLOCTEXT("GridSampleGrass", "FitExclusionOutline", "Reset To Mesh Footprint")).ToolTipText(NSLOCTEXT("GridSampleGrass", "FitExclusionOutlineTip", "Replace the points with the mesh footprint, to start editing again from the real shape. Only the largest part is used when the meshes form several. The exclusion has to be enabled.")).OnClicked_Lambda(ResetOutline)]
			];
			if (IDetailPropertyRow* OutlineRow = AddRow(TEXT("_Outline")))
			{
				OutlineRow->Visibility(TAttribute<EVisibility>::CreateLambda(GetOutlineVisibility));
			}
			AddRow(TEXT("EdgeOffsetCm"));
			AddRow(TEXT("OnlyNearGround"));
			for (const TCHAR* GapName : { TEXT("FadeStartGapCm"), TEXT("MaxGroundGapCm") })
			{
				IDetailPropertyRow* GapRow = AddRow(GapName);
				if (!GapRow)
				{
					continue;
				}
				// Greyed out while the near ground test is off, like the actor's edit condition.
				GapRow->IsEnabled(TAttribute<bool>::CreateLambda([Objects]()
				{
					for (const TWeakObjectPtr<UObject>& Object : Objects)
					{
						verse::grid_sample_grass_exclusion_component* Exclusion = Cast<verse::grid_sample_grass_exclusion_component>(Object.Get());
						if (Exclusion && !Exclusion->GetOnlyAffectNearGround(Eaccessor{}))
						{
							return false;
						}
					}
					return true;
				}));
			}
			AddRow(TEXT("UpdateRateSetting"));
		}
	};
}
#endif

class FGridSampleGrassSceneGraphModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if WITH_EDITOR
		FCoreDelegates::GetOnPostEngineInit().AddRaw(this, &FGridSampleGrassSceneGraphModule::RegisterDetails);
#endif
	}

	virtual void ShutdownModule() override
	{
#if WITH_EDITOR
		FCoreDelegates::GetOnPostEngineInit().RemoveAll(this);
		if (CustomizedClass.IsNone())
		{
			return;
		}
		// Only names saved at registration are used here. The Verse classes are already gone at editor shutdown, and asking for one crashes.
		UE::SceneGraphEditorUtil::UnregisterEntityComponentBridgeVisualizer(CustomizedClass);
		UE::SceneGraphEditorUtil::UnregisterEntityComponentBridgeVisualizer(CustomizedExclusionClass);
		if (GUnrealEd)
		{
			GUnrealEd->UnregisterComponentVisualizer(OutlineComponentClass);
		}
		if (FPropertyEditorModule* Properties = FModuleManager::GetModulePtr<FPropertyEditorModule>(TEXT("PropertyEditor")))
		{
			Properties->UnregisterCustomClassLayout(CustomizedClass);
			Properties->UnregisterCustomClassLayout(CustomizedExclusionClass);
		}
#endif
	}

#if WITH_EDITOR
private:
	FName CustomizedClass;
	FName CustomizedExclusionClass;
	FName OutlineComponentClass;

	void RegisterDetails()
	{
		if (!GIsEditor || IsRunningCommandlet() || !GUnrealEd)
		{
			return;
		}
		CustomizedClass = verse::grid_sample_grass_component::StaticClass()->GetFName();
		CustomizedExclusionClass = verse::grid_sample_grass_exclusion_component::StaticClass()->GetFName();
		OutlineComponentClass = UGridSampleGrassOutlineComponent::StaticClass()->GetFName();
		TSharedRef<FGridSampleGrassOutlineVisualizer> Visualizer = MakeShared<FGridSampleGrassOutlineVisualizer>();
		GUnrealEd->RegisterComponentVisualizer(OutlineComponentClass, Visualizer);
		UE::SceneGraphEditorUtil::RegisterEntityComponentBridgeVisualizer(CustomizedClass, Visualizer, [](verse::component* Component) { return CastChecked<verse::grid_sample_grass_component>(Component)->GetOutlinePreview(); });
		UE::SceneGraphEditorUtil::RegisterEntityComponentBridgeVisualizer(CustomizedExclusionClass, Visualizer, [](verse::component* Component) { return CastChecked<verse::grid_sample_grass_exclusion_component>(Component)->GetOutlinePreview(); });
		FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).RegisterCustomClassLayout(CustomizedClass, FOnGetDetailCustomizationInstance::CreateLambda([]()
		{
			return MakeShared<FGridSampleGrassEntityDetails>(GridSampleGrassEditing::MakePresetDetails([](UObject* Object)
			{
				GridSampleGrassEditing::FPresetTarget Target;
				if (verse::grid_sample_grass_component* Grass = Cast<verse::grid_sample_grass_component>(Object))
				{
					Target.Object = Grass;
					Target.PresetProperty = Verse::Names::VersePropToUEFName(TEXT("_Preset"));
					Target.TuningProperty = Verse::Names::VersePropToUEFName(TEXT("_Tuning"));
					Target.AssetName = Grass->GetEntity() ? Grass->GetEntity()->GetName() : Grass->GetName();
					Target.HasPresetReference = [Grass]() { return Grass->HasPresetReference(); };
					Target.GetPreset = [Grass]() { return Grass->GetPresetAsset(); };
					Target.SetPreset = [Grass](UGridSampleGrassPreset* Preset) { Grass->SetPresetAsset(Preset); };
					Target.GetTuning = [Grass]() { return Grass->GetLocalTuning(); };
				}
				return Target;
			}));
		}));
		FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor")).RegisterCustomClassLayout(CustomizedExclusionClass, FOnGetDetailCustomizationInstance::CreateLambda([]() -> TSharedRef<IDetailCustomization> { return MakeShared<FGridSampleGrassExclusionDetails>(); }));
	}
#endif
};

IMPLEMENT_MODULE(FGridSampleGrassSceneGraphModule, GridSampleGrassSceneGraph)
