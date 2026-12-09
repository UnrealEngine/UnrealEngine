// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/NavigationEditorSubsystem.h"
#include "ShowFlags/DebugShowFlags.h"

#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "Components/SplineComponent.h"
#include "Engine/Engine.h"
#include "Engine/EngineTypes.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineGlobals.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/ComponentEditorUtils.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "NavAreas/NavArea.h"
#include "NavigationSystem.h"
#include "NavMesh/NavigationBakingVolume.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "NavSystemConfigOverride.h"
#include "Scripting/NavigationBuildResult.h"
#include "Scripting/WorldPartitionBuildLogCapture.h"
#include "ScopedTransaction.h"
#include "SplineNavModifierComponent.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "VisualLogger/VisualLogger.h"
#include "WorldPartition/IWorldPartitionEditorModule.h"
#include "WorldPartition/WorldPartitionNavigationDataBuilder.h"

#if WITH_RECAST
#include "Detour/DetourNavMesh.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastInternalDebugData.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigationEditorSubsystem)

namespace UE::NavigationEditor::Private
{
	const TCHAR* const PartitionedBuildFromEditorCVarName = TEXT("ai.nav.bNavmeshAllowPartitionedBuildingFromEditor");
	const TCHAR* const NoNavigationSystemError =
		TEXT("World has no navigation system; the world settings' navigation system config or a NavSystemConfigOverride actor create one");
	const TCHAR* const NavigationSystemReplacedError = TEXT("Navigation system was destroyed or replaced before the build completed");
	const TCHAR* const CrowdVisualLoggingCVarName = TEXT("ai.crowd.DebugVisLog");

	/** The crowd Visual Logger switch; null after raising a script error when it is not registered. */
	static IConsoleVariable* FindCrowdVisualLoggingVariableOrRaise()
	{
		IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(CrowdVisualLoggingCVarName);
		if (CVar == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Console variable %s is not registered; it needs the AIModule")
				, CrowdVisualLoggingCVarName));
		}
		return CVar;
	}

	/** USplineNavModifierComponent::AttachedSpline, private in C++; null after raising a script error when the engine no longer has it. */
	static FStructProperty* FindAttachedSplinePropertyOrRaise()
	{
		FStructProperty* Property = CastField<FStructProperty>(
			USplineNavModifierComponent::StaticClass()->FindPropertyByName(TEXT("AttachedSpline")));
		if (Property == nullptr || Property->Struct != FComponentReference::StaticStruct())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("SplineNavModifierComponent has no AttachedSpline component reference"));
			return nullptr;
		}
		return Property;
	}

	static FString JoinAgentNames(const TArray<FNavDataConfig>& Agents)
	{
		TArray<FString> Names;
		for (const FNavDataConfig& Agent : Agents)
		{
			Names.Add(Agent.Name.ToString());
		}
		return Names.IsEmpty() ? FString(TEXT("(none)")) : FString::Join(Names, TEXT(", "));
	}

	static FString DescribeBuildLocks(const uint8 Flags)
	{
		TArray<FString> Names;
		if (Flags & ENavigationBuildLock::InitialLock)
		{
			Names.Add(TEXT("InitialLock"));
		}
		if (Flags & ENavigationBuildLock::Custom)
		{
			Names.Add(TEXT("Custom"));
		}
		if (Flags & ENavigationBuildLock::NoUpdateInPIE)
		{
			Names.Add(TEXT("NoUpdateInPIE"));
		}
		if (Flags & ENavigationBuildLock::AsyncLoadLock)
		{
			Names.Add(TEXT("AsyncLoadLock"));
		}
		const uint8 UnnamedFlags = Flags & ~static_cast<uint8>(ENavigationBuildLock::InitialLock | ENavigationBuildLock::Custom
			| ENavigationBuildLock::NoUpdateInPIE | ENavigationBuildLock::AsyncLoadLock);
		if (UnnamedFlags != 0)
		{
			Names.Add(FString::Printf(TEXT("0x%x"), UnnamedFlags));
		}
		return FString::Join(Names, TEXT(", "));
	}

	/** The build lock flags set on NavSys, read one bit at a time through the public IsNavigationBuildingLocked. */
	static uint8 GetBuildLockFlags(const UNavigationSystemV1& NavSys)
	{
		uint8 Flags = 0;
		for (int32 Bit = 0; Bit < 8; ++Bit)
		{
			const uint8 Flag = static_cast<uint8>(1u << Bit);
			if (NavSys.IsNavigationBuildingLocked(Flag))
			{
				Flags |= Flag;
			}
		}
		return Flags;
	}

	/** Set while BuildNavigation runs the blocking build, so a listener inside it cannot start a nested one. */
	static bool bBuildNavigationRunning = false;

