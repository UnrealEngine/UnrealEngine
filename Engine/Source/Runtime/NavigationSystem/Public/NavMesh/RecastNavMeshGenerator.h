// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AI/NavDataGenerator.h"
#include "AI/Navigation/NavigationDirtyArea.h"
#include "AI/Navigation/NavigationInvokerPriority.h"
#include "AI/Navigation/NavigationRelevantData.h"
#include "AI/Navigation/NavigationTypes.h"
#include "AI/NavigationModifier.h"
#include "AI/NavigationSystemBase.h"
#include "Async/AsyncWork.h"
#include "EngineDefines.h"
#include "NavDebugTypes.h"
#include "NavigationOctree.h"
#include "NavMesh/NavMeshTileSignificance.h"
#include "NavMesh/RecastHelpers.h"
#include "NavMesh/RecastNavMesh.h"
#include "Templates/Function.h"
#include "UObject/GCObject.h"

#if WITH_RECAST

#include "Recast/Recast.h"
#include "Detour/DetourNavMesh.h"
#include "Detour/DetourNavLinkBuilderConfig.h"

#if RECAST_INTERNAL_DEBUG_DATA
#include "NavMesh/RecastInternalDebugData.h"
#endif

class FOutputDevice;
class UBodySetup;
#if WITH_EDITOR
namespace UE::Navigation::CoverageDeferredDirtyTest
{
	struct FGeneratorTestAccess;
}
#endif

class ARecastNavMesh;
class FNavigationOctree;
class FNavMeshBuildContext;
#if WITH_EDITOR
namespace UE::Navigation::FailedGenerationTest
{
struct FGeneratorTestAccess;
}
#endif

class FRecastNavMeshGenerator;
struct FTileRasterizationContext;
struct BuildContext;
struct dtTileCacheLayer;
struct FKAggregateGeom;
struct FTileCacheCompressor;
struct FTileCacheAllocator;
struct FTileGenerationContext;
struct dtLinkBuilderData;
struct FNavigationElement;
class dtNavMesh;
class FNavRegenTimeSliceManager;
struct FNavMeshTileDebugOverview;
class UNavigationSystemV1;
enum class ENavigationDebugTileState : uint8;
struct FNavigationInvokerRaw;

#define MAX_VERTS_PER_POLY	6

struct FRecastBuildConfig : public rcConfig
{
	/** controls whether voxel filtering will be applied (via FRecastTileGenerator::ApplyVoxelFilter) */
	uint32 bPerformVoxelFiltering:1;
	/** generate detailed mesh (additional tessellation to match heights of geometry) */
	uint32 bGenerateDetailedMesh:1;
	/** generate BV tree (space partitioning for queries) */
	uint32 bGenerateBVTree:1;
	/** if set, mark areas with insufficient free height instead of cutting them out  */
	uint32 bMarkLowHeightAreas : 1;
	/** Expand the top of the area nav modifier's bounds by one cell height when applying to the navmesh.
		If unset, navmesh on top of surfaces might not be marked by marking bounds flush with top surfaces (since navmesh is generated slightly above collision, depending on cell height). */
	uint32 bUseExtraTopCellWhenMarkingAreas : 1;
	/** if set, only single low height span will be allowed under valid one */
	uint32 bFilterLowSpanSequences : 1;
	/** if set, only low height spans with corresponding area modifier will be stored in tile cache (reduces memory, can't modify without full tile rebuild) */
	uint32 bFilterLowSpanFromTileCache : 1;
	/** if set, navigation links will be automatically generated */
	uint32 bGenerateLinks : 1;
	/** if set, minimize base link pool size, else use previous larger base link pool. */
	uint32 bMinimizeLinkPoolSize : 1;

	/** region partitioning method used by tile cache */
	int32 TileCachePartitionType;
	/** chunk size for ChunkyMonotone partitioning */
	int32 TileCacheChunkSize;

	/** indicates what's the limit of navmesh polygons per tile. This value is calculated from other
	 *	factors - DO NOT SET IT TO ARBITRARY VALUE */
	int32 MaxPolysPerTile;

	/** NavLink building configuration */
	TArray<dtNavLinkBuilderJumpConfig> JumpConfigs;
	
	/** Actual agent height (in uu)*/
	float AgentHeight;
	/** Actual agent climb (in uu)*/
	float AgentMaxClimb;
	/** Actual agent radius (in uu)*/
	float AgentRadius;
	/** Agent index for filtering links */
	int32 AgentIndex;
	/** Resolution level */ 
	ENavigationDataResolution TileResolution;
	/** Average layers per tile */
	float AverageLayersPerTile;
	/** Ledge filtering mode */
	ENavigationLedgeSlopeFilterMode LedgeSlopeFilterMode;
	/** Is the config completely setup */
	bool bIsTileSetupConfigCompleted;
	/** Used when generating links automatically. Distance representing how far generated links can go outside a tile (in uu). */ 
	float LinkSpillDistance;
	
	FRecastBuildConfig()
	{
		Reset();
	}

	void Reset()
	{
		FMemory::Memzero(*this);
		bPerformVoxelFiltering = true;
		bGenerateDetailedMesh = true;
		bGenerateBVTree = true;
		bMarkLowHeightAreas = false;
		bUseExtraTopCellWhenMarkingAreas = true;
		bFilterLowSpanSequences = false;
		bFilterLowSpanFromTileCache = false;
		bGenerateLinks = false;
		bMinimizeLinkPoolSize = true;
		MaxPolysPerTile = -1;
		JumpConfigs.Empty();
		AgentIndex = 0;
		TileResolution = ENavigationDataResolution::Default;
		AverageLayersPerTile = 3;
		LedgeSlopeFilterMode = ENavigationLedgeSlopeFilterMode::Recast;
		bIsTileSetupConfigCompleted = false;
		LinkSpillDistance = 0.f;
	}

	rcReal GetTileSizeUU() const { return tileSize * cs; }

	/** Detects if we are using big cell size values in relation to the walkableClimb and walkableSlopeAngle. */
	bool IsUsingCoarseCellSize() const;
};

struct FRecastVoxelCache
{
	struct FTileInfo
	{
		int32 TileX;
		int32 TileY;
		int32 NumSpans;
		FTileInfo* NextTile;
		rcSpanCache* SpanData;
	};

	int32 NumTiles;

	/** tile info */
	FTileInfo* Tiles;

	FRecastVoxelCache() {}
	FRecastVoxelCache(const uint8* Memory);
};

struct FRecastGeometryCache
{
	struct FHeader
	{
		FNavigationRelevantData::FCollisionDataHeader Validation;
		
		int32 NumVerts;
		int32 NumFaces;
		struct FWalkableSlopeOverride SlopeOverride;

		static uint32 StaticMagicNumber;
	};

	FHeader Header;

	/** recast coords of vertices (size: NumVerts * 3) */
	FVector::FReal* Verts;

	/** vert indices for triangles (size: NumFaces * 3) */
	int32* Indices;

	FRecastGeometryCache() {}
	NAVIGATIONSYSTEM_API FRecastGeometryCache(const uint8* Memory);
};

struct FRecastRawGeometryElement
{
	// Instance geometry
	TArray<FVector::FReal>		GeomCoords;
	TArray<int32>				GeomIndices;

	// Bounds of the geometry
	FBox GeomCoordsBounds;
	
	// Per instance transformations in unreal coords
	// When empty, geometry is in world space
	TArray<FTransform>	PerInstanceTransform;

	rcRasterizationFlags RasterizationFlags;

	// Nav area for collision triangles. If set, replaces RC_WALKABLE_AREA during rasterization.
	TSubclassOf<UNavAreaBase> AreaClass;

	NAVIGATIONSYSTEM_API static rcRasterizationFlags GetRasterizationFlags(const FCompositeNavModifier& InModifier);

	// Extracts AreaClass from nav modifier (UNavCollision creates single area modifier).
	NAVIGATIONSYSTEM_API static TSubclassOf<UNavAreaBase> GetCollisionAreaClass(const FCompositeNavModifier& InModifier);
};

struct FRecastAreaNavModifierElement
{
	TArray<FAreaNavModifier> Areas;
	
	// Per instance transformations in unreal coords
	// When empty, areas are in world space
	TArray<FTransform>	PerInstanceTransform;

	ENavigationDataResolution NavMeshResolution = ENavigationDataResolution::Invalid;
	
	bool bMaskFillCollisionUnderneathForNavmesh = false;
};

struct FRcTileBox
{
	int32 XMin, XMax, YMin, YMax;

	FRcTileBox(const FBox& UnrealBounds, const FVector& RcNavMeshOrigin, const FVector::FReal TileSizeInWorldUnits)
	{
		check(TileSizeInWorldUnits > 0);
		checkf(!RcNavMeshOrigin.ContainsNaN(), TEXT("%hs: RcNavMeshOrigin ContainsNaN"), __FUNCTION__);
		checkf(!UnrealBounds.ContainsNaN(), TEXT("%hs: UnrealBounds ContainsNaN"), __FUNCTION__);
		
		if (!ensureMsgf(UnrealBounds.IsValid, TEXT("%hs: UnrealBounds !IsValid"), __FUNCTION__))
		{
			// This is a bug but we'll handle it as well as we can.

			// Invalid bounds, set to empty range.
			// Max is set to -1, because the range is inclusive, used like: for (int32 y = TileBox.YMin; y <= TileBox.YMax; ++y)
			XMin = 0;
			XMax = -1;
			YMin = 0;
			YMax = -1;
			return;
		}

		// Must not exceed ceil(MaxAsFloat): ARecastNavMesh::HasCompleteDataAroundSegment checks the ceiled range is in the int32 grid,
		// then loops over this box
		auto CalcMaxCoordExclusive = [](const FVector::FReal MaxAsFloat, const int32 MinCoord) -> int32
		{
			FVector::FReal UnusedIntPart;
			// If MaxCoord falls exactly on the boundary of a tile
			if (FMath::Modf(MaxAsFloat, &UnusedIntPart) == 0)
			{
				// Return the lower tile
				return FMath::Max(ClampToInt32(FMath::FloorToInt(MaxAsFloat) - 1), MinCoord);
			}
			// Otherwise use default behaviour
			return ClampToInt32(FMath::FloorToInt(MaxAsFloat));
		};

		const FBox RcAreaBounds = Unreal2RecastBox(UnrealBounds);
		XMin = ClampToInt32(FMath::FloorToInt((RcAreaBounds.Min.X - RcNavMeshOrigin.X) / TileSizeInWorldUnits));
		XMax = CalcMaxCoordExclusive((RcAreaBounds.Max.X - RcNavMeshOrigin.X) / TileSizeInWorldUnits, XMin);
		YMin = ClampToInt32(FMath::FloorToInt((RcAreaBounds.Min.Z - RcNavMeshOrigin.Z) / TileSizeInWorldUnits));
		YMax = CalcMaxCoordExclusive((RcAreaBounds.Max.Z - RcNavMeshOrigin.Z) / TileSizeInWorldUnits, YMin);
	}

