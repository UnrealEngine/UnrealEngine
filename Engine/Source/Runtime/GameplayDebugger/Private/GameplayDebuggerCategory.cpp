// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GameplayDebuggerCategory.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameplayDebuggerCategoryReplicator.h"
#include "GameplayDebuggerConfig.h"
#include "GameplayDebuggerPlayerManager.h"

#if UE_GAMEPLAY_DEBUGGER_SHAPES_VIA_SCENE_PROXY
#include "DebugRenderSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "SceneView.h"

namespace UE::GameplayDebugger::Private
{
class FShapeSceneProxy final : public FDebugRenderSceneProxy
{
public:
	FShapeSceneProxy(const UPrimitiveComponent* InComponent, const TSharedRef<std::atomic<uint64>>& InLastDrawFrame)
		: FDebugRenderSceneProxy(InComponent)
		, LastDrawFrame(InLastDrawFrame)
	{}

	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

	// base FDebugRenderSceneProxy has no relevance, so it would only draw when another category's proxy is relevant
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		const bool bCanShow = IsFresh() && IsShown(View);

		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = Result.bSeparateTranslucency = Result.bNormalTranslucency = bCanShow;
		Result.bDynamicRelevance = true;
		return Result;
	}

	// composite proxy draws every child when any child is relevant, so freshness and per-view visibility are checked here too
	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
	{
		if (!IsFresh())
		{
			return;
		}

		uint32 ShownVisibilityMap = VisibilityMap;
		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
		{
			if (!IsShown(Views[ViewIndex]))
			{
				ShownVisibilityMap &= ~(1u << ViewIndex);
			}
		}

		if (ShownVisibilityMap != 0)
		{
			FDebugRenderSceneProxy::GetDynamicMeshElements(Views, ViewFamily, ShownVisibilityMap, Collector);
		}
	}

private:
	// false once DrawCategory stops running, e.g. after the debug actor is deselected
	bool IsFresh() const
	{
		constexpr uint64 MaxFramesWithoutDraw = 2;
		return GFrameCounterRenderThread <= LastDrawFrame->load(std::memory_order_relaxed) + MaxFramesWithoutDraw;
	}

	TSharedRef<std::atomic<uint64>> LastDrawFrame;
};
}
#endif

FGameplayDebuggerCategory::FGameplayDebuggerCategory() :
	CollectDataInterval(0.0f),
	bShowDataPackReplication(false),
	bShowUpdateTimer(false),
	bShowCategoryName(true),
	bShowOnlyWithDebugActor(true),
	bAllowLocalDataCollection(false),
	bIsLocal(false),
	bHasAuthority(true),
	bIsEnabled(true),
	CategoryId(INDEX_NONE),
	LastCollectDataTime(-MAX_dbl)
{
}

FGameplayDebuggerCategory::~FGameplayDebuggerCategory()
{
}

void FGameplayDebuggerCategory::CollectData(APlayerController* OwnerPC, AActor* DebugActor)
{
	// empty in base class
}

void FGameplayDebuggerCategory::DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext)
{
	// empty in base class
}

FDebugRenderSceneProxy* FGameplayDebuggerCategory::CreateDebugSceneProxy(const UPrimitiveComponent* InComponent, FDebugDrawDelegateHelper*& OutDelegateHelper)
{
	OutDelegateHelper = nullptr;

#if UE_GAMEPLAY_DEBUGGER_SHAPES_VIA_SCENE_PROXY
	using namespace UE::GameplayDebugger::Private;
	if (SceneProxyShapes.Num() == 0)
	{
		return nullptr;
	}

	// DrawDebug* are no-ops in this build, render shapes through the scene proxy instead
	FShapeSceneProxy* DebugSceneProxy = new FShapeSceneProxy(InComponent, LastDrawFrame);
	for (const FGameplayDebuggerShape& Shape : SceneProxyShapes)
	{
		Shape.AddToSceneProxy(*DebugSceneProxy);
	}

	return DebugSceneProxy;
#else
	return nullptr;
#endif
}

void FGameplayDebuggerCategory::OnDataPackReplicated(int32 DataPackId)
{
	// empty in base class
}

void FGameplayDebuggerCategory::AddTextLine(const FString& TextLine)
{
	if (bHasAuthority || bAllowLocalDataCollection)
	{
		ReplicatedLines.Add(TextLine);
	}
}

void FGameplayDebuggerCategory::AddShape(const FGameplayDebuggerShape& Shape)
{
	if (bHasAuthority || bAllowLocalDataCollection)
	{
		ReplicatedShapes.Add(Shape);
	}
}