#if WITH_RECAST
	/**
	 * Whether every tile coordinate UnrealBox touches fits NavMesh's int32 tile grid, computed as the navmesh's readiness queries do.
	 * Those queries cast the coordinates unchecked (the radius query check-fails, the segment query clamps and can loop without end),
	 * so a box outside the grid is answered here as not ready. True when the navmesh has no Detour mesh: the queries answer that themselves.
	 */
	static bool IsQueryInsideTileGrid(const ARecastNavMesh& NavMesh, const FBox& UnrealBox)
	{
		const dtNavMesh* DetourMesh = NavMesh.GetRecastMesh();
		if (DetourMesh == nullptr)
		{
			return true;
		}
		const dtNavMeshParams* Params = DetourMesh->getParams();
		const FVector::FReal TileSize = NavMesh.GetTileSizeUU();
		const FBox RcBounds = Unreal2RecastBox(UnrealBox);
		const FVector::FReal MinX = FMath::FloorToDouble((RcBounds.Min.X - Params->orig[0]) / TileSize);
		const FVector::FReal MaxX = FMath::CeilToDouble((RcBounds.Max.X - Params->orig[0]) / TileSize);
		const FVector::FReal MinY = FMath::FloorToDouble((RcBounds.Min.Z - Params->orig[2]) / TileSize);
		const FVector::FReal MaxY = FMath::CeilToDouble((RcBounds.Max.Z - Params->orig[2]) / TileSize);
		// the max stays below MAX_int32 so the queries' inclusive tile loops cannot overflow their counters
		constexpr FVector::FReal MinCoordinate = static_cast<FVector::FReal>(MIN_int32);
		constexpr FVector::FReal MaxCoordinate = static_cast<FVector::FReal>(MAX_int32 - 1);
		return MinX >= MinCoordinate && MaxX <= MaxCoordinate && MinY >= MinCoordinate && MaxY <= MaxCoordinate;
	}

	/**
	 * Appends a record for each link of the tile TileRef names, as the viewport draws it, with its ends and direction from the tile's
	 * Detour connection; appends nothing for a tile the draw skips. False after raising a script error when the tile's drawn links
	 * and its connections are out of step, so the drawn data cannot be paired with the authored data.
	 */
	static bool AppendTileLinks(const ARecastNavMesh& NavMesh, const dtNavMesh& DetourMesh, const FNavTileRef TileRef
		, TArray<FNavMeshLinkInfo>& OutLinks)
	{
		FRecastDebugGeometry Geometry;
		// with forbidden polys unmarked every link goes to OffMeshLinks, one per connection in index order, which the pairing relies on
		Geometry.bMarkForbiddenPolys = false;
		// the return value is the all-tiles form's done flag, false for a single tile
		NavMesh.GetDebugGeometryForTile(Geometry, TileRef);
		if (Geometry.OffMeshLinks.IsEmpty())
		{
			return true;
		}

		const dtMeshTile* Tile = DetourMesh.getTileByRef(static_cast<dtTileRef>(TileRef));
		const int32 NumConnections = Tile != nullptr && Tile->header != nullptr ? Tile->header->offMeshConCount : 0;
		if (Geometry.OffMeshLinks.Num() != NumConnections)
		{
			int32 TileX = INDEX_NONE;
			int32 TileY = INDEX_NONE;
			int32 TileLayer = INDEX_NONE;
			NavMesh.GetNavMeshTileXY(TileRef, TileX, TileY, TileLayer);
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Navmesh tile (%d, %d) reported %d drawn links for %d link connections")
				, TileX, TileY, Geometry.OffMeshLinks.Num(), NumConnections));
			return false;
		}

		for (int32 Index = 0; Index < NumConnections; ++Index)
		{
			const FRecastDebugGeometry::FOffMeshLink& Drawn = Geometry.OffMeshLinks[Index];
			const dtOffMeshConnection& Connection = Tile->offMeshCons[Index];
			FNavMeshLinkInfo& Link = OutLinks.AddDefaulted_GetRef();
			Link.Start = Drawn.Left;
			Link.End = Drawn.Right;
			Link.Left = Recast2UnrealPoint(&Connection.pos[0]);
			Link.Right = Recast2UnrealPoint(&Connection.pos[3]);
			// the navmesh generator stores BothWays as the bidirectional flag and RightToLeft as the reversed flag, never both
			Link.Direction = Connection.getBiDirectional()
				? ENavMeshLinkDirection::BothWays
				: (Connection.getIsReversed() ? ENavMeshLinkDirection::RightToLeft : ENavMeshLinkDirection::LeftToRight);
			// const_cast: the class is only stored for the caller to read
			Link.AreaClass = const_cast<UClass*>(NavMesh.GetAreaClass(Drawn.AreaID));
			Link.bGenerated = Drawn.bIsGenerated;
			Link.bDisabledByGenerator = Drawn.bIsDisabledByGenerator;
			Link.bBothEndsConnected = Drawn.ValidEnds == FRecastDebugGeometry::OMLE_Both;
		}
		return true;
	}
#endif // WITH_RECAST
} // namespace UE::NavigationEditor::Private

UNavigationSystemV1* UNavigationEditorSubsystem::GetNavigationSystemOrRaise(UWorld* World)
{
	if (!IsValid(World))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("World must not be null or destroyed"));
		return nullptr;
	}
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (NavSys == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(UE::NavigationEditor::Private::NoNavigationSystemError);
		return nullptr;
	}
	return NavSys;
}

ARecastNavMesh* UNavigationEditorSubsystem::GetNavMeshForAgentOrRaise(UNavigationSystemV1& NavSys, const FName AgentName, const TCHAR* Purpose)
{
	ANavigationData* NavData = nullptr;
	if (AgentName.IsNone())
	{
		// the data default pathfinding uses, unless unregistering left it stale; then the default agent's registered data
		ANavigationData* MainNavData = NavSys.GetDefaultNavDataInstance();
		NavData = IsValid(MainNavData) && MainNavData->IsRegistered()
			? MainNavData
			: NavSys.GetNavDataForAgentName(NavSys.GetDefaultSupportedAgentConfig().Name);
	}
	else
	{
		const bool bSupported = NavSys.GetSupportedAgents().ContainsByPredicate(
			[AgentName](const FNavDataConfig& Agent) { return Agent.Name == AgentName; });
		if (!bSupported)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Agent '%s' is not supported: %s")
				, *AgentName.ToString(), *UE::NavigationEditor::Private::JoinAgentNames(NavSys.GetSupportedAgents())));
			return nullptr;
		}
		NavData = NavSys.GetNavDataForAgentName(AgentName);
	}

	if (!IsValid(NavData))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No navigation data is registered for agent '%s'; build navigation to create it")
			, AgentName.IsNone() ? TEXT("(default)") : *AgentName.ToString()));
		return nullptr;
	}

#if WITH_RECAST
	ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavData);
	if (NavMesh == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Only navmesh navigation data %s; %s is a %s")
			, Purpose, *NavData->GetName(), *NavData->GetClass()->GetName()));
		return nullptr;
	}
	return NavMesh;
#else
	UKismetSystemLibrary::RaiseScriptError(TEXT("Navmesh support is compiled out"));
	return nullptr;
#endif
}

ARecastNavMesh* UNavigationEditorSubsystem::GetNavMeshForTileQueryOrRaise(UWorld* World, const FBox& QueryBox, const double Radius
	, const FName AgentName, const TCHAR* Purpose, const TCHAR* QueryKind)
{
	UNavigationSystemV1* NavSys = GetNavigationSystemOrRaise(World);
	if (NavSys == nullptr)
	{
		return nullptr;
	}

	if (!FMath::IsFinite(Radius) || !(Radius > 0.0))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Radius must be positive and finite, got %g"), Radius));
		return nullptr;
	}
	if (QueryBox.Min.ContainsNaN() || QueryBox.Max.ContainsNaN() || !QueryBox.IsValid)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Query extents must be finite"));
		return nullptr;
	}

	ARecastNavMesh* NavMesh = GetNavMeshForAgentOrRaise(*NavSys, AgentName, Purpose);
	if (NavMesh == nullptr)
	{
		return nullptr;
	}

#if WITH_RECAST
	const double TileSize = NavMesh->GetTileSizeUU();
	if (!(TileSize > 0.0))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s has no valid tile size"), *NavMesh->GetName()));
		return nullptr;
	}

	// the tile tests walk every tile the box touches; the cap is the one the navmesh puts on its own tile rectangles
	const FVector BoxSize = QueryBox.GetSize();
	const double NumTiles = FMath::CeilToDouble(BoxSize.X / TileSize + 2.0) * FMath::CeilToDouble(BoxSize.Y / TileSize + 2.0);
	if (NumTiles > static_cast<double>(FNavMeshTileGridExtent::MaxAllowedNum))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Query covers %.0f navmesh tiles; a %s query visits at most %d")
			, NumTiles, QueryKind, FNavMeshTileGridExtent::MaxAllowedNum));
		return nullptr;
	}