	/** Returns the number of tiles along X, 0 for an empty range. A clamped box spans up to 2^32 tiles per axis, more than an int32 holds. */
	int64 GetNumTilesX() const
	{
		return FMath::Max(static_cast<int64>(XMax) - XMin + 1, static_cast<int64>(0));
	}

	/** Returns the number of tiles along Y, with the range of GetNumTilesX. */
	int64 GetNumTilesY() const
	{
		return FMath::Max(static_cast<int64>(YMax) - YMin + 1, static_cast<int64>(0));
	}

	/** Returns true when the box holds more than MaxTiles tiles, for any MaxTiles of 0 or more. It divides because the product of both
	 *  axes overflows int64 for a clamped box. */
	bool HasMoreTilesThan(const int64 MaxTiles) const
	{
		const int64 NumTilesX = GetNumTilesX();
		return NumTilesX > 0 && GetNumTilesY() > MaxTiles / NumTilesX;
	}

	inline bool Contains(const FIntPoint& Point) const
	{
		return Point.X >= XMin && Point.X <= XMax
			&& Point.Y >= YMin && Point.Y <= YMax;
	}

	static inline int32 ClampToInt32(const int64 Value)
	{
#if !NO_LOGGING
		UE_CLOGF(!IntFitsIn<int32>(Value), LogNavigation, Warning,
			"FRcTileBox clamped a NavMesh transform value to fit in int32. Old value: %" INT64_FMT, Value);
#endif // !NO_LOGGING

		return static_cast<int32>(FMath::Clamp(Value, MIN_int32, MAX_int32));
	}
};

/**
 * TIME SLICING 
 * The general idea is that any function that handles time slicing internally will be named XXXXTimeSliced
 * and returns a ETimeSliceWorkResult. These functions also call TestTimeSliceFinished() internally when required,
 * IsTimeSliceFinishedCached() can be called externally after they have finished. Non time sliced functions are 
 * managed externally and the calling function should call TestTimeSliceFinished() when necessary.
 */

/** Return state of calling time sliced functions */
enum class ETimeSliceWorkResult : uint8
{
	Failed,
	Succeeded,
	CallAgainNextTimeSlice, /** time slice is finished this frame but we need to call this functionality again next frame */
};

/** State representing which area of GenerateCompressedLayersTimeSliced() we are processing */
enum class EGenerateCompressedLayersTimeSliced : uint8
{
	Invalid,
	Init,
	CreateHeightField,
	RasterizeTriangles,
	EmptyLayers,
	CreateModifiersHeightField,
	BuildModifiersHeightField,
	VoxelFilter,
	RecastFilter,
	CompactHeightField,
	ErodeWalkable,
	BuildLayers,
	BuildTileCache,
};

enum class ERasterizeGeomRecastTimeSlicedState : uint8 
{
	MarkWalkableTriangles,
	RasterizeTriangles,
};

enum class ERasterizeGeomTimeSlicedState : uint8
{
	RasterizeGeometryTransformCoordsAndFlipIndices,
	RasterizeGeometryTransformCoords UE_DEPRECATED(5.5, "The state doesn't handle indices flipping. Use RasterizeGeometryTransformCoordsAndIndices instead.") = RasterizeGeometryTransformCoordsAndFlipIndices,
	RasterizeGeometryRecast,
};

enum class EGenerateRecastFilterTimeSlicedState : uint8
{
	FilterLowHangingWalkableObstacles,
	FilterLedgeSpans,
	FilterWalkableLowHeightSpans,
};

enum class EDoWorkTimeSlicedState : uint8
{
	Invalid,
	GatherGeometryFromSources,
	GenerateTile,
};

enum class EGenerateTileTimeSlicedState : uint8
{
	Invalid,
	GenerateCompressedLayers,
	GenerateNavigationData,
};

enum class EGenerateNavDataTimeSlicedState : uint8
{
	Invalid,
	Init,
	GenerateLayers,
};

struct FRecastTileTimeSliceSettings
{
	int32 FilterLedgeSpansMaxYProcess = 13;
};

struct FGeneratedNavigationLink : public FNavigationLink
{
	/// User defined flags assigned to the polys of off-mesh connections
	unsigned short generatedLinkPolyFlag = 0;

	/// User defined area ids assigned to the off-mesh connections
	unsigned char generatedLinkArea = 0;
};
typedef TArray<FGeneratedNavigationLink, TInlineAllocator<64>> TInlineGeneratedNavLinkArray;

/** Generated segment link: segment A is the start of the jump along the edge, segment B the landing. Only filled with WITH_NAVMESH_SEGMENT_LINKS. */
struct FGeneratedNavigationSegmentLink : public FNavigationSegmentLink
{
	/// User defined flags assigned to the polys of off-mesh connections
	unsigned short generatedLinkPolyFlag = 0;

	/// User defined area ids assigned to the off-mesh connections
	unsigned char generatedLinkArea = 0;
};
typedef TArray<FGeneratedNavigationSegmentLink, TInlineAllocator<16>> TInlineGeneratedNavSegmentLinkArray;


/**
 * Class handling generation of a single tile, caching data that can speed up subsequent tile generations
 */
class FRecastTileGenerator : public FNoncopyable, public FGCObject
{
	friend FRecastNavMeshGenerator;

public:
	NAVIGATIONSYSTEM_API FRecastTileGenerator(FRecastNavMeshGenerator& ParentGenerator, const FIntPoint& Location, const double PendingTileCreationTime);
	NAVIGATIONSYSTEM_API virtual ~FRecastTileGenerator();
		
	/** Does the work involved with regenerating this tile using time slicing.
	 *  The return value determines the result of the time slicing
	 */
	NAVIGATIONSYSTEM_API ETimeSliceWorkResult DoWorkTimeSliced();
	/** Does the work involved with regenerating this tile */
	NAVIGATIONSYSTEM_API bool DoWork();

	inline int32 GetTileX() const { return TileX; }
	inline int32 GetTileY() const { return TileY; }
	inline const FBox& GetTileBB() const { return TileBB; }
	/** Whether specified layer was updated */
	inline bool IsLayerChanged(int32 LayerIdx) const { return DirtyLayers[LayerIdx]; }
	inline const TBitArray<>& GetDirtyLayersMask() const { return DirtyLayers; }
	/** Whether tile data was fully regenerated */
	inline bool IsFullyRegenerated() const { return bRegenerateCompressedLayers; }
	/**
	 * Whether generation stopped at a size limit that marks the build context: the compact span index, the layer height range or the modifier
	 * heightfield size. Older checks, such as the heightfield size in CreateHeightField, do not count. The previous layers are kept. A rejected
	 * modifier-only update keeps the compressed cache. A rejected full rebuild keeps it only while a live tile has the resolution of this build.
	 * Otherwise it is dropped, and a navmesh that stores empty tile layers marks the coordinate as built with no layers, as after a failed build.
	 */
	inline bool WasRejectedAtSizeLimit() const { return bRejectedAtSizeLimit; }
	/** Whether tile task has anything to build */
	NAVIGATIONSYSTEM_API bool HasDataToBuild() const;

	const TArray<FNavMeshTileData>& GetCompressedLayers() const { return CompressedLayers; }

	static NAVIGATIONSYSTEM_API FBox CalculateTileBounds(int32 X, int32 Y, const FVector& RcNavMeshOrigin, const FBox& TotalNavBounds, FVector::FReal TileSizeInWorldUnits);

protected:
	// to be used solely by FRecastNavMeshGenerator
	TArray<FNavMeshTileData>& GetNavigationData() { return NavigationData; }
	
public:
	NAVIGATIONSYSTEM_API uint32 GetUsedMemCount() const;

	// Memory amount used to construct generator 
	uint32 UsedMemoryOnStartup;

	// FGCObject begin
	NAVIGATIONSYSTEM_API virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	NAVIGATIONSYSTEM_API virtual FString GetReferencerName() const override;
	// FGCObject end

#if RECAST_INTERNAL_DEBUG_DATA
	const FRecastInternalDebugData& GetDebugData() const { return DebugData; }
	FRecastInternalDebugData& GetMutableDebugData() { return DebugData; }
#endif
		
	typedef TArray<int32, TInlineAllocator<4096>> TInlineMaskArray;

protected:
	/** Does the actual TimeSliced tile generation. 
	 *	@note always trigger tile generation only via DoWorkTimeSliced(). This is a worker function
	 *  The return value determines the result of the time slicing
	 *	@return Suceeded if new tile navigation data has been generated and is ready to be added to navmesh instance,
	 *	@return Failed if failed or no need to generate (still valid). WasRejectedAtSizeLimit() tells whether the failure keeps the previous tile.
	 *  @return CallAgainNextTimeSlice, time slice is finished this frame but we need to call this function again next frame
	 */
	NAVIGATIONSYSTEM_API ETimeSliceWorkResult GenerateTileTimeSliced();
	/** Does the actual tile generation.
	 *	@note always trigger tile generation only via DoWorkTime(). This is a worker function
	 *  The return value determines the result of the time slicing
	 *	@return true if new tile navigation data has been generated and is ready to be added to navmesh instance,
	 *	@return false if failed or no need to generate (still valid). WasRejectedAtSizeLimit() tells whether the failure keeps the previous tile.
	 */
	NAVIGATIONSYSTEM_API bool GenerateTile();

	NAVIGATIONSYSTEM_API void Setup(const FRecastNavMeshGenerator& ParentGenerator, const TArray<FBox>& DirtyAreas);

	/** Find highest navmesh resolution from Modifiers and use it to update the tile configuration. */
	void SetupTileConfigFromHighestResolution(const FRecastNavMeshGenerator& ParentGenerator);
	
	/** Gather geometry */
	NAVIGATIONSYSTEM_API virtual void GatherGeometry(const FRecastNavMeshGenerator& ParentGenerator, bool bGeometryChanged);
	/** Gather geometry sources to be processed later by the GatherGeometryFromSources */
	NAVIGATIONSYSTEM_API virtual void PrepareGeometrySources(const FRecastNavMeshGenerator& ParentGenerator, bool bGeometryChanged);
	/** Gather geometry from the prefetched sources */
	NAVIGATIONSYSTEM_API void GatherGeometryFromSources();
	/** Gather geometry from the prefetched sources time sliced version */
	NAVIGATIONSYSTEM_API ETimeSliceWorkResult GatherGeometryFromSourcesTimeSliced();
	/** Gather geometry from a specified Navigation Data */
	NAVIGATIONSYSTEM_API void GatherNavigationDataGeometry(const TSharedRef<FNavigationRelevantData, ESPMode::ThreadSafe>& ElementData, UNavigationSystemV1& NavSys, const FNavDataConfig& OwnerNavDataConfig, bool bGeometryChanged);