void FGameplayDebuggerCategory::DrawCategory(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext)
{
	// note that we prefer OwnerPC's world here since if it's given then that's the end user of the data
	UWorld* World = CanvasContext.GetWorld();

	if (!ensure(World))
	{
		return;
	}

#if UE_GAMEPLAY_DEBUGGER_SHAPES_VIA_SCENE_PROXY
	// keeps the scene proxy visible and in sync, replicator only refreshes it on category state changes
	LastDrawFrame->store(GFrameCounter, std::memory_order_relaxed);
	if (ReplicatedShapes != SceneProxyShapes)
	{
		SceneProxyShapes = ReplicatedShapes;
		MarkRenderStateDirty();
	}
#endif

	FString CategoryPrefix;
	if (!bShowCategoryName)
	{
		CategoryPrefix = FString::Printf(TEXT("{green}[%s]{white}  "), *CategoryName.ToString());
	}

	if (bShowUpdateTimer && bHasAuthority)
	{
		const double GameTime = World->GetTimeSeconds();
		CanvasContext.Printf(TEXT("%sNext update in: {yellow}%.0fs"), *CategoryPrefix, CollectDataInterval - (GameTime - LastCollectDataTime));
	}

	if (bShowDataPackReplication)
	{
		for (int32 Idx = 0; Idx < ReplicatedDataPacks.Num(); Idx++)
		{
			FGameplayDebuggerDataPack& DataPack = ReplicatedDataPacks[Idx];
			if (DataPack.IsInProgress())
			{
				const FString DataPackMessage = (ReplicatedDataPacks.Num() == 1) ?
					FString::Printf(TEXT("%sReplicating: {red}%.0f%% {white}(ver:%d)"), *CategoryPrefix, DataPack.GetProgress() * 100.0f, DataPack.Header.DataVersion) :
					FString::Printf(TEXT("%sReplicating data[%d]: {red}%.0f%% {white}(ver:%d)"), *CategoryPrefix, Idx, DataPack.GetProgress() * 100.0f, DataPack.Header.DataVersion);

				CanvasContext.Print(DataPackMessage);
			}
		}
	}

	for (int32 Idx = 0; Idx < ReplicatedLines.Num(); Idx++)
	{
		CanvasContext.Print(ReplicatedLines[Idx]);
	}

	for (int32 Idx = 0; Idx < ReplicatedShapes.Num(); Idx++)
	{
		ReplicatedShapes[Idx].Draw(World, CanvasContext);
	}

	DrawData(OwnerPC, CanvasContext);
}

bool FGameplayDebuggerCategory::GetViewPoint(const APlayerController* OwnerPC, FVector& OutViewLocation, FVector& OutViewDirection) const
{
	if (const AGameplayDebuggerCategoryReplicator* Replicator = GetReplicator())
	{
		if (Replicator->GetViewPoint(OutViewLocation, OutViewDirection))
		{
			return true;
		}
	}

	if (OwnerPC != nullptr)
	{
		AGameplayDebuggerPlayerManager::GetViewPoint(*OwnerPC, OutViewLocation, OutViewDirection);
		return true;
	}

	return false;
}

bool FGameplayDebuggerCategory::IsLocationInViewCone(const FVector& ViewLocation, const FVector& ViewDirection, const FVector& TargetLocation)
{
	const UGameplayDebuggerUserSettings* Settings = GetDefault<UGameplayDebuggerUserSettings>();
	const FVector DirToEntity = TargetLocation - ViewLocation;
	const FVector::FReal DistanceToEntitySq = DirToEntity.SquaredLength();
	if (DistanceToEntitySq > FMath::Square(Settings->MaxViewDistance))
	{
		return false;
	}

	const FVector::FReal ViewDot = FVector::DotProduct(DirToEntity.GetSafeNormal(), ViewDirection);
	const FVector::FReal MinViewDirDot = FMath::Cos(FMath::DegreesToRadians(Settings->MaxViewAngle));
	if (ViewDot < MinViewDirDot)
	{
		return false;
	}

	return true;
}

void FGameplayDebuggerCategory::MarkDataPackDirty(int32 DataPackId)
{
	if (ReplicatedDataPacks.IsValidIndex(DataPackId))
	{
		ReplicatedDataPacks[DataPackId].bIsDirty = true;
	}
}

void FGameplayDebuggerCategory::MarkRenderStateDirty()
{
	if (bIsLocal)
	{
		AGameplayDebuggerCategoryReplicator* RepOwnerOb = GetReplicator();
		if (RepOwnerOb)
		{
			RepOwnerOb->MarkComponentsRenderStateDirty();
		}
	}
}

FString FGameplayDebuggerCategory::GetSceneProxyViewFlag() const
{
	const bool bIsSimulate = FGameplayDebuggerAddonBase::IsSimulateInEditor();
	return bIsSimulate ? TEXT("DebugAI") : TEXT("Game");
}

void FGameplayDebuggerCategory::ResetReplicatedData()
{
	ReplicatedLines.Reset();
	ReplicatedShapes.Reset();
	// the packs stay registered: dropping them would detach the members SetDataPackReplication bound and desync the pack indices
	for (FGameplayDebuggerDataPack& DataPack : ReplicatedDataPacks)
	{
		DataPack.ResetDelegate.ExecuteIfBound();
	}
}

void FGameplayDebuggerCategory::ReapplyReplicatedDataPacks()
{
	for (int32 DataPackId = 0; DataPackId < ReplicatedDataPacks.Num(); DataPackId++)
	{
		FGameplayDebuggerDataPack& DataPack = ReplicatedDataPacks[DataPackId];
		if (DataPack.Header.DataSize > 0 && !DataPack.IsInProgress() && DataPack.Data.Num() == DataPack.Header.DataSize)
		{
			DataPack.OnReplicated();
			OnDataPackReplicated(DataPackId);
		}
	}
}