#endif

	return NavMesh;
}

bool UNavigationEditorSubsystem::IsNavigationDataReadyInRadius(UWorld* World, const FVector& Location, const double Radius, const FName AgentName)
{
	if (Location.ContainsNaN())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Location must be finite"));
		return false;
	}
	const FBox QueryBox = FBox::BuildAABB(Location, FVector(Radius, Radius, 0.0));
#if WITH_RECAST
	if (const ARecastNavMesh* NavMesh = GetNavMeshForTileQueryOrRaise(World, QueryBox, Radius, AgentName, TEXT("tracks tile readiness")
		, TEXT("readiness")))
	{
		return UE::NavigationEditor::Private::IsQueryInsideTileGrid(*NavMesh, QueryBox) && NavMesh->HasCompleteDataInRadius(Location, Radius);
	}
#else
	GetNavMeshForTileQueryOrRaise(World, QueryBox, Radius, AgentName, TEXT("tracks tile readiness"), TEXT("readiness"));
#endif
	return false;
}

bool UNavigationEditorSubsystem::IsNavigationDataReadyAlongSegment(UWorld* World, const FVector& Start, const FVector& End, const double Radius
	, const FName AgentName)
{
	if (Start.ContainsNaN() || End.ContainsNaN())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Start and End must be finite"));
		return false;
	}
	FBox QueryBox(ForceInit);
	QueryBox += Start;
	QueryBox += End;
	QueryBox = QueryBox.ExpandBy(FVector(Radius, Radius, 0.0));
#if WITH_RECAST
	if (const ARecastNavMesh* NavMesh = GetNavMeshForTileQueryOrRaise(World, QueryBox, Radius, AgentName, TEXT("tracks tile readiness")
		, TEXT("readiness")))
	{
		return UE::NavigationEditor::Private::IsQueryInsideTileGrid(*NavMesh, QueryBox) && NavMesh->HasCompleteDataAroundSegment(Start, End, Radius);
	}
#else
	GetNavMeshForTileQueryOrRaise(World, QueryBox, Radius, AgentName, TEXT("tracks tile readiness"), TEXT("readiness"));
#endif
	return false;
}

UAsyncFunctionResultNavigationBuild* UNavigationEditorSubsystem::BuildNavigation(UWorld* World)
{
	using namespace UE::AsyncFunctionResult;
	using namespace UE::NavigationEditor::Private;
	using ResultType = UAsyncFunctionResultNavigationBuild;

	if (!IsValid(World))
	{
		return MakeErrorResult<ResultType>(TEXT("World must not be null or destroyed"));
	}
	if (World->IsBeingCleanedUp() || World->IsCleanedUp())
	{
		return MakeErrorResult<ResultType>(TEXT("World is being torn down"));
	}
	if (bBuildNavigationRunning)
	{
		return MakeErrorResult<ResultType>(TEXT("A navigation build is already in progress"));
	}
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (NavSys == nullptr)
	{
		return MakeErrorResult<ResultType>(NoNavigationSystemError);
	}
	if (UNavigationSystemV1::IsNavigationSystemStatic())
	{
		return MakeErrorResult<ResultType>(TEXT("Navigation system is static; nothing can be rebuilt"));
	}
	// the checks Build() makes before it returns with only a log warning; NoUpdateInEditor only disables automatic updates
	const uint8 BlockingLocks = static_cast<uint8>(GetBuildLockFlags(*NavSys) & ~ENavigationBuildLock::NoUpdateInEditor);
	if (BlockingLocks != 0)
	{
		return MakeErrorResult<ResultType>(FString::Printf(TEXT("Navigation build is locked (%s)"), *DescribeBuildLocks(BlockingLocks)));
	}
	if (!NavSys->IsThereAnywhereToBuildNavigation())
	{
		return MakeErrorResult<ResultType>(TEXT("No NavMeshBoundsVolume with valid bounds and the world is not whole-world navigable"));
	}

	FNavigationBuildReport Report;
	for (TActorIterator<ANavigationBakingVolume> It(World); It; ++It)
	{
		++Report.NumBakingVolumes;
	}
	// UNavigationSystemV1::RebuildAll's predicate for a build that is not a load-time one, from the inputs Build() does not change
	const bool bIsGameWorld = World->IsGameWorld();
	const bool bHasBuildBounds = NavSys->BuildBounds.IsValid != 0;

	const TWeakObjectPtr<UNavigationSystemV1> WeakNavSys = NavSys;
	const double StartTime = FPlatformTime::Seconds();
	{
		TGuardValue<bool> RunningGuard(bBuildNavigationRunning, true);
		NavSys->Build();
	}
	Report.DurationSeconds = FPlatformTime::Seconds() - StartTime;

	// a listener inside the build may have torn the world down or replaced its navigation system
	if (!IsValid(World) || !WeakNavSys.IsValid() || FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) != WeakNavSys.Get())
	{
		return MakeErrorResult<ResultType>(NavigationSystemReplacedError);
	}
	// after the build: Build() spawns and registers missing navigation data first
	for (const ANavigationData* NavData : NavSys->NavDataSet)
	{
		if (NavData == nullptr)
		{
			continue;
		}
		FNavigationDataBuildReport& Entry = Report.NavData.AddDefaulted_GetRef();
		Entry.AgentName = NavData->GetConfig().Name;
		Entry.NavDataName = NavData->GetName();
		Entry.bRebuilt = (!bIsGameWorld || NavData->SupportsRuntimeGeneration()) && !bHasBuildBounds;
#if WITH_RECAST
		if (const ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavData))
		{
			// ARecastNavMesh::CreateGeneratorInstance only ever makes an FRecastNavMeshGenerator
			const FRecastNavMeshGenerator* Generator = static_cast<const FRecastNavMeshGenerator*>(NavMesh->GetGenerator());
			Entry.bRestrictedToActiveTiles = Generator && Generator->IsBuildingRestrictedToActiveTiles();
		}
#endif
	}

	ResultType* Result = NewObject<ResultType>();
	Result->SetValue(MoveTemp(Report));
	return Result;
}

void UNavigationEditorSubsystem::UpdateNavigationBounds(ANavMeshBoundsVolume* Volume)
{
	if (!IsValid(Volume))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Volume must not be null or destroyed"));
		return;
	}
	if (Volume->GetWorld() == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not in a world"), *Volume->GetPathName()));
		return;
	}
	UNavigationSystemV1* NavSys = GetNavigationSystemOrRaise(Volume->GetWorld());
	if (NavSys == nullptr)
	{
		return;
	}
	// OnNavigationBoundsUpdated returns without a word for a static system
	if (UNavigationSystemV1::IsNavigationSystemStatic())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Navigation system is static; its bounds cannot change"));
		return;
	}
	NavSys->OnNavigationBoundsUpdated(Volume);
}