	/** Start functions used by GenerateCompressedLayersTimeSliced / GenerateCompressedLayers */
	NAVIGATIONSYSTEM_API bool CreateHeightField(FNavMeshBuildContext& BuildContext);
	NAVIGATIONSYSTEM_API ETimeSliceWorkResult RasterizeTrianglesTimeSliced(FNavMeshBuildContext& BuildContext, FTileRasterizationContext& RasterContext);
	NAVIGATIONSYSTEM_API void RasterizeTriangles(FNavMeshBuildContext& BuildContext, FTileRasterizationContext& RasterContext);
	NAVIGATIONSYSTEM_API ETimeSliceWorkResult RasterizeGeometryRecastTimeSliced(FNavMeshBuildContext& BuildContext, const TArray<FVector::FReal>& Coords, const TArray<int32>& Indices, const FBox& CoordsBounds, const rcRasterizationFlags RasterizationFlags, FTileRasterizationContext& RasterContext, TSubclassOf<UNavAreaBase> AreaClass = nullptr);
	NAVIGATIONSYSTEM_API void RasterizeGeometryRecast(FNavMeshBuildContext& BuildContext, const TArray<FVector::FReal>& Coords, const TArray<int32>& Indices, const FBox& CoordsBounds, const rcRasterizationFlags RasterizationFlags, FTileRasterizationContext& RasterContext, TSubclassOf<UNavAreaBase> AreaClass = nullptr);
	NAVIGATIONSYSTEM_API void RasterizeGeometryTransformCoordsAndFlipIndices(const TArray<FVector::FReal>& Coords, const TArray<int32>& Indices, const FBox& CoordsBounds, const FTransform& LocalToWorld);
	NAVIGATIONSYSTEM_API ETimeSliceWorkResult RasterizeGeometryTimeSliced(FNavMeshBuildContext& BuildContext, const TArray<FVector::FReal>& Coords, const TArray<int32>& Indices, const FBox& CoordsBounds, const FTransform& LocalToWorld, const rcRasterizationFlags RasterizationFlags, FTileRasterizationContext& RasterContext, TSubclassOf<UNavAreaBase> AreaClass = nullptr);
	NAVIGATIONSYSTEM_API void RasterizeGeometry(FNavMeshBuildContext& BuildContext, const TArray<FVector::FReal>& Coords, const TArray<int32>& Indices, const FBox& CoordsBounds, const FTransform& LocalToWorld, const rcRasterizationFlags RasterizationFlags, FTileRasterizationContext& RasterContext, TSubclassOf<UNavAreaBase> AreaClass = nullptr);
	NAVIGATIONSYSTEM_API void GenerateRecastFilter(FNavMeshBuildContext& BuildContext);
	NAVIGATIONSYSTEM_API ETimeSliceWorkResult GenerateRecastFilterTimeSliced(FNavMeshBuildContext& BuildContext);
	NAVIGATIONSYSTEM_API bool BuildCompactHeightField(FNavMeshBuildContext& BuildContext);
	NAVIGATIONSYSTEM_API bool RecastErodeWalkable(FNavMeshBuildContext& BuildContext);
	NAVIGATIONSYSTEM_API bool RecastBuildLayers(FNavMeshBuildContext& BuildContext, FTileRasterizationContext& RasterContext);
	NAVIGATIONSYSTEM_API bool RecastBuildTileCache(FNavMeshBuildContext& BuildContext, FTileRasterizationContext& RasterContext);
	/** End functions used by GenerateCompressedLayersTimeSliced / GenerateCompressedLayers */

	/** Builds CompressedLayers array (geometry + modifiers) time sliced*/
	NAVIGATIONSYSTEM_API virtual ETimeSliceWorkResult GenerateCompressedLayersTimeSliced(FNavMeshBuildContext& BuildContext);

	/** Builds CompressedLayers array (geometry + modifiers) */
	NAVIGATIONSYSTEM_API virtual bool GenerateCompressedLayers(FNavMeshBuildContext& BuildContext, const dtLinkBuilderData& InLinkBuilderData);

	/** Builds a navigation data layer */
	NAVIGATIONSYSTEM_API bool GenerateNavigationDataLayer(FNavMeshBuildContext& BuildContext, FTileCacheCompressor& TileCompressor, FTileCacheAllocator& GenNavAllocator, FTileGenerationContext& GenerationContext, const dtLinkBuilderData& InLinkBuilderData, int32 LayerIdx);

	/** Builds NavigationData array (layers + obstacles) time sliced */
	NAVIGATIONSYSTEM_API ETimeSliceWorkResult GenerateNavigationDataTimeSliced(FNavMeshBuildContext& BuildContext, const dtLinkBuilderData& InLinkBuilderData);

	/** Builds NavigationData array (layers + obstacles) */
	NAVIGATIONSYSTEM_API bool GenerateNavigationData(FNavMeshBuildContext& BuildContext, const dtLinkBuilderData& InLinkBuilderData);

	/** Builds navigation links */
	dtStatus BuildTileCacheLinks(FNavMeshBuildContext& BuildContext, struct dtTileCacheAlloc* alloc, const dtTileCacheLayer& layer,
		const struct dtTileCacheContourSet& lcset, const float DefaultSnapHeight, TInlineGeneratedNavLinkArray& OutGeneratedLinks, TInlineGeneratedNavSegmentLinkArray& OutGeneratedSegmentLinks) const;

	/** Copies the dirty layers' generated navlinks from the navmesh, disabled ones included, for a modifier-only update to filter again; also marks layers dirty when a dirty area touches their navlinks. Layers without a navmesh tile are left out. Game thread only. */
	void UpdateDirtyLayersAndGatherNavLinks(const FRecastNavMeshGenerator& ParentGenerator, const TArray<FBox>& DirtyAreas);

	/** Modifier-only updates: adds the layer's existing navlinks gathered by UpdateDirtyLayersAndGatherNavLinks, then enables or disables them by the current modifiers. @return false if the modifiers heightfield could not be created */
	bool ReuseExistingNavLinks(FNavMeshBuildContext& BuildContext, const int32 LayerIndex, TInlineGeneratedNavLinkArray& OutGeneratedLinks);

	/** Disables the navlinks whose jump trajectory (dtNavLinkBuilder::isLinkTrajectoryBlocked) collides with the modifiers heightfield, enables the others, and removes the ones without an enabled jump config. */
	void SetNavLinksEnabledByModifiers(TInlineGeneratedNavLinkArray& InOutGeneratedLinks) const;

	/** Reconstructs minimal SolidHF and CompactHF from a decompressed tile cache layer.
	 *  Used by the modifier-only update path (e.g. DynamicModifiersOnly) to provide
	 *  the heightfield data required for nav link probe sampling without a full geometry rebuild.
	 *  Allocations use rcAlloc and must be released via FreeFakeHeightfields().
	 *  @return true if both heightfields were successfully built.
	 *  If it returns false, calling FreeFakeHeightfields is unnecessary. */
	bool BuildFakeHeightfields(FNavMeshBuildContext& BuildContext, const struct dtTileCacheLayer& Layer);

	/** Frees SolidHF and CompactHF previously built by BuildFakeHeightfields.
	 *  Nulls both pointers after freeing. */
	void FreeFakeHeightfields();
	
	NAVIGATIONSYSTEM_API virtual void ApplyVoxelFilter(struct rcHeightfield* SolidHF, FVector::FReal WalkableRadius);

	/** Compute rasterization mask */
	NAVIGATIONSYSTEM_API void InitRasterizationMaskArray(const rcHeightfield* InSolidHF, TInlineMaskArray& OutRasterizationMasks);
	NAVIGATIONSYSTEM_API void ComputeRasterizationMasks(FNavMeshBuildContext& BuildContext, FTileRasterizationContext& RasterContext);
	NAVIGATIONSYSTEM_API void MarkRasterizationMask(rcContext* /*BuildContext*/, rcHeightfield* InSolidHF,
		const FAreaNavModifier& Modifier, const FTransform& LocalToWorld, const int32 Mask, TInlineMaskArray& OutMaskArray);

	/** apply areas from DynamicAreas to layer */
	NAVIGATIONSYSTEM_API void MarkDynamicAreas(FNavMeshBuildContext& BuildContext, dtTileCacheLayer& Layer);
	NAVIGATIONSYSTEM_API void MarkDynamicArea(FNavMeshBuildContext& BuildContext, const FAreaNavModifier& Modifier, const FTransform& LocalToWorld, dtTileCacheLayer& Layer);
	NAVIGATIONSYSTEM_API void MarkDynamicArea(FNavMeshBuildContext& BuildContext, const FAreaNavModifier& Modifier, const FTransform& LocalToWorld, dtTileCacheLayer& Layer, const int32 AreaId, const int32* ReplaceAreaIdPtr);

	NAVIGATIONSYSTEM_API void AppendModifier(const FCompositeNavModifier& Modifier, const FNavDataPerInstanceTransformDelegate& InTransformsDelegate);
#if WITH_NAVMESH_SEGMENT_LINKS
	/** Warns about the segment links stored by this tile that span more than 2x2 tiles, Detour only connects them to the tiles of their 2x2 block. */
	void LogSegmentLinksOutsideTileBlock(const FSimpleLinkNavModifier& LinkModifier) const;
	void LogSegmentLinkOutsideTileBlock(const FNavigationSegmentLink& Link, const FTransform& LocalToWorld) const;
#endif // WITH_NAVMESH_SEGMENT_LINKS
	/** Appends specified geometry to tile's geometry */
	NAVIGATIONSYSTEM_API void ValidateAndAppendGeometry(const FNavigationRelevantData& ElementData, const FCompositeNavModifier& InModifier);

	NAVIGATIONSYSTEM_API void AppendGeometry(const FNavigationRelevantData& ElementData, const FCompositeNavModifier& InModifier, const FNavDataPerInstanceTransformDelegate& InTransformsDelegate);
	
	/** prepare voxel cache from collision data */
	NAVIGATIONSYSTEM_API void PrepareVoxelCache(const TNavStatArray<uint8>& RawCollisionCache, const FBox& RecastBounds, const FCompositeNavModifier& InModifier, TNavStatArray<rcSpanCache>& SpanData);
	NAVIGATIONSYSTEM_API bool HasVoxelCache(const TNavStatArray<uint8>& RawVoxelCache, rcSpanCache*& CachedVoxels, int32& NumCachedVoxels) const;
	NAVIGATIONSYSTEM_API void AddVoxelCache(TNavStatArray<uint8>& RawVoxelCache, const rcSpanCache* CachedVoxels, const int32 NumCachedVoxels) const;

	NAVIGATIONSYSTEM_API void DumpAsyncData();
	NAVIGATIONSYSTEM_API void DumpSyncData();

#if RECAST_INTERNAL_DEBUG_DATA
	NAVIGATIONSYSTEM_API bool IsTileDebugActive() const;
	NAVIGATIONSYSTEM_API bool IsTileDebugAllowingGeneration() const;
#endif