bool UNavigationEditorSubsystem::IsRecreatableEditorWorldOrRaise(UWorld* World)
{
	if (!IsValid(World))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("World must not be null or destroyed"));
		return false;
	}
	// a listener inside the cleanup broadcast would otherwise give the dying world a new navigation system
	if (World->IsBeingCleanedUp() || World->IsCleanedUp())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("World is being torn down"));
		return false;
	}
	if (World->WorldType != EWorldType::Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("Only an editor world's navigation system can be recreated; in PIE change the settings before starting play"));
		return false;
	}
	if (!World->bIsWorldInitialized)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not initialized"), *World->GetPathName()));
		return false;
	}
	if (World->GetWorldSettings(/*bCheckStreamingPersistent*/ false, /*bChecked*/ false) == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s has no world settings"), *World->GetPathName()));
		return false;
	}
	return true;
}

void UNavigationEditorSubsystem::RecreateNavigationSystem(UWorld* World)
{
	if (!IsRecreatableEditorWorldOrRaise(World))
	{
		return;
	}
	const AWorldSettings* WorldSettings = World->GetWorldSettings(/*bCheckStreamingPersistent*/ false, /*bChecked*/ false);
	// what ANavSystemConfigOverride::ApplyChanges does with its own config; the override is stored const and AddNavigationSystemToWorld
	// wants the same object mutable
	UNavigationSystemConfig* Config = const_cast<UNavigationSystemConfig*>(WorldSettings->GetNavigationSystemConfigOverride());
	World->SetNavigationSystem(nullptr);
	FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::EditorMode, Config, /*bInitializeForWorld=*/true);
}

void UNavigationEditorSubsystem::ApplyNavSystemConfigOverride(ANavSystemConfigOverride* Override)
{
	if (!IsValid(Override))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Override must not be null or destroyed"));
		return;
	}
	// NavigationSystemConfig is protected and Instanced; the Details panel outers it to the override, and a script's new_object
	// without an outer puts it in the transient package, which applies now and is not saved with the map
	const FObjectProperty* ConfigProperty = CastFieldChecked<FObjectProperty>(
		ANavSystemConfigOverride::StaticClass()->FindPropertyByName(TEXT("NavigationSystemConfig")));
	const UObject* Config = ConfigProperty->GetObjectPropertyValue_InContainer(Override);
	if (Config != nullptr && !Config->IsIn(Override))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s's NavigationSystemConfig %s must be created with the override as its outer")
			, *Override->GetName(), *Config->GetPathName()));
		return;
	}
	if (!IsRecreatableEditorWorldOrRaise(Override->GetWorld()))
	{
		return;
	}
	// a config assigned with notify_mode NEVER dirtied nothing; with external actors the override is its own package
	Override->MarkPackageDirty();
	Override->ApplyChanges();
}

void UNavigationEditorSubsystem::UpdateSplineNavModifier(USplineNavModifierComponent* Component)
{
	if (!IsValid(Component))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null or destroyed"));
		return;
	}
	if (!Component->IsRegistered() || Component->GetWorld() == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not registered in a world"), *Component->GetPathName()));
		return;
	}
	// UpdateNavigationWithComponentData is a private UFUNCTION; the Details button reaches it the same way
	UFunction* UpdateFunction = Component->FindFunctionChecked(TEXT("UpdateNavigationWithComponentData"));
	Component->ProcessEvent(UpdateFunction, nullptr);
}

void UNavigationEditorSubsystem::SetSplineNavModifierSpline(USplineNavModifierComponent* Component, USplineComponent* Spline)
{
	if (!IsValid(Component))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null or destroyed"));
		return;
	}
	AActor* Owner = Component->GetOwner();
	if (!IsValid(Owner))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s has no valid owning actor"), *Component->GetPathName()));
		return;
	}
	// the Details panel propagates an edit of a class default or archetype to its instances, which this function does not do
	if (Component->IsTemplate() || Owner->IsTemplate())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s is a template; set attached_spline.component_property to the spline's variable name on a Blueprint or class default")
			, *Component->GetPathName()));
		return;
	}
	// a Play In Editor edit is lost with the session; a Blueprint editor preview actor is not saved; an inactive world is not the open level
	const UWorld* World = Owner->GetWorld();
	if (World == nullptr || World->WorldType != EWorldType::Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not in an editor world"), *Component->GetPathName()));
		return;
	}
	FStructProperty* Property = UE::NavigationEditor::Private::FindAttachedSplinePropertyOrRaise();
	if (Property == nullptr)
	{
		return;
	}
	// the Details row is disabled in this state
	if (!Component->CanEditChange(Property))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Nav Modifier Spline of %s is not editable (its actor or its archetype disallows the edit)"), *Component->GetPathName()));
		return;
	}

	FComponentReference Reference;
	if (Spline != nullptr)
	{
		if (!IsValid(Spline))
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Spline must not be destroyed"));
			return;
		}
		if (Spline->GetOwner() != Owner)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not a component of %s; the modifier's spline must be on its own actor")
				, *Spline->GetPathName(), *Owner->GetPathName()));
			return;
		}
		// the component picker's filter, argument for argument
		const bool bAllowUserConstructionScript = false;
		if (!FComponentEditorUtils::CanEditComponentInstance(Spline, Spline, bAllowUserConstructionScript))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s cannot be picked as a Nav Modifier Spline: it is created by a user construction script, is a visualization component"
					", or is a native component no visible property of %s points at")
				, *Spline->GetPathName(), *Owner->GetPathName()));
			return;
		}
		Reference = FComponentEditorUtils::MakeComponentReference(Owner, Spline);
		// the picker writes such a reference without a message, and the modifier then resolves no spline
		if (Reference.GetComponent(Owner) != Spline)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s cannot be named by a component reference on %s (a native component held only in an array or map property)")
				, *Spline->GetPathName(), *Owner->GetPathName()));
			return;
		}
	}

	// the property editor writes and notifies only on a change; a repeat would re-register and record an empty undo step
	if (*Property->ContainerPtrToValuePtr<FComponentReference>(Component) == Reference)
	{
		return;
	}

	const FScopedTransaction Transaction(NSLOCTEXT("NavigationEditorSubsystem", "SetSplineNavModifierSpline", "Set Nav Modifier Spline"));
	// the chain notifications, as the property editor sends them: overridable serialization records the edit only through these
	FEditPropertyChain PropertyChain;
	PropertyChain.AddHead(Property);
	PropertyChain.SetActivePropertyNode(Property);
	PropertyChain.SetActiveMemberPropertyNode(Property);
	// UActorComponent's PreEditChange(FProperty*) override hides the chain overload
	static_cast<UObject*>(Component)->PreEditChange(PropertyChain);
	Property->SetValue_InContainer(Component, &Reference);
	FPropertyChangedEvent ChangedEvent(Property, EPropertyChangeType::ValueSet);
	FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangedEvent);
	// reruns the owner's construction scripts, which can replace Component and Spline: neither is used after this
	Component->PostEditChangeChainProperty(ChainEvent);
}