	/** Deprecated functions */
	UE_DEPRECATED(5.8, "Please use the overload with the added BuildContext.")
	NAVIGATIONSYSTEM_API void MarkDynamicAreas(dtTileCacheLayer& Layer);
	UE_DEPRECATED(5.8, "Please use the overload with the added BuildContext.")
	NAVIGATIONSYSTEM_API void MarkDynamicArea(const FAreaNavModifier& Modifier, const FTransform& LocalToWorld, dtTileCacheLayer& Layer);
	UE_DEPRECATED(5.8, "Please use the overload with the added BuildContext.")
	NAVIGATIONSYSTEM_API void MarkDynamicArea(const FAreaNavModifier& Modifier, const FTransform& LocalToWorld, dtTileCacheLayer& Layer, const int32 AreaId, const int32* ReplaceAreaIdPtr);


protected:
	uint32 bRegenerateCompressedLayers : 1;
	uint32 bFullyEncapsulatedByInclusionBounds : 1;
	uint32 bUpdateGeometry : 1;
	uint32 bHasLowAreaModifiers : 1;
	uint32 bHasGeometryToRasterizeAsFilledConvexVolume : 1; 
	/** Set when a build step rejects the tile because its data exceeds a Recast size limit. Other failures replace the previous layers. */
	bool bRejectedAtSizeLimit = false;

	/** Start time slicing variables */
	ERasterizeGeomRecastTimeSlicedState RasterizeGeomRecastState;
	ERasterizeGeomTimeSlicedState RasterizeGeomState;
	EGenerateRecastFilterTimeSlicedState GenerateRecastFilterState;
	int32 GenRecastFilterLedgeSpansYStart;
	EDoWorkTimeSlicedState DoWorkTimeSlicedState;
	EGenerateTileTimeSlicedState GenerateTileTimeSlicedState;

	EGenerateNavDataTimeSlicedState GenerateNavDataTimeSlicedState;
	int32 GenNavDataLayerTimeSlicedIdx;
	EGenerateCompressedLayersTimeSliced GenCompressedLayersTimeSlicedState;
	int32 RasterizeTrianglesTimeSlicedRawGeomIdx;
	int32 RasterizeTrianglesTimeSlicedInstTransformIdx;
	TNavStatArray<uint8> RasterizeGeomRecastTriAreas;
	/**
	 * Holds the vertex indices of the triangles in RasterizeGeomRecastTriAreas: the triangles of the element that can reach SolidHF, or every
	 * triangle when the collision geometry debug draw needs all of their areas.
	 */
	TNavStatArray<int32> RasterizeGeomRecastTris;
	const FNavRegenTimeSliceManager* TimeSliceManager;

	TUniquePtr<struct FTileCacheAllocator> GenNavDataTimeSlicedAllocator;
	TUniquePtr<struct FTileGenerationContext> GenNavDataTimeSlicedGenerationContext;
	TUniquePtr<struct FTileRasterizationContext> GenCompressedlayersTimeSlicedRasterContext;

	FRecastTileTimeSliceSettings TileTimeSliceSettings;
	/** End time slicing variables */

	int32 TileX;
	int32 TileY;
	uint32 Version;

	/** Time when the tile was requested */
	double TileCreationTime = 0.;
	
	/** Tile's bounding box, Unreal coords */
	FBox TileBB;

	/** Tile's bounding box expanded by Agent's radius horizontally, Unreal coords */
	FBox TileBBExpandedForAgent;
	
	/** Layers dirty flags */
	TBitArray<> DirtyLayers;
	
	/** Parameters defining navmesh tiles */
	FRecastBuildConfig TileConfig;

	/** Bounding geometry definition. */
	TNavStatArray<FBox> InclusionBounds;

	/** Additional config */
	FRecastNavMeshCachedData AdditionalCachedData;

	// generated tile data
	TArray<FNavMeshTileData> CompressedLayers;
	TArray<FNavMeshTileData> NavigationData;

	/** Result of calling RasterizeGeometry() */
	TArray<FVector::FReal> RasterizeGeometryWorldRecastCoords;
	TArray<int32> RasterizeGeometryFlippedIndices;
	FBox RasterizeGeometryWorldRecastCoordsBounds;
	uint8 bRasterizeGeometryUseFlippedIndices : 1;

	// tile's geometry: without voxel cache
	TArray<FRecastRawGeometryElement> RawGeometry;
	// areas used for creating navigation data: obstacles
	TArray<FRecastAreaNavModifierElement> Modifiers;
	// navigation links
	TArray<FSimpleLinkNavModifier> OffmeshLinks;

	TWeakPtr<FNavDataGenerator, ESPMode::ThreadSafe> ParentGeneratorWeakPtr;

	TNavStatArray<TSharedRef<FNavigationRelevantData, ESPMode::ThreadSafe> > NavigationRelevantData;
	TWeakObjectPtr<UNavigationSystemV1> NavSystem; 
	FNavDataConfig NavDataConfig;

	rcHeightfield* SolidHF;

	// When generating navlinks, a heightfield representing the modifiers is necessary to check the collisions against them.
	rcHeightfield* ModifiersHF;

	rcCompactHeightfield* CompactHF;
	rcSpan* FakeSpanStorage;  ///< Flat span array owned by BuildFakeHeightfields; freed by FreeFakeHeightfields()

	/** Existing generated navlinks of each dirty layer before a modifier-only update, indexed by layer. */
	TArray<TArray<FGeneratedNavigationLink>> ExistingNavLinks;

	/** Layers whose navlinks were read from their navmesh tile, indexed by layer; the others build their navlinks from fake heightfields. */
	TBitArray<> LayersWithExistingNavLinks;

	/** Whether navlinks are built from geometry only and disabled where modifiers block them, read on the game thread. */
	bool bKeepNavLinksBlockedByModifiers = false;

	FRecastNavMeshTileGenerationDebug TileDebugSettings;

#if RECAST_INTERNAL_DEBUG_DATA
	FRecastInternalDebugData DebugData;
#endif

private:
	/**
	 * Fills RasterizeGeomRecastTris with the triangles of the element that can add a span to SolidHF, in their order, and
	 * RasterizeGeomRecastTriAreas with their areas: walkable by slope, then AreaClass applied. The other triangles add no span.
	 */
	void MarkWalkableTrianglesToRasterize(FNavMeshBuildContext& BuildContext, TConstArrayView<FVector::FReal> Coords, TConstArrayView<int32> Indices
		, TSubclassOf<UNavAreaBase> AreaClass);

	/** Replaces the walkable area of the triangles in RasterizeGeomRecastTriAreas with the area id of AreaClass, when it has one. */
	void ApplyAreaClassToTriangles(TSubclassOf<UNavAreaBase> AreaClass);

	bool IsModifiersHeightFieldNeeded() const;
	bool CreateModifiersHeightField(FNavMeshBuildContext& BuildContext);
	void BuildModifiersHeightFieldFromModifierAreas(FNavMeshBuildContext& BuildContext);
	void AddModifierAreaToModifiersHeightField(FNavMeshBuildContext& BuildContext, const FAreaNavModifier& ModifierArea, const FTransform& LocalToWorld);
	void AddBoxToModifiersHeightField(const FAreaNavModifier& ModifierArea, const FTransform& LocalToWorld);
	void AddConvexShapeToModifiersHeightField(const FAreaNavModifier& ModifierArea);
	void AddInstancedConvexShapeToModifiersHeightField(const FAreaNavModifier& ModifierArea, const FTransform& LocalToWorld);
	void AddConvexDataToModifiersHeightField(const FConvexNavAreaData& ConvexData);

	/** Frees the heightfields and the rasterization scratch arrays; a second call does nothing. Call it only when no generation step is running. */
	void ReleaseGenerationScratchData();

	/** When true, DoWork frees the heightfields and the rasterization scratch arrays once the tile is generated.
	 *  DoWorkTimeSliced does not read the flag: its tiles keep them until the destructor. */
	bool bReleaseGenerationScratchData = false;
};

struct FRecastTileGeneratorWrapper : public FNonAbandonableTask
{
	TSharedRef<FRecastTileGenerator> TileGenerator;

	FRecastTileGeneratorWrapper(TSharedRef<FRecastTileGenerator> InTileGenerator)
		: TileGenerator(InTileGenerator)
	{
	}
	
	void DoWork()
	{
		TileGenerator->DoWork();
	}

	inline TStatId GetStatId() const
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(FRecastTileGenerator, STATGROUP_ThreadPoolAsyncTasks);
	}
};

typedef FAsyncTask<FRecastTileGeneratorWrapper> FRecastTileGeneratorTask;
//typedef FAsyncTask<FRecastTileGenerator> FRecastTileGeneratorTask;

struct FPendingTileElement
{
	/** tile coordinates on a grid in recast space */
	FIntPoint	Coord;
	/** distance to seed, used for sorting pending tiles */
	FVector::FReal SeedDistance;
	/** time at which the element was first added to the queue */
	double		CreationTime;

#if !UE_BUILD_SHIPPING	
	/** Squared distance to invoker source */
	FVector::FReal DebugInvokerDistanceSquared = TNumericLimits<FVector::FReal>::Max();

	/** Priority from navigation invoker */
	ENavigationInvokerPriority DebugInvokerPriority = ENavigationInvokerPriority::Default;
#endif // !UE_BUILD_SHIPPING

	/** Priority used for sorting */
	ENavigationInvokerPriority SortingPriority = ENavigationInvokerPriority::Default;

	/** Whether we need a full rebuild for this tile grid cell */
	bool		bRebuildGeometry;
	/** We need to store dirty area bounds to check which cached layers needs to be regenerated
	 *  In case geometry is changed, cached layers data will be fully regenerated without using dirty areas list
	 */
	TArray<FBox> DirtyAreas;

	FPendingTileElement()
		: Coord(FIntPoint::NoneValue)
		, SeedDistance(TNumericLimits<FVector::FReal>::Max())
		, CreationTime(-1.)
		, bRebuildGeometry(false)
	{
	}

	bool operator == (const FIntPoint& Location) const
	{
		return Coord == Location;
	}

	bool operator == (const FPendingTileElement& Other) const
	{
		return Coord == Other.Coord;
	}

	bool operator < (const FPendingTileElement& Other) const
	{
		return Other.SeedDistance < SeedDistance;
	}

	double GetDurationSinceCreation(const double CurrenTimeSeconds) const
	{
		return (CreationTime > 0.) ? CurrenTimeSeconds - CreationTime : 0.;
	}

	friend uint32 GetTypeHash(const FPendingTileElement& Element)
	{
		return GetTypeHash(Element.Coord);
	}
};

template<typename TTileGeneratorTask>
struct TRunningTileElement
{
	TRunningTileElement()
		: Coord(FIntPoint::NoneValue)
		, bShouldDiscard(false)
		, AsyncTask(nullptr)
	{
	}
	
	TRunningTileElement(FIntPoint InCoord)
		: Coord(InCoord)
		, bShouldDiscard(false)
		, AsyncTask(nullptr)
	{
	}

	bool operator == (const TRunningTileElement& Other) const
	{
		return Coord == Other.Coord;
	}
	
	/** tile coordinates on a grid in recast space */
	FIntPoint					Coord;
	/** whether generated results should be discarded */
	bool						bShouldDiscard; 
	/** Order in which the generator submitted the task; it wraps around, so compare ages relative to the next number. */
	uint32						SubmissionNumber = 0;
	FAsyncTask<TTileGeneratorTask>* AsyncTask;
};

UE_DEPRECATED(5.5, "FRunningTileElement is deprecated. Please use TRunningTileElement<FRecastTileGeneratorWrapper> instead.")
typedef TRunningTileElement<FRecastTileGeneratorWrapper> FRunningTileElement;

struct FTileTimestamp
{
	FNavTileRef NavTileRef;
	double Timestamp;
	
	bool operator == (const FTileTimestamp& Other) const
	{
		return NavTileRef == Other.NavTileRef;
	}
};

enum class EProcessTileTasksSyncTimeSlicedState : uint8
{
	Init,
	DoWork,
	AddGeneratedTiles,
	StoreCompessedTileCacheLayers,
	AppendUpdateTiles,
	Finish,
};

enum class EAddGeneratedTilesTimeSlicedState : uint8
{
	Init,
	AddTiles,
};

/**
 * Class that handles generation of the whole Recast-based navmesh.
 */
class FRecastNavMeshGenerator : public FNavDataGenerator
{
public:
	NAVIGATIONSYSTEM_API FRecastNavMeshGenerator(ARecastNavMesh& InDestNavMesh);
	NAVIGATIONSYSTEM_API virtual ~FRecastNavMeshGenerator();

private:
	/** Reports the reset while the generator's current mesh still exists. */
	void ReportNavMeshReset() const;

	/** Prevent copying. */
	FRecastNavMeshGenerator(FRecastNavMeshGenerator const& NoCopy) { check(0); };
	FRecastNavMeshGenerator& operator=(FRecastNavMeshGenerator const& NoCopy) { check(0); return *this; }

public:
	NAVIGATIONSYSTEM_API virtual bool RebuildAll() override;
	NAVIGATIONSYSTEM_API virtual void EnsureBuildCompletion() override;
	NAVIGATIONSYSTEM_API virtual void CancelBuild() override;
	NAVIGATIONSYSTEM_API virtual void TickAsyncBuild(float DeltaSeconds) override;
	NAVIGATIONSYSTEM_API virtual void OnNavigationBoundsChanged() override;

	/** Asks generator to update navigation affected by DirtyAreas */
	NAVIGATIONSYSTEM_API virtual void RebuildDirtyAreas(const TArray<FNavigationDirtyArea>& DirtyAreas) override;

	/** determines whether this generator is performing navigation building actions at the moment, dirty areas are also checked */
	NAVIGATIONSYSTEM_API virtual bool IsBuildInProgressCheckDirty() const override;

#if !RECAST_ASYNC_REBUILDING
	/** returns true if we are time slicing and the data is valid to use false otherwise*/
	NAVIGATIONSYSTEM_API virtual bool GetTimeSliceData(int32& OutNumRemainingBuildTasks, double& OutCurrentBuildTaskDuration) const override;
#endif

	int32 GetNumRemaningBuildTasksHelper() const { return RunningDirtyTiles.Num() + PendingDirtyTiles.Num() + static_cast<int32>(SyncTimeSlicedData.TileGeneratorSync.IsValid()); }
	NAVIGATIONSYSTEM_API virtual int32 GetNumRemaningBuildTasks() const override;
	NAVIGATIONSYSTEM_API virtual int32 GetNumRunningBuildTasks() const override;

	/** Calls Visitor for each tile queued or being built. Game thread only. */
	NAVIGATIONSYSTEM_API void ForEachQueuedOrRunningTile(TFunctionRef<void(const FIntPoint& Tile, ENavigationDebugTileState State)> Visitor) const;

	/** Checks if a given tile is being build or has just finished building */
	NAVIGATIONSYSTEM_API bool IsTileChanged(const FNavTileRef InTileRef) const;
		
	inline uint32 GetVersion() const { return Version; }

	const ARecastNavMesh* GetOwner() const { return DestNavMesh; }

	/** update area data */
	NAVIGATIONSYSTEM_API void OnAreaAdded(const UClass* AreaClass, int32 AreaID);
	NAVIGATIONSYSTEM_API void OnAreaRemoved(const UClass* AreaClass);
		
	//--- accessors --- //
	inline class UWorld* GetWorld() const { return DestNavMesh->GetWorld(); }

	const FRecastBuildConfig& GetConfig() const { return Config; }

	const FRecastNavMeshTileGenerationDebug& GetTileDebugSettings() const { return DestNavMesh->TileGenerationDebug; } 

	const TNavStatArray<FBox>& GetInclusionBounds() const { return InclusionBounds; }
	
	FVector GetRcNavMeshOrigin() const { return RcNavMeshOrigin; }

	/** checks if any on InclusionBounds encapsulates given box.
	 *	@return index to first item in InclusionBounds that meets expectations */
	NAVIGATIONSYSTEM_API int32 FindInclusionBoundEncapsulatingBox(const FBox& Box) const;

	/** Total navigable area box, sum of all navigation volumes bounding boxes */
	FBox GetTotalBounds() const { return TotalNavBounds; }

	/** The tile rectangle that covers TotalNavBounds at this generator's tile size, the extent the tile state grid takes when progressive
	 *  build is on; empty without valid bounds or a positive tile size. */
	FNavMeshTileGridExtent GetNavBoundsTileExtent() const;

	const FRecastNavMeshCachedData& GetAdditionalCachedData() const { return AdditionalCachedData; }

	NAVIGATIONSYSTEM_API bool HasDirtyTiles() const;
	NAVIGATIONSYSTEM_API bool HasDirtyTiles(const FBox& AreaBounds) const;
	NAVIGATIONSYSTEM_API int32 GetDirtyTilesCount(const FBox& AreaBounds) const;

	NAVIGATIONSYSTEM_API bool GatherGeometryOnGameThread() const;
	NAVIGATIONSYSTEM_API bool IsTimeSliceRegenActive() const;

	NAVIGATIONSYSTEM_API FBox GrowBoundingBox(const FBox& BBox, bool bIncludeAgentHeight) const;
	
	/** Returns if the provided Octree Element should generate geometry on the provided NavDataConfig.
	 *  Can be used to extend the logic to decide what geometry is generated on what Navmesh. */
	NAVIGATIONSYSTEM_API virtual bool ShouldGenerateGeometryForOctreeElement(const FNavigationOctreeElement& Element, const FNavDataConfig& NavDataConfig) const;
	
	/** Whether a tile generator gathers the octree element: ShouldGenerateGeometryForOctreeElement when the navmesh sets
	 *  bUseVirtualGeometryFilteringAndDirtying, otherwise the element's own ShouldUseGeometry. */
	NAVIGATIONSYSTEM_API bool ShouldGatherOctreeElement(const FNavigationOctreeElement& Element, const FNavDataConfig& NavDataConfig) const;

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST) && ENABLE_VISUAL_LOG
	/**
	 * Writes the input geometry and generator settings of this generator's navmesh to <FileNamePrefix>_<time>.obj.
	 * The octree elements are gathered within this generator's navigation bounds with its geometry filter; level static navigable geometry goes in whole.
	 * A generator without valid navigation bounds (no bounds volume serves its agent) writes nothing, logs a warning and returns true.
	 * @return false when the world has no navigation octree or the file could not be written in full
	 */
	NAVIGATIONSYSTEM_API virtual bool ExportNavigationDataToFiles(const FString& FileNamePrefix, TArray<FString>& OutWrittenFiles) const override;

	NAVIGATIONSYSTEM_API virtual void GrabDebugSnapshot(struct FVisualLogEntry* Snapshot, const FBox& BoundingBox, const FName& CategoryName, ELogVerbosity::Type Verbosity) const override;
#endif

#if UE_ENABLE_DEBUG_DRAWING
	/** Converts data encoded in EncodedData.CollisionData to FNavDebugMeshData format */
	static NAVIGATIONSYSTEM_API void GetDebugGeometry(const FNavigationRelevantData& EncodedData, FNavDebugMeshData& DebugMeshData);
#endif  // UE_ENABLE_DEBUG_DRAWING

	const FNavRegenTimeSliceManager* GetTimeSliceManager() const { return SyncTimeSlicedData.TimeSliceManager; }
	
	void SetNextTimeSliceRegenActive(bool bRegenState) { SyncTimeSlicedData.bNextTimeSliceRegenActive = bRegenState; }

	/** Update the config according to the resolution */
	NAVIGATIONSYSTEM_API virtual void SetupTileConfig(const ENavigationDataResolution TileResolution, FRecastBuildConfig& OutConfig) const;

	/** Stores the build priority for a tile coord. 
	 *  Game-thread only; the map is not thread-safe. */
	NAVIGATIONSYSTEM_API void SetTileBuildPriority(const FIntPoint& Coord, float Priority);

	/** Returns the stored build priority for a tile coord, or 0.f if no entry exists. Higher values build first. */
	NAVIGATIONSYSTEM_API float GetTileBuildPriority(const FIntPoint& Coord) const;

	/** Removes any build priority entry for a tile coord. Note: the generator already clears entries automatically when a tile
	 *  is built or removed, so callers usually do not need to call this directly. */
	NAVIGATIONSYSTEM_API void ClearTileBuildPriority(const FIntPoint& Coord);

	/** Empties the entire priority map. */
	NAVIGATIONSYSTEM_API void ClearAllTileBuildPriorities();

	/** Read-only access to the full priority map for diagnostics (debug commands, gameplay debugger, etc.). */
	const TMap<FIntPoint, float>& GetTileBuildPriorityMap() const { return TileBuildPriorityMap; }

	/** The significance field, for the debug draw and for logging. Game-thread only. */
	const FNavMeshTileSignificanceField& GetTileSignificanceField() const { return TileSignificanceField; }

	/** True while TileCoord is in ExistingTileSet. Game-thread only. */
	bool IsTileHeld(const FIntPoint& TileCoord) const { return ExistingTileSet.Contains(TileCoord); }

	/** ORs this generator's bits into Overview.Flags, which must already hold Overview.Window.Num() entries: Active, Held and DeferredDirty
	 *  from the tile sets, Pending and Running from the two build queues and the synchronous tile. Game-thread only. */
	void AddTileDebugOverviewFlags(FNavMeshTileDebugOverview& Overview) const;

	/** Adds a tile to ExistingTileSet and keeps HeldTilesBySignificance counted. No-op unless ShouldPreserveExistingTiles(). Game-thread only. */
	NAVIGATIONSYSTEM_API void RegisterExistingTile(const FIntPoint& TileCoord);

	/** Drops a tile from ExistingTileSet whether or not layers remain at it, and keeps HeldTilesBySignificance counted. Without adaptive
	 *  coverage it also drops the tile's deferred dirty record. With adaptive coverage the record stays, so coverage registers the coord again
	 *  and rebuilds it. No-op unless ShouldPreserveExistingTiles(). Game-thread only. */
	NAVIGATIONSYSTEM_API void UnregisterExistingTile(const FIntPoint& TileCoord);

	/** Keeps NotBuiltTilesBySignificance counted. Call once per tile whose stored state moved between NotBuilt and Built. Game-thread only. */
	NAVIGATIONSYSTEM_API void OnTileBuildStateChanged(const FIntPoint& TileCoord, ENavMeshTileBuildState NewState);

#if !UE_BUILD_SHIPPING
	/** Recounts ExistingTileSet, DeferredDirtyTileSet and the grid's NotBuilt tiles per significance-field cell and logs every cell a counter
	 *  disagrees on. */
	NAVIGATIONSYSTEM_API void ValidateSignificanceTileCounts(FOutputDevice& Out) const;