USplineComponent* UNavigationEditorSubsystem::GetSplineNavModifierSpline(USplineNavModifierComponent* Component)
{
	if (!IsValid(Component))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null or destroyed"));
		return nullptr;
	}
	AActor* Owner = Component->GetOwner();
	if (!IsValid(Owner))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s has no valid owning actor"), *Component->GetPathName()));
		return nullptr;
	}
	const FStructProperty* Property = UE::NavigationEditor::Private::FindAttachedSplinePropertyOrRaise();
	if (Property == nullptr)
	{
		return nullptr;
	}
	// the modifier's own resolution, root component fallback included
	return Cast<USplineComponent>(Property->ContainerPtrToValuePtr<FComponentReference>(Component)->GetComponent(Owner));
}

UNavigationSystemV1* UNavigationEditorSubsystem::GetProjectNavigationSystemDefaultsOrRaise()
{
	const UClass* NavSysClass = GEngine ? GEngine->NavigationSystemClass.Get() : nullptr;
	if (NavSysClass == nullptr || !NavSysClass->IsChildOf<UNavigationSystemV1>())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The project's navigation system class %s is not a NavigationSystemV1")
			, *GetNameSafe(NavSysClass)));
		return nullptr;
	}
	return NavSysClass->GetDefaultObject<UNavigationSystemV1>();
}

bool UNavigationEditorSubsystem::IsNavigationGeneratedOnlyAroundInvokers()
{
	const UNavigationSystemV1* Defaults = GetProjectNavigationSystemDefaultsOrRaise();
	return Defaults && Defaults->IsActiveTilesGenerationEnabled();
}

void UNavigationEditorSubsystem::SetNavigationGeneratedOnlyAroundInvokers(const bool bEnabled)
{
	UNavigationSystemV1* Defaults = GetProjectNavigationSystemDefaultsOrRaise();
	if (Defaults == nullptr)
	{
		return;
	}
	Defaults->SetGenerateNavigationOnlyAroundNavigationInvokers(bEnabled);
}

TArray<FString> UNavigationEditorSubsystem::ExportNavigationData(UWorld* World, const FString& Directory)
{
	TArray<FString> WrittenFiles;
	const UNavigationSystemV1* NavSys = GetNavigationSystemOrRaise(World);
	if (NavSys == nullptr)
	{
		return WrittenFiles;
	}
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST) && ENABLE_VISUAL_LOG
	if (NavSys->GetNavOctree() == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Navigation system has no navigation octree; nothing to export"));
		return WrittenFiles;
	}
	// absolute: the paths are the handle to the output, and a relative one breaks once the script changes directory or hands it to another process
	const FString TargetDirectory = Directory.IsEmpty()
		? FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir())
		: FPaths::ConvertRelativePathToFull(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), Directory);
	// CreateDirectoryTree reports success over an existing file of that name
	if (!IFileManager::Get().MakeDirectory(*TargetDirectory, /*Tree*/ true) || !IFileManager::Get().DirectoryExists(*TargetDirectory))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Directory '%s' cannot be created"), *TargetDirectory));
		return WrittenFiles;
	}
	bool bAllWritten = true;
	bool bFoundGenerator = false;
	for (int32 Index = 0; Index < NavSys->NavDataSet.Num(); ++Index)
	{
		const ANavigationData* NavData = NavSys->NavDataSet[Index];
		if (NavData == nullptr)
		{
			continue;
		}
		const FNavDataGenerator* Generator = NavData->GetGenerator();
		if (Generator == nullptr)
		{
			// e.g. a Static Recast navmesh in a game world, except one the navigation system spawned there to fill missing navigation data
			UE_LOGF(LogNavigation, Warning, "ExportNavigationData skipped %ls: it has no generator", *NavData->GetName());
			continue;
		}
		bFoundGenerator = true;
		const FString FileNamePrefix = FPaths::Combine(TargetDirectory, FString::Printf(TEXT("%s_NavDataSet%d"), *World->GetName(), Index));
		if (!Generator->ExportNavigationDataToFiles(FileNamePrefix, WrittenFiles))
		{
			bAllWritten = false;
		}
	}
	if (!bFoundGenerator)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No navigation data has a generator; nothing to export"));
	}
	else if (!bAllWritten)
	{
		const FString Written = WrittenFiles.IsEmpty() ? FString(TEXT("(none)")) : FString::Join(WrittenFiles, TEXT(", "));
		WrittenFiles.Reset();
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("A navigation data file could not be written; written: %s"), *Written));
	}
#else
	UKismetSystemLibrary::RaiseScriptError(
		TEXT("Navigation data export is compiled out; it needs ENABLE_VISUAL_LOG and a build that is neither Shipping nor Test"));
#endif
	return WrittenFiles;
}

void UNavigationEditorSubsystem::DumpNavigationDataToVisualLogger(UWorld* World)
{
	if (!IsValid(World))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("World must not be null or destroyed"));
		return;
	}
#if UE_DEBUG_RECORDING_USING_VLOG && ENABLE_VISUAL_LOG
	if (!FVisualLogger::IsRecording())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The Visual Logger is not recording; the dump is written only into a recording"));
		return;
	}
	if (GEngine && GEngine->bDisableAILogging)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("AI logging is disabled (UEngine::bDisableAILogging); the Visual Logger takes no entries"));
		return;
	}
	const UNavigationSystemV1* NavSys = GetNavigationSystemOrRaise(World);
	if (NavSys == nullptr)
	{
		return;
	}
	const ANavigationData* NavData = NavSys->GetDefaultNavDataInstance();
	if (!IsValid(NavData))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("World has no default navigation data; build navigation to create it"));
		return;
	}
	if (NavData->GetGenerator() == nullptr)
	{
		if (NavData->IsA<ARecastNavMesh>())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Navigation data '%s' has no generator in this world: a Static Recast navmesh has none in a game world, except one ")
				TEXT("the navigation system spawned there; use Dynamic runtime generation or dump the editor world"), *NavData->GetName()));
		}
		else
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Navigation data '%s' (%s) has no generator in this world")
				, *NavData->GetName(), *NavData->GetClass()->GetName()));
		}
		return;
	}
	if (NavSys->GetNavOctree() == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Navigation system has no navigation octree; nothing to dump"));
		return;
	}

	// the Visual Logger's record filter is private, so whether it took the dump is read from its broadcast
	bool bDumpTaken = false;
	const FDelegateHandle ProbeHandle = FVisualLogger::NavigationDataDumpDelegate.AddLambda(
		[&bDumpTaken](const UObject*, const FName&, const ELogVerbosity::Type, const FBox&, const UWorld&, FVisualLogEntry&)
		{
			bDumpTaken = true;
		});
	// an invalid box makes the handler use the navigation data's bounds, as the console command does
	FVisualLogger::NavigationDataDump(World, LogNavigation, ELogVerbosity::Log, FBox(ForceInit));
	FVisualLogger::NavigationDataDumpDelegate.Remove(ProbeHandle);
	if (!bDumpTaken)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The Visual Logger did not take the dump: LogNavigation at Log verbosity is not recorded ")
			TEXT("(record filter, block-all or allow-list, recording verbosity cap), or no entry could be created for the world"));
	}