#endif

protected:
	// Performs initial setup of member variables so that generator is ready to
	// do its thing from this point on. Called just after construction by ARecastNavMesh
	NAVIGATIONSYSTEM_API virtual void Init();

	// Used to configure Config. Override to influence build properties
	NAVIGATIONSYSTEM_API virtual void ConfigureBuildProperties(FRecastBuildConfig& OutConfig);

	// Updates cached list of navigation bounds
	NAVIGATIONSYSTEM_API void UpdateNavigationBounds();

	// Rebuilds DestNavMesh's TileGridExtent from TotalNavBounds
	NAVIGATIONSYSTEM_API void UpdateNavMeshTileStateGridExtent();

	/** Background coverage drain: first releases held tiles until CoveragePoolHeadroomInSlots slots are free, then injects up to
	 *  MaxCoverageTilesPerTick builds, most significant first. At the headroom line it injects at most as many NotBuilt tiles as fit in the
	 *  free slots after the builds in flight, at AverageLayersPerTile slots per build. The builds are geometry rebuilds of held tiles in
	 *  DeferredDirtyTileSet and NotBuilt tiles, which share MaxCoverageTilesPerTick: each takes half and the odd build alternates between
	 *  ticks, and a share one side cannot use goes to the other. A rebuild replaces layers already in the pool, so its share does not wait for
	 *  free slots and it needs no comparison; only the NotBuilt walk is capped by the free slots, and a NotBuilt tile at the line must beat
	 *  the held tile the next release would take by CoverageSignificanceMargin. A NotBuilt tile with no octree data is marked Built
	 *  without a build, as an empty build lands; that costs a peek, but no build or comparison. The refs of the held tiles it
	 *  released join OutUpdatedTileRefs. Returns how the tick ended, which TickAsyncBuild stores in LastCoverageTickResult. Game-thread only. */
	NAVIGATIONSYSTEM_API ENavMeshCoverageTickResult RunCoverageScan(TArray<FNavTileRef>& OutUpdatedTileRefs);

	/** Clears every coverage run state (flags, log gates, tick counters, release stats, the three counters) and drops the significance
	 *  field. Called when the grid extent changes; a fresh generator gets the same state from the constructor. */
	NAVIGATIONSYSTEM_API void ResetCoverageScanState();

	/** Experimental: recomputes the significance field from the current anchors and sorts the three counters under it, or drops the
	 *  field and the counters once IsTileSignificanceAllowed is false. Throttled to GetActiveTilesUpdateInterval. Game-thread only. */
	NAVIGATIONSYSTEM_API void RefreshTileSignificance();

	/** True when significance may run: the cvar is on, progressive build and invoker mode are on, this is a game world whose navmesh
	 *  rebuilds geometry at runtime (Dynamic), and the grid extent is non-empty. */
	NAVIGATIONSYSTEM_API bool IsTileSignificanceAllowed() const;

	/** Collects one anchor per invoker that supports this navmesh's agent, skipping invokers outside the tile grid. An anchor's penalty grows
	 *  with its invoker's distance to the nearest seed location under SeedPenalty, so the invokers near the seeds rank highest. The only
	 *  place that decides what makes a tile an anchor. Game-thread only. */
	NAVIGATIONSYSTEM_API void GatherSignificanceAnchors(TConstArrayView<FNavigationInvokerRaw> Invokers, TConstArrayView<FVector> SeedLocations
		, const FNavMeshSeedDistancePenalty& SeedPenalty, TArray<FNavMeshSignificanceAnchor>& OutAnchors) const;

	/** Layers in the mesh plus the tiles queued, running or being built synchronously: the pool slots in use once every build lands.
	 *  A tile rebuilt in place counts twice. */
	NAVIGATIONSYSTEM_API int32 GetTilePoolUsage() const;

	/** True when a build for Coord is queued in PendingDirtyTiles, running in RunningDirtyTiles, or being built synchronously.
	 *  Game-thread only. */
	NAVIGATIONSYSTEM_API bool IsTileBuildInFlight(const FIntPoint& Coord) const;

	/** True when a build for Coord is running in RunningDirtyTiles or being built synchronously. Game-thread only. */
	bool IsTileGenerationRunning(const FIntPoint& Coord) const;

	/** Walks the held tiles least significant first, popping those an invoker holds or a build uses, and leaves the first removable one
	 *  peeked. False when the walk or InOutPeekBudget is used up; each Peek costs one unit. Game-thread only. */
	NAVIGATIONSYSTEM_API bool PeekNextRemovableHeldTile(int32& InOutPeekBudget, FIntPoint& OutHeldTileCoord, uint8& OutHeldSignificance);

	/** Pool slots ReleaseHeldTilesToHeadroom keeps free: CoveragePoolHeadroomInSlots clamped between 1 and a quarter of getMaxTiles(). */
	NAVIGATIONSYSTEM_API int32 GetPoolHeadroomInSlots(const dtNavMesh& DetourMesh) const;

	/** Pool slots the coverage drain reserves per build in flight: AverageLayersPerTile rounded up, at least 1. */
	int32 GetSlotsPerClaim() const;

	/** Removes held tiles least significant first, through the virtual ARecastNavMesh::RemoveTiles, until GetPoolHeadroomInSlots() slots are
	 *  free or the per-tick budget is spent; the removed refs join OutReleasedTileRefs. Returns the significance of the held tile the next
	 *  removal takes, or -1 when none was found in budget or the navmesh refused a removal. Game-thread only. */
	NAVIGATIONSYSTEM_API int32 ReleaseHeldTilesToHeadroom(const dtNavMesh& DetourMesh, TArray<FNavTileRef>& OutReleasedTileRefs);

	/** Takes up to MaxRebuilds tiles from DeferredDirtyTileSet, most significant first, and appends a geometry rebuild for each to OutBatch.
	 *  A tile with a build in flight is skipped for a later tick, since that build may have read the geometry from before the change.
	 *  An active tile loses its record without a rebuild: the invoker's build covers it. A scheduled tile keeps its record until
	 *  ResolveDeferredDirtyRebuild sees the rebuild land Built. Each Peek costs one unit of InOutPeekBudget. Returns the number of
	 *  rebuilds appended. Game-thread only. */
	NAVIGATIONSYSTEM_API int32 GatherDeferredDirtyTileRebuilds(int32 MaxRebuilds, int32& InOutPeekBudget, int32& InOutFreeRebuildSlots,
		TSet<FIntPoint>& InOutStagedCoords, TArray<FNavMeshDirtyTileElement>& OutBatch);

	/** Adds a tile to DeferredDirtyTileSet with a new record generation and keeps DeferredDirtyTilesBySignificance counted. Game-thread only. */
	NAVIGATIONSYSTEM_API void AddDeferredDirtyTile(const FIntPoint& TileCoord);

	/** Removes a tile from DeferredDirtyTileSet with its generations and keeps DeferredDirtyTilesBySignificance counted. Returns true if the
	 *  tile was in the set. Game-thread only. */
	NAVIGATIONSYSTEM_API bool RemoveDeferredDirtyTile(const FIntPoint& TileCoord);

	/** Called when a build lands at Coord. Drops the record a deferred rebuild was scheduled for when the tile landed Built and no change
	 *  was recorded after the rebuild was scheduled; otherwise the record stays for the next coverage tick. Game-thread only. */
	NAVIGATIONSYSTEM_API void ResolveDeferredDirtyRebuild(const FIntPoint& Coord, bool bTileBuilt);

	/** Records the result when a build lands at Coord. A tile that fails
	 *  the same way every time stops after a few attempts, so background coverage does not rebuild it each tick. A success clears the count.
	 *  Game-thread only. */
	void NoteTileGenerationResult(const FIntPoint& Coord, bool bGenerationFailed);
	bool IsTileRetrySuppressed(const FIntPoint& Coord) const;
	void ResetTileGenerationFailures(const FIntPoint& Coord);

	/** Marks a tile that finished with no geometry as Built ("Built == processed") so background
	 *  coverage expands past it instead of re-injecting it, clears its transient build priority, and drops it from the
	 *  preserved set when it ended empty. No-op unless IsProgressiveBuildEnabled(). Game-thread only. */
	NAVIGATIONSYSTEM_API void MarkTileProcessed(const FIntPoint& Coord);

	/** Whether the nav octree holds an element the tile generator for Coord gathers: inside an inclusion bound and the tile's grown bounds,
	 *  and accepted by ShouldGatherOctreeElement. False means that generator has nothing to build. A generator whose tile generators
	 *  gather other data overrides it. Game-thread only. */
	NAVIGATIONSYSTEM_API virtual bool HasNavigationRelevantDataInTile(const FIntPoint& Coord) const;

	/** Sets a tile NotBuilt after its landing dropped a layer. It leaves the held set only when no layer remains at Coord. No-op unless
	 *  IsProgressiveBuildEnabled(). Game-thread only. */
	NAVIGATIONSYSTEM_API void MarkTileUnprocessed(const FIntPoint& Coord);

	/** Drops Coord from the held set when the mesh holds no layer at it. */
	void UnregisterExistingTileIfNoLayerLeft(const FIntPoint& Coord);

	// Sorts pending build tiles by proximity to player, so tiles closer to player will get generated first
	NAVIGATIONSYSTEM_API virtual void SortPendingBuildTiles();

	// Get seed locations used for sorting pending build tiles. Tiles closer to these locations will be prioritized first.
	NAVIGATIONSYSTEM_API virtual void GetSeedLocations(UWorld& World, TArray<FVector2D>& OutSeedLocations) const;

	/** Instantiates dtNavMesh and configures it for tiles generation. Returns false if failed */
	NAVIGATIONSYSTEM_API bool ConstructTiledNavMesh();

	/** Determine bit masks for poly address */
	NAVIGATIONSYSTEM_API void CalcNavMeshProperties(int32& MaxTiles, int32& MaxPolys);

	/** Returns the number of tile slots to allocate when the Detour mesh is created. A fixed pool (bFixedTilePoolSize) gets TilePoolSize.
	 *  A pool sized by the world's config (ARecastNavMesh::HasNavBoundsSizedTilePool) gets the count its TilePoolNavBoundsSizeUU describes.
	 *  Any other pool gets CalculateMaxTilesCount over the nav bounds, so it grows with them. */
	int32 CalculateRequestedTilePoolSize() const;
	
	/** Marks grid tiles affected by specified areas as dirty. While bMarkingWholeMeshRebuild is set an editor build
	 *  queues only BakingVolumeTileSet, so an override that does not call this drops that. */
	NAVIGATIONSYSTEM_API virtual void MarkDirtyTiles(const TArray<FNavigationDirtyArea>& DirtyAreas);

	UE_DEPRECATED(5.5, "Use ShouldDirtyTilesRequestedByElement with FNavigationElement instead.")
	NAVIGATIONSYSTEM_API virtual bool ShouldDirtyTilesRequestedByObject(
		const UNavigationSystemV1& NavSys,
		const FNavigationOctree& NavOctreeInstance,
		const UObject& SourceObject,
		const FNavDataConfig& NavDataConfig) const final;

	/** Returns if the provided FNavigationElement that requested a navmesh dirtying should dirty this Navmesh.
	 *  Useful to avoid tiles regeneration from elements that are excluded from the provided NavDataConfig. */
	NAVIGATIONSYSTEM_API virtual bool ShouldDirtyTilesRequestedByElement(
		const UNavigationSystemV1& NavSys,
		const FNavigationOctree& NavOctreeInstance,
		FNavigationElementHandle SourceElement,
		const FNavDataConfig& NavDataConfig) const;

	/** Marks tiles overlapping InclusionBounds dirty via MarkDirtyTiles. Pass true when rebuilding the whole mesh: an
	 *  editor build then narrows the marking to a populated BakingVolumeTileSet, which is all the flag does. */
	NAVIGATIONSYSTEM_API bool MarkNavBoundsDirty(bool bWholeMeshRebuild = false);

	NAVIGATIONSYSTEM_API void RemoveLayers(const FIntPoint& Tile, TArray<FNavTileRef>& UpdatedTiles);
	NAVIGATIONSYSTEM_API void RemoveAllTiles(TArray<FNavTileRef>& UpdatedTiles);
	
#if WITH_EDITOR
	friend struct UE::Navigation::FailedGenerationTest::FGeneratorTestAccess;
#endif

	NAVIGATIONSYSTEM_API void StoreCompressedTileCacheLayers(const FRecastTileGenerator& TileGenerator, int32 TileX, int32 TileY);

#if RECAST_INTERNAL_DEBUG_DATA
	NAVIGATIONSYSTEM_API void StoreDebugData(const FRecastTileGenerator& TileGenerator, int32 TileX, int32 TileY);
#endif

#if RECAST_ASYNC_REBUILDING
	/** Processes pending tile generation tasks Async*/
	NAVIGATIONSYSTEM_API TArray<FNavTileRef> ProcessTileTasksAsyncAndGetUpdatedTiles(const int32 NumTasksToProcess);
#else
	NAVIGATIONSYSTEM_API TSharedRef<FRecastTileGenerator> CreateTileGeneratorFromPendingElement(FIntPoint &OutTileLocation, const int32 ForcedPendingTileIdx = INDEX_NONE);

	/** Processes pending tile generation tasks Sync with option for time slicing currently an experimental feature. */
	NAVIGATIONSYSTEM_API virtual TArray<FNavTileRef> ProcessTileTasksSyncTimeSlicedAndGetUpdatedTiles();
	NAVIGATIONSYSTEM_API TArray<FNavTileRef> ProcessTileTasksSyncAndGetUpdatedTiles(const int32 NumTasksToProcess);

	NAVIGATIONSYSTEM_API virtual int32 GetNextPendingDirtyTileToBuild() const;
#endif
	/** Processes pending tile generation tasks */
	NAVIGATIONSYSTEM_API TArray<FNavTileRef> ProcessTileTasksAndGetUpdatedTiles(const int32 NumTasksToProcess);

	NAVIGATIONSYSTEM_API void ResetTimeSlicedTileGeneratorSync();

public:
	/** Adds generated tiles to NavMesh, replacing old ones, uses time slicing returns Failed if any layer failed */
	NAVIGATIONSYSTEM_API ETimeSliceWorkResult AddGeneratedTilesTimeSliced(FRecastTileGenerator& TileGenerator, TArray<FNavTileRef>& OutResultTileRefs);

	/** Adds generated tiles to NavMesh, replacing old ones. */
	NAVIGATIONSYSTEM_API TArray<FNavTileRef> AddGeneratedTilesAndGetUpdatedTiles(FRecastTileGenerator& TileGenerator);

public:
	/** Removes all tiles at specified grid location and returns the updated FNavTileRef */
	NAVIGATIONSYSTEM_API TArray<FNavTileRef> RemoveTileLayersAndGetUpdatedTiles(const int32 TileX, const int32 TileY, TMap<int32, dtPolyRef>* OldLayerTileIdMap = nullptr);

	/** Removes all tiles at specified grid location */
	NAVIGATIONSYSTEM_API void RemoveTileLayers(dtNavMesh* DetourMesh, const int32 TileX, const int32 TileY);

	/** Removes every layer at each coord and drops the coords from the pending, sync and preserved bookkeeping. Not virtual, so it
	 *  removes unconditionally. */
	NAVIGATIONSYSTEM_API void RemoveTiles(const TArray<FIntPoint>& Tiles);

	NAVIGATIONSYSTEM_API void ReAddTiles(const TArray<FNavMeshDirtyTileElement>& Tiles);

	bool IsBuildingRestrictedToActiveTiles() const { return bRestrictBuildingToActiveTiles; }
	NAVIGATIONSYSTEM_API bool IsInActiveSet(const FIntPoint& Tile) const;

#if WITH_EDITOR
	/** Recompute BakingVolumeTileSet from the ANavigationBakingVolume actors. Game thread only. Clears the set and
	 *  reads no volumes unless bRestrictBuildingToActiveTiles is set, and never in a game world, PIE included. */
	NAVIGATIONSYSTEM_API void RefreshBakingVolumeTileSet();

	bool IsBakingVolumeTile(const FIntPoint& Tile) const { return BakingVolumeTileSet.Contains(Tile); }

	bool HasBakingVolumeTiles() const
	{
		return !BakingVolumeTileSet.IsEmpty();
	}
#endif // WITH_EDITOR

	bool ShouldPreserveExistingTiles() const
	{
		return bPreserveExistingTiles;
	}

	/** sets a limit to number of asynchronous tile generators running at one time
	 *	@note if used at runtime will not result in killing tasks above limit count
	 *	@mote function does not validate the input parameter - it's on caller */
	void SetMaxTileGeneratorTasks(int32 NewLimit) { MaxTileGeneratorTasks = NewLimit; }

	void SetSortPendingTileMethod(const ENavigationSortPendingTilesMethod InMethod) { SortPendingTilesMethod = InMethod; }

	static NAVIGATIONSYSTEM_API void CalcPolyRefBits(ARecastNavMesh* NavMeshOwner, int32& MaxTileBits, int32& MaxPolyBits);

	/** Returns true if bGenerateNavLinks is enabled and bAllowLinkGeneration is true. */ 
	bool IsGeneratingLinks() const;

protected:
	/** Resolve area class from link generation config into recast areaIds and flags.
	 * Must be called after AdditionalCachedData is constructed. */
	void ResolveGeneratedLinkAreas(FRecastBuildConfig& OutConfig);
	
	NAVIGATIONSYSTEM_API virtual void RestrictBuildingToActiveTiles(bool InRestrictBuildingToActiveTiles);
	
	/** Blocks until build for specified list of tiles is complete and discard results */
	NAVIGATIONSYSTEM_API void DiscardCurrentBuildingTasks();

	NAVIGATIONSYSTEM_API virtual TSharedRef<FRecastTileGenerator> CreateTileGenerator(const FIntPoint& Coord, const TArray<FBox>& DirtyAreas, const double PendingTileCreationTime = 0.);

	template <typename T>
	TSharedRef<T> ConstructTileGeneratorImpl(const FIntPoint& Coord, const TArray<FBox>& DirtyAreas, const double PendingTileCreationTime)
	{
		TSharedRef<T> TileGenerator = MakeShareable(new T(*this, Coord, PendingTileCreationTime));
		TileGenerator->Setup(*this, DirtyAreas);
		return TileGenerator;
	}

	/** Inflate BBox by tile-border growth (BBoxGrowthLow/High); when bIncludeAgentHeight, also extend Min.Z down by Config.AgentHeight. */
	NAVIGATIONSYSTEM_API FBox GrowDirtyBounds(const FBox& BBox, bool bIncludeAgentHeight) const;

	//----------------------------------------------------------------------//
	// debug
	//----------------------------------------------------------------------//
	NAVIGATIONSYSTEM_API virtual uint32 LogMemUsed() const override;

	NAVIGATIONSYSTEM_API bool IsAllowedToAddTileLayers(const FIntPoint Tile) const;
	/** Adds one layer of TileGenerator to the mesh. False when the pool was full: the layer's data is dropped and the tile is not marked Built. */
	NAVIGATIONSYSTEM_API bool AddGeneratedTileLayer(int32 LayerIndex, FRecastTileGenerator& TileGenerator
		, const TMap<int32, dtPolyRef>& OldLayerTileIdMap, TArray<FNavTileRef>& OutResultTileRefs);

#if !UE_BUILD_SHIPPING
	/** Data struct used by 'LogDirtyAreas' that contains all the information regarding the areas that are being dirtied, per dirtied tile. */
	struct FNavigationDirtyAreaPerTileDebugInformation
	{
		FNavigationDirtyArea DirtyArea;
		bool bTileWasAlreadyAdded = false;
	};

	/** Used internally, when LogNavigationDirtyArea is VeryVerbose, to log the number of tiles a dirty area is requesting. */
	NAVIGATIONSYSTEM_API void LogDirtyAreas(const UObject& OwnerNav,
		const TMap<FPendingTileElement, TArray<FNavigationDirtyAreaPerTileDebugInformation>>& DirtyAreasDebuggingInformation) const;

	/** Aggregated statistics for a single dirty-area source over this generator's lifetime. */
	struct FNavigationDirtyAreaSourceStats
	{
		/** Description of the source. */
		FString SourceDescription;
		/** Number of times the source dirtied the navmesh. */
		int32 DirtyCount = 0;
		/** Total number of tile dirty marks triggered by this source. (Note: The same tile re-marked as dirty by overlapping or repeated events is counted each time.) */
		int32 TotalTileDirtyMarks = 0;
	};

	/** Per-source dirty-area statistics keyed by NavigationElementHandle  */
	TMap<FNavigationElementHandle, FNavigationDirtyAreaSourceStats> DirtyAreaSourceStats;

	/** Tile dirty marks count per minute threshold above which a source is included in the LogDirtyAreasSummary warning ; a negative value disables it. */
	int32 DirtyAreaTileDirtyMarksPerMinuteWarningThreshold = -1;

	/** Minimum game duration in minutes required before LogDirtyAreasSummary logs anything. */
	float DirtyAreaSummaryMinGameDurationMinutes = 1.f;

	/** The last cached game time in seconds. Used to compute the DirtyAreaTileCount per minute. */
	double CachedGameTimeSeconds = 0;

	/** Cached name of the owning navmesh, so LogDirtyAreasSummary can report it even when the owner may be gone. */
	FString CachedNavMeshName;

	/** Logs, per source that caused more dirty tile marks per minute than DirtyAreaTileDirtyMarksPerMinuteWarningThreshold, how many times it dirtied the navmesh and how many tile dirty marks it caused over this generator's lifetime. */
	NAVIGATIONSYSTEM_API void LogDirtyAreasSummary() const;

#endif // !UE_BUILD_SHIPPING
	
protected:
	friend ARecastNavMesh;
#if WITH_EDITOR
	friend struct UE::Navigation::CoverageDeferredDirtyTest::FGeneratorTestAccess;