#else
	UKismetSystemLibrary::RaiseScriptError(
		TEXT("Navigation data dump is compiled out; it needs UE_DEBUG_RECORDING_USING_VLOG and ENABLE_VISUAL_LOG"));
#endif // UE_DEBUG_RECORDING_USING_VLOG && ENABLE_VISUAL_LOG
}

void UNavigationEditorSubsystem::SetCrowdVisualLoggingEnabled(const bool bEnabled)
{
	IConsoleVariable* CVar = UE::NavigationEditor::Private::FindCrowdVisualLoggingVariableOrRaise();
	if (CVar == nullptr)
	{
		return;
	}
	// console priority: a SetByCode write is refused, with only a log line, once anyone has typed the variable
	CVar->Set(bEnabled ? 1 : 0, ECVF_SetByConsole);
}

bool UNavigationEditorSubsystem::IsCrowdVisualLoggingEnabled()
{
	const IConsoleVariable* CVar = UE::NavigationEditor::Private::FindCrowdVisualLoggingVariableOrRaise();
	return CVar && CVar->GetInt() != 0;
}

UGameViewportClient* UNavigationEditorSubsystem::GetGameViewportOrRaise(UWorld* World)
{
	if (!IsValid(World))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("World must not be null or destroyed"));
		return nullptr;
	}
	if (World->WorldType == EWorldType::Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("World is an editor world, which has no game viewport; the EditorAppToolset ")
			TEXT("SetShowFlag tool sets the level editor viewport's Navigation show flag"));
		return nullptr;
	}
	UGameViewportClient* GameViewport = World->GetGameViewport();
	if (GameViewport == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s has no game viewport"), *World->GetPathName()));
	}
	return GameViewport;
}

void UNavigationEditorSubsystem::SetNavigationShownInGame(UWorld* World, const bool bShown)
{
	UGameViewportClient* GameViewport = GetGameViewportOrRaise(World);
	if (GameViewport == nullptr)
	{
		return;
	}
	// what UGameViewportClient::HandleShowCommand does for show Navigation, with the flag set rather than toggled
#if UE_BUILD_SHIPPING
	if (World->GetNetMode() != NM_Standalone || GEngine->GetWorldContextFromWorldChecked(World).PendingNetGame != nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("A Shipping build refuses show flags in a networked game"));
		return;
	}
	GDisallowNetworkTravel = true;
#endif // UE_BUILD_SHIPPING
	GameViewport->EngineShowFlags.AsMutable<FDebugShowFlags>().SetNavigation(bShown);
	GameViewport->VerifyPathRenderingComponents();
}

bool UNavigationEditorSubsystem::IsNavigationShownInGame(UWorld* World)
{
	const UGameViewportClient* GameViewport = GetGameViewportOrRaise(World);
	return GameViewport && GameViewport->EngineShowFlags.As<FDebugShowFlags>().Navigation;
}

void UNavigationEditorSubsystem::DumpNavMeshTileDebugToVisualLogger(ARecastNavMesh* NavMesh, const FIntPoint Tile)
{
	if (!IsValid(NavMesh))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("NavMesh must not be null or destroyed"));
		return;
	}
#if WITH_RECAST && UE_DEBUG_RECORDING_USING_VLOG && ENABLE_VISUAL_LOG && RECAST_INTERNAL_DEBUG_DATA
	if (NavMesh->GetWorld() == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not in a world"), *NavMesh->GetPathName()));
		return;
	}
	const TMap<FIntPoint, FRecastInternalDebugData>* DebugDataMap = NavMesh->GetDebugDataMap();
	const FRecastInternalDebugData* Data = DebugDataMap ? DebugDataMap->Find(Tile) : nullptr;
	if (Data == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s holds no debug data for tile (%d, %d); it is kept for tiles ")
			TEXT("generated since the navmesh was loaded, so rebuild"), *NavMesh->GetName(), Tile.X, Tile.Y));
		return;
	}
	if (!FVisualLogger::IsRecording())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The Visual Logger is not recording; the dump is written only into a recording"));
		return;
	}
	if (GEngine && GEngine->bDisableAILogging)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("AI logging is disabled (UEngine::bDisableAILogging); the Visual Logger takes no entries"));
		return;
	}

	// the vertex, color and index counts the viewport's drawing relies on
	const int32 NumTriangleVertices = Data->TriangleVertices.Num();
	bool bConsistent = Data->TriangleColors.Num() == NumTriangleVertices && Data->TriangleIndices.Num() % 3 == 0
		&& Data->LineColors.Num() == Data->LineVertices.Num() && Data->LineVertices.Num() % 2 == 0
		&& Data->PointColors.Num() == Data->PointVertices.Num() && Data->Labels.Num() == Data->LabelVertices.Num();
	for (const uint32 VertexIndex : Data->TriangleIndices)
	{
		bConsistent &= VertexIndex < static_cast<uint32>(NumTriangleVertices);
	}
	if (!bConsistent)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Debug data of tile (%d, %d) is inconsistent: %d triangle vertices, %d colors, ")
			TEXT("%d indices; %d line vertices, %d colors; %d point vertices, %d colors; %d label positions, %d labels"), Tile.X, Tile.Y
			, NumTriangleVertices, Data->TriangleColors.Num(), Data->TriangleIndices.Num(), Data->LineVertices.Num(), Data->LineColors.Num()
			, Data->PointVertices.Num(), Data->PointColors.Num(), Data->LabelVertices.Num(), Data->Labels.Num()));
		return;
	}

	FVisualLogEntry* Entry = FVisualLogger::GetEntryToWrite(NavMesh, LogNavigation);
	if (Entry == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The Visual Logger did not take the entry: LogNavigation at Log verbosity is not recorded ")
			TEXT("(record filter, block-all or allow-list, recording verbosity cap), or no entry could be created for the navmesh"));
		return;
	}
	const FName Category = LogNavigation.GetCategoryName();
	constexpr ELogVerbosity::Type Verbosity = ELogVerbosity::Log;

	// one mesh per color, a triangle taking its first vertex's color, as the viewport splits it
	struct FColoredMesh
	{
		TArray<FVector> Vertices;
		TArray<int32> Indices;
	};
	TMap<FColor, FColoredMesh> Meshes;
	const int32 NumTriangles = Data->TriangleIndices.Num() / 3;
	for (int32 Index = 0; Index < Data->TriangleIndices.Num(); Index += 3)
	{
		FColoredMesh& Mesh = Meshes.FindOrAdd(Data->TriangleColors[Data->TriangleIndices[Index]]);
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Mesh.Indices.Add(Mesh.Vertices.Add(Data->TriangleVertices[Data->TriangleIndices[Index + Corner]]));
		}
	}
	for (const TPair<FColor, FColoredMesh>& Pair : Meshes)
	{
		Entry->AddMesh(Pair.Value.Vertices, Pair.Value.Indices, Category, Verbosity, Pair.Key);
	}

	// a segment element and a point element draw every pair, or every point, they hold; a point element's Thickness is its radius
	const auto AddPerColor = [Entry, &Category](const TArray<FVector>& Vertices, const TArray<FColor>& Colors, const int32 Stride
		, const EVisualLoggerShapeElement Type, const uint16 Thickness)
	{
		TMap<FColor, FVisualLogShapeElement> Elements;
		for (int32 Index = 0; Index + Stride <= Vertices.Num(); Index += Stride)
		{
			FVisualLogShapeElement* Element = Elements.Find(Colors[Index]);
			if (Element == nullptr)
			{
				Element = &Elements.Add(Colors[Index], FVisualLogShapeElement(FString(), Colors[Index], Thickness, Category));
				Element->Type = Type;
				Element->Verbosity = Verbosity;
			}
			for (int32 Offset = 0; Offset < Stride; ++Offset)
			{
				Element->Points.Add(Vertices[Index + Offset]);
			}
		}
		for (const TPair<FColor, FVisualLogShapeElement>& Pair : Elements)
		{
			Entry->AddElement(Pair.Value);
		}
	};
	AddPerColor(Data->LineVertices, Data->LineColors, /*Stride*/ 2, EVisualLoggerShapeElement::Segment, /*Thickness*/ 0);
	AddPerColor(Data->PointVertices, Data->PointColors, /*Stride*/ 1, EVisualLoggerShapeElement::SinglePoint, /*world-space radius*/ 5);

	for (int32 Index = 0; Index < Data->LabelVertices.Num(); ++Index)
	{
		Entry->AddWorldText(Data->LabelVertices[Index], Category, Verbosity, FColor::White, Data->Labels[Index]);
	}

	constexpr double SecondsToMilliseconds = 1000.;
	Entry->AddText(FString::Printf(TEXT("%s tile (%d, %d) generation debug: %d triangles, %d line segments, %d points, %d labels; ")
		TEXT("built in %.3f ms"), *NavMesh->GetName(), Tile.X, Tile.Y, NumTriangles, Data->LineVertices.Num() / 2, Data->PointVertices.Num()
		, Data->LabelVertices.Num(), Data->BuildTime * SecondsToMilliseconds), Category, Verbosity);
#else
	UKismetSystemLibrary::RaiseScriptError(
		TEXT("Navmesh tile debug dump is compiled out; it needs WITH_RECAST, UE_DEBUG_RECORDING_USING_VLOG, ENABLE_VISUAL_LOG ")
		TEXT("and RECAST_INTERNAL_DEBUG_DATA"));
#endif // WITH_RECAST && UE_DEBUG_RECORDING_USING_VLOG && ENABLE_VISUAL_LOG && RECAST_INTERNAL_DEBUG_DATA
}

TArray<FNavMeshLinkInfo> UNavigationEditorSubsystem::GetNavMeshLinks(UWorld* World, const FName AgentName)
{
	UNavigationSystemV1* NavSys = GetNavigationSystemOrRaise(World);
	if (NavSys == nullptr)
	{
		return {};
	}
	const ARecastNavMesh* NavMesh = GetNavMeshForAgentOrRaise(*NavSys, AgentName, TEXT("holds nav links"));
	if (NavMesh == nullptr)
	{
		return {};
	}

	TArray<FNavMeshLinkInfo> Links;
#if WITH_RECAST
	const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
	if (DetourMesh == nullptr)
	{
		return Links;
	}
	TArray<FNavTileRef> TileRefs;
	NavMesh->GetAllNavMeshTiles(TileRefs);
	for (const FNavTileRef TileRef : TileRefs)
	{
		if (!UE::NavigationEditor::Private::AppendTileLinks(*NavMesh, *DetourMesh, TileRef, Links))
		{
			return {};
		}
	}
#endif
	return Links;
}

TArray<FNavMeshLinkInfo> UNavigationEditorSubsystem::GetNavMeshLinksInRadius(UWorld* World, const FVector& Location, const double Radius
	, const FName AgentName)
{
	if (Location.ContainsNaN())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Location must be finite"));
		return {};
	}
	const FBox QueryBox = FBox::BuildAABB(Location, FVector(Radius, Radius, 0.0));
	const ARecastNavMesh* NavMesh = GetNavMeshForTileQueryOrRaise(World, QueryBox, Radius, AgentName, TEXT("holds nav links"), TEXT("nav link"));
	if (NavMesh == nullptr)
	{
		return {};
	}

	TArray<FNavMeshLinkInfo> Links;
#if WITH_RECAST
	const dtNavMesh* DetourMesh = NavMesh->GetRecastMesh();
	if (DetourMesh == nullptr || !UE::NavigationEditor::Private::IsQueryInsideTileGrid(*NavMesh, QueryBox))
	{
		return Links;
	}

	// the tile grid IsQueryInsideTileGrid checked, so every coordinate fits an int32 and the tile count cap bounds the loop
	const dtNavMeshParams* Params = DetourMesh->getParams();
	const FVector::FReal TileSize = NavMesh->GetTileSizeUU();
	const FBox RcBounds = Unreal2RecastBox(QueryBox);
	const int32 MinTileX = static_cast<int32>(FMath::FloorToDouble((RcBounds.Min.X - Params->orig[0]) / TileSize));
	const int32 MaxTileX = static_cast<int32>(FMath::FloorToDouble((RcBounds.Max.X - Params->orig[0]) / TileSize));
	const int32 MinTileY = static_cast<int32>(FMath::FloorToDouble((RcBounds.Min.Z - Params->orig[2]) / TileSize));
	const int32 MaxTileY = static_cast<int32>(FMath::FloorToDouble((RcBounds.Max.Z - Params->orig[2]) / TileSize));

	const double RadiusSquared = Radius * Radius;
	const auto IsInsideDisc = [&Location, RadiusSquared](const FVector& Point)
	{
		return FVector::DistSquared2D(Point, Location) <= RadiusSquared;
	};

	TArray<FNavTileRef> TileRefs;
	TArray<FNavMeshLinkInfo> TileLinks;
	for (int32 TileY = MinTileY; TileY <= MaxTileY; ++TileY)
	{
		for (int32 TileX = MinTileX; TileX <= MaxTileX; ++TileX)
		{
			TileRefs.Reset();
			NavMesh->GetNavMeshTilesAt(TileX, TileY, TileRefs);
			for (const FNavTileRef TileRef : TileRefs)
			{
				TileLinks.Reset();
				if (!UE::NavigationEditor::Private::AppendTileLinks(*NavMesh, *DetourMesh, TileRef, TileLinks))
				{
					return {};
				}
				for (FNavMeshLinkInfo& Link : TileLinks)
				{
					if (IsInsideDisc(Link.Start) || IsInsideDisc(Link.End) || IsInsideDisc(Link.Left) || IsInsideDisc(Link.Right))
					{
						Links.Add(MoveTemp(Link));
					}
				}
			}
		}
	}