#endif

	/** Parameters defining navmesh tiles */
	FRecastBuildConfig Config;

	/** Used to grow generic element bounds to match this generator's properties
	 *	(most notably Config.borderSize) */
	UE_DEPRECATED(5.5, "Use BBoxGrowthLow and BBoxGrowthHigh instead.")
	FVector BBoxGrowth;
	
	/** Growth in the negative axis direction. 
	 * Used to grow generic element bounds to match this generator's properties (most notably Config.borderSize) */
	FVector BBoxGrowthLow;

	/** Growth in the positive axis direction. 
	 * Used to grow generic element bounds to match this generator's properties (most notably Config.borderSize) */
	FVector BBoxGrowthHigh;
	
	/** the limit to number of asynchronous tile generators running at one time,
	 *  this is also used by the sync non time sliced regeneration ProcessTileTasksSync,
	 *  but not by ProcessTileTasksSyncTimeSliced.
	 */
	int32 MaxTileGeneratorTasks;

	/** Total bounding box that includes all volumes, in unreal units. */
	FBox TotalNavBounds;

	/** Bounding geometry definition. */
	TNavStatArray<FBox> InclusionBounds;

	/** Navigation mesh that owns this generator */
	ARecastNavMesh*	DestNavMesh;
	
	/** List of dirty tiles that needs to be regenerated */
	TNavStatArray<FPendingTileElement> PendingDirtyTiles;
	
	/** List of dirty tiles currently being regenerated */
	TNavStatArray<TRunningTileElement<FRecastTileGeneratorWrapper>> RunningDirtyTiles;
	TSet<FIntPoint> RunningDirtyTileCoords;
	bool IsAsyncTileGenerationRunning(const FIntPoint& Coord) const;

#if WITH_EDITOR
	/** List of tiles that were recently regenerated */
	TNavStatArray<FTileTimestamp> RecentlyBuiltTiles;
#endif// WITH_EDITOR
	
	/** Tiles within invoker GenerationRadius. */
	TSet<FIntPoint> ActiveTileSet;

	/** Tiles kept in the pool when invokers depart: pre-existing tiles (built, loaded, streamed in), every tile that lands with data, and
	 *  coverage tiles from their injection on. */
	TSet<FIntPoint> ExistingTileSet;

	UE_DEPRECATED(6.0, "Read ARecastNavMesh::GetNumActiveTiles, which counts the tiles in the Detour mesh.")
	NAVIGATIONSYSTEM_API int32 GetNumActiveTiles() const;

	UE_DEPRECATED(6.0, "No longer maintained. Read ARecastNavMesh::GetNumActiveTiles.")
	int32 NumActiveTiles = 0;

	/** ExistingTileSet tiles, and tiles with a build in flight, with pending dirty areas while passive; rebuilt when an invoker re-activates them, or by the coverage drain.
	 *  Written only through AddDeferredDirtyTile and RemoveDeferredDirtyTile, or reset together with DeferredDirtyTilesBySignificance. */
	TSet<FIntPoint> DeferredDirtyTileSet;

	struct FCoverageTileRecord
	{
		uint64 DirtyGeneration = 0;
		uint64 SubmittedGeneration = 0;
		int32 ConsecutiveFailures = 0;
		bool bChangedDuringBuild = false;

		/** True when the record holds no state, so it can be erased. */
		bool IsEmpty() const
		{
			return DirtyGeneration == 0 && SubmittedGeneration == 0 && ConsecutiveFailures == 0 && !bChangedDuringBuild;
		}
	};
	TMap<FIntPoint, FCoverageTileRecord> CoverageTileRecords;

	/** Erases the record at Coord if it holds no state. */
	void PruneCoverageTileRecord(const FIntPoint& Coord);

	uint64 LastDeferredDirtyGeneration = 0;

	/** Experimental: significance per tile, rebuilt by RefreshTileSignificance and ranked by the three counters below. */
	FNavMeshTileSignificanceField TileSignificanceField;

	/** Experimental: ExistingTileSet counted per field cell by RegisterExistingTile and UnregisterExistingTile, sorted least significant
	 *  first at each refresh for ReleaseHeldTilesToHeadroom. Reset together with the field or with the set. */
	TNavMeshTilesBySignificance<TSet<FIntPoint>> HeldTilesBySignificance;

	/** Experimental: the grid's NotBuilt tiles counted per field cell by OnTileBuildStateChanged. Sorted most significant first at
	 *  each refresh; the drain walks it from there. Reset with the field. */
	TNavMeshTilesBySignificance<FNavMeshNotBuiltTiles> NotBuiltTilesBySignificance;

	/** Experimental: DeferredDirtyTileSet counted per field cell by AddDeferredDirtyTile and RemoveDeferredDirtyTile. Sorted most significant
	 *  first at each refresh; the coverage drain walks it from there. Reset together with the field or with the set. */
	TNavMeshTilesBySignificance<TSet<FIntPoint>> DeferredDirtyTilesBySignificance;

	/** Release stats; FAdaptiveNavMeshBuildStats documents each. NumReleasesSinceRefresh restarts at every significance refresh. */
	int32 NumReleasesSinceRefresh = 0;
	int32 NumReleasesLastRefreshInterval = 0;
	int32 LastComparedCandidateSignificance = -1;
	int32 LastComparedHeldSignificance = -1;

	/** World time the next significance refresh may run. */
	double NextTileSignificanceRefreshTime = 0.;

#if WITH_EDITOR
	/** Tiles covered by ANavigationBakingVolume actors; empty unless bRestrictBuildingToActiveTiles is set.
	 *  MarkDirtyTiles queues only these while rebuilding the whole mesh, and IsInActiveSet reports them buildable. */
	TSet<FIntPoint> BakingVolumeTileSet;
#endif // WITH_EDITOR

	/** True while a MarkNavBoundsDirty whole-mesh pass runs. Written in every configuration, read only in editor. */
	bool bMarkingWholeMeshRebuild = false;

	/** */
	FRecastNavMeshCachedData AdditionalCachedData;

	/** Use this if you don't want your tiles to start at (0,0,0) */
	FVector RcNavMeshOrigin;

	double RebuildAllStartTime = 0;
	
	uint32 bInitialized:1;

	uint32 bRestrictBuildingToActiveTiles:1;

	/** Experimental: when true, existing tiles outside invoker radii are preserved in the navmesh. */
	uint32 bPreserveExistingTiles : 1;

	/** Runtime generator's version, increased every time all tile generators get invalidated
	 *	like when navmesh size changes */
	uint32 Version;

	/** Default is seed-proximity; Init() switches to SortByTilePriority on progressive-build navmeshes (coverage needs it). */
	ENavigationSortPendingTilesMethod SortPendingTilesMethod = ENavigationSortPendingTilesMethod::SortWithSeedLocations;

	/** Experimental: Sparse per-tile build priority used by SortByTilePriority. Game-thread only.
	 *  See SetTileBuildPriority / GetTileBuildPriority / ClearTileBuildPriority. */
	TMap<FIntPoint, float> TileBuildPriorityMap;

	/** Coverage tick stats; FAdaptiveNavMeshBuildStats documents each. Reset by ResetCoverageScanState. */
	int32 NumCoverageTicks = 0;
	int32 NumCoverageTicksStoppedAtComparison = 0;
	int32 NumCoverageNotBuiltBuilds = 0;
	int32 NumCoverageNotBuiltEmpty = 0;

	/** The result of the last RunCoverageScan, stored by TickAsyncBuild; GetAdaptiveBuildStats copies it out. Reset by ResetCoverageScanState. */
	ENavMeshCoverageTickResult LastCoverageTickResult = ENavMeshCoverageTickResult::Inactive;

	/** Background coverage scan: set true when progressive build is on but preserve is
	 *  off, so coverage stays inactive without per-tick logging. Stays set until ResetCoverageScanState clears it on a
	 *  grid-extent change; a fresh generator starts cleared via the constructor. */
	uint32 bCoverageScanInactiveUntilReset : 1;

	/** Background coverage scan: gates the one-time "expansion started" log so it fires once per session/extent. */
	uint32 bCoverageExpansionLogged : 1;

	/** Gates ReleaseHeldTilesToHeadroom's log for a removal the navmesh refused to once per streak. Cleared by the next removal that frees a
	 *  slot and by ResetCoverageScanState. */
	uint32 bHeldTileRemovalRefusalLogged : 1;

	/** State of the time-sliced synchronous tile build, kept across ticks while one tile is generated in slices: the tile generator in
	 *  progress, the time spent so far, the state machines of ProcessTileTasksSyncTimeSliced and AddGeneratedTilesTimeSliced with the
	 *  results they carry between slices, and whether a layer of the current tile was dropped at a full pool. The generator is reset
	 *  through ResetTimeSlicedTileGeneratorSync only. */
	struct FSyncTimeSlicedData
	{
		FSyncTimeSlicedData();

		/** Accumulated time spent processing the tile (in seconds). */
		double CurrentTileRegenDuration;

#if !UE_BUILD_SHIPPING		
		/** Frame when the tile start being processed. */
		int64 TileRegenStartFrame = 0;

		/** Frame when the tile is done being processed. */
		int64 TileRegenEndFrame = 0;
#endif // !UE_BUILD_SHIPPING		
		
		/** if we are currently using time sliced regen or not - currently an experimental feature.
		 *  do not manipulate this value directly instead call SetNextTimeSliceRegenActive()
		 */
		bool bTimeSliceRegenActive;
		bool bNextTimeSliceRegenActive;
		
		/** Used by ProcessTileTasksSyncTimeSliced */
		EProcessTileTasksSyncTimeSlicedState ProcessTileTasksSyncState;

		/** Used by ProcessTileTasksSyncTimeSliced */
		TArray<FNavTileRef> UpdatedTilesCache;

		/** Used by AddGeneratedTilesTimeSliced */
		TArray<FNavTileRef> ResultTileRefsCached;

		/** Used by AddGeneratedTilesTimeSliced */
		TMap<int32, dtPolyRef> OldLayerTileIdMapCached;

		/** Used by AddGeneratedTilesTimeSliced */
		EAddGeneratedTilesTimeSlicedState AddGeneratedTilesState;

		/** Used by AddGeneratedTilesTimeSliced */
		int32 AddGenTilesLayerIndex;

		/** Set by AddGeneratedTilesTimeSliced when AddGeneratedTileLayer drops a layer of the current tile. Reset at Init. */
		bool bAddGenTilesLayerDropped;

		/** Do not null or Reset this directly instead call ResetTimeSlicedTileGeneratorSync(). The only exception currently is in ProcessTileTasksSyncTimeSliced */
		TSharedPtr<FRecastTileGenerator> TileGeneratorSync;
		FNavRegenTimeSliceManager* TimeSliceManager;
	};

	FSyncTimeSlicedData SyncTimeSlicedData;

private:
	/** Blocks the game thread until at least one task in RunningDirtyTiles has done its work. Returns at once when one has, or when none runs. */
	void BlockUntilAnyRunningTileTaskIsDone();

	/** SubmissionNumber of the next task added to RunningDirtyTiles. */
	uint32 NextTileTaskSubmissionNumber = 0;
};

#endif // WITH_RECAST