#endif
	return Links;
}

void UNavigationEditorSubsystem::BuildWorldPartitionNavigation(UWorld* World)
{
	RunWorldPartitionNavigationBuilder(World, EWorldPartitionNavigationOperation::Build);
}

void UNavigationEditorSubsystem::CleanWorldPartitionNavigation(UWorld* World)
{
	RunWorldPartitionNavigationBuilder(World, EWorldPartitionNavigationOperation::Clean);
}

TArray<FName> UNavigationEditorSubsystem::GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	if (Provider.GetObject() && Provider->IsRestricted())
	{
		// export writes to any directory; the builder saves or deletes the world's packages
		return {
			GET_FUNCTION_NAME_CHECKED(UNavigationEditorSubsystem, ExportNavigationData),
			GET_FUNCTION_NAME_CHECKED(UNavigationEditorSubsystem, BuildWorldPartitionNavigation),
			GET_FUNCTION_NAME_CHECKED(UNavigationEditorSubsystem, CleanWorldPartitionNavigation)
		};
	}
	return {};
}

FString UE::NavigationEditor::MakeWorldPartitionNavigationBuilderArgs(const FString& SourceControlProviderName, const bool bCleanPackages)
{
	// the child initializes rendering, and checks packages out with the provider the user is working in;
	// the provider name is quoted since it can hold a space (Plastic SCM) and the child parses it as one token
	return FString::Printf(TEXT("-AllowCommandletRendering -SCCProvider=\"%s\"%s")
		, *SourceControlProviderName, bCleanPackages ? TEXT(" -CleanPackages") : TEXT(""));
}

void UNavigationEditorSubsystem::RunWorldPartitionNavigationBuilder(UWorld* World, const EWorldPartitionNavigationOperation Operation)
{
	const bool bClean = Operation == EWorldPartitionNavigationOperation::Clean;
	// completes the "can't be %s" and "can be %s" refusals
	const TCHAR* const OperationPastParticiple = bClean ? TEXT("cleaned") : TEXT("built");
	if (!IsValid(World))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("World must not be null or destroyed"));
		return;
	}
	if (World->IsBeingCleanedUp() || World->IsCleanedUp())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("World is being torn down"));
		return;
	}
	if (World->WorldType != EWorldType::Editor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("World '%s' isn't an editor world; only the editor world's navigation can be %s"), *World->GetName(), OperationPastParticiple));
		return;
	}
	if (GEngine == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The editor is being torn down"));
		return;
	}
	const UWorld* OpenWorld = nullptr;
	bool bPlayInEditorRunning = false;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::Editor)
		{
			OpenWorld = Context.World();
		}
		else if (Context.WorldType == EWorldType::PIE)
		{
			bPlayInEditorRunning = true;
		}
	}
	// the builder unloads the open world and reopens the given one, so any other world would replace the open one
	if (World != OpenWorld)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("World '%s' isn't the world open in the editor; only the open world's navigation can be %s"), *World->GetName()
			, OperationPastParticiple));
		return;
	}
	if (!World->IsPartitionedWorld())
	{
		UKismetSystemLibrary::RaiseScriptError(bClean
			? FString::Printf(TEXT("World '%s' is not partitioned; it has no World Partition navigation to clean"), *World->GetName())
			: FString::Printf(TEXT("World '%s' is not partitioned; build_navigation builds its navigation"), *World->GetName()));
		return;
	}
	// the menu runs this build only with the experimental variable on, and the script is gated the same way
	using UE::NavigationEditor::Private::PartitionedBuildFromEditorCVarName;
	const IConsoleVariable* AllowPartitionedBuild = IConsoleManager::Get().FindConsoleVariable(PartitionedBuildFromEditorCVarName);
	if (AllowPartitionedBuild == nullptr || !AllowPartitionedBuild->GetBool())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("World Partition navigation can't be %s from the editor while %s is off; set it to 1 first")
			, OperationPastParticiple, PartitionedBuildFromEditorCVarName));
		return;
	}
	if (bPlayInEditorRunning)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("World Partition navigation can't be %s during Play In Editor")
			, OperationPastParticiple));
		return;
	}

	// the module that runs the builder is reached by name, as the minimap build does
	IWorldPartitionEditorModule* WorldPartitionEditorModule = FModuleManager::GetModulePtr<IWorldPartitionEditorModule>(TEXT("WorldPartitionEditor"));
	if (WorldPartitionEditorModule == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("The World Partition editor isn't loaded; World Partition navigation can't be %s"), OperationPastParticiple));
		return;
	}

	FText Reason;
	IWorldPartitionEditorModule::FRunBuilderParams Params;
	Params.BuilderClass = UWorldPartitionNavigationDataBuilder::StaticClass();
	Params.World = World;
	Params.ExtraArgs = UE::NavigationEditor::MakeWorldPartitionNavigationBuilderArgs(
		ISourceControlModule::Get().GetProvider().GetName().ToString(), bClean);
	Params.OperationDescription = bClean
		? NSLOCTEXT("NavigationEditorSubsystem", "WorldPartitionNavigationCleanProgress", "Cleaning navigation...")
		: NSLOCTEXT("NavigationEditorSubsystem", "WorldPartitionNavigationBuildProgress", "Building navigation...");
	Params.bUnattended = true;
	Params.OutFailureReason = &Reason;
	// a canceled lighting build leaves this flag set and the module's poll loop reads it, which would cancel this build unprompted
	GEngine->SetMapBuildCancelled(false);
	// the module reports a failed child only as "see log"; its dump of the child's error lines is captured for the raise
	UE::NavigationEditor::FScopedWorldPartitionBuildLogCapture LogCapture;
	// @todo RunBuilder returns true for a child process that failed to start, and for a child that could not delete, save, add or submit
	// a package; both become raises when the World Partition editor module reports them in its failure reason
	if (WorldPartitionEditorModule->RunBuilder(Params))
	{
		return;
	}
	UKismetSystemLibrary::RaiseScriptError(LogCapture.Describe(Reason.IsEmpty()
		? FString::Printf(TEXT("The navigation %s didn't complete. See log for details."), bClean ? TEXT("clean") : TEXT("build"))
		: Reason.ToString()));
}
