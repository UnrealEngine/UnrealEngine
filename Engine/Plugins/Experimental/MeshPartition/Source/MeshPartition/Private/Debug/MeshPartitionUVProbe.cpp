// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debug/MeshPartitionUVProbe.h"

#if UE_ENABLE_DEBUG_DRAWING

#include "BatchedElements.h"
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "CollisionQueryParams.h"
#include "DrawDebugHelpers.h"
#include "EngineUtils.h"
#include "MeshPartitionCollisionComponent.h"
#include "MeshPartitionCompiledSection.h"
#include "MeshPartitionMeshData.h"
#include "MeshPartitionStaticMeshComponent.h"
#include "MeshQueries.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "StaticMeshResources.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/Ray.h"
#include "Math/Vector2DHalf.h"
#include "UObject/WeakObjectPtrTemplates.h"

namespace UE::MeshPartition
{
namespace UVProbe
{
/** Enables camera-centre probing; disabling it releases the captured section caches on the next draw. */
static TAutoConsoleVariable<bool> CVarEnabled(
	TEXT("MeshPartition.Debug.UVProbe"), false,
	TEXT("Inspect the camera-centre terrain section's UV wireframe. Reads back and caches its render mesh; Nanite uses fallback geometry."),
	ECVF_Cheat);

/** Selects the source static-mesh UV channel copied into the probe mesh. */
static TAutoConsoleVariable<int32> CVarUVChannel(
	TEXT("MeshPartition.Debug.UVProbe.UVChannel"), 0,
	TEXT("UV channel to inspect. 0 is the terrain channel atlas; higher channels are source UVs."),
	ECVF_Cheat);

/** Magnifies the UV wireframe around the query point without resizing the panel. */
static TAutoConsoleVariable<float> CVarZoom(
	TEXT("MeshPartition.Debug.UVProbe.Zoom"), 1.0f,
	TEXT("UV magnification. Values greater than 1 center on the hit UV and clip to the fixed gray panel; otherwise show the full atlas."),
	ECVF_Cheat);

/** World-space tolerance in centimetres for finding render candidates and matching them to collision. */
static TAutoConsoleVariable<float> CVarMatchDistance(
	TEXT("MeshPartition.Debug.UVProbe.MatchDistance"), 100.0f,
	TEXT("Maximum distance in cm between the collision hit and a matching render surface point. Clamped to a minimum of 0.0001 cm."),
	ECVF_Cheat);

/** Maximum length of the camera collision ray in centimetres. */
static TAutoConsoleVariable<float> CVarTraceDistance(
	TEXT("MeshPartition.Debug.UVProbe.TraceDistance"), 100000.0f,
	TEXT("Maximum camera trace distance in cm."),
	ECVF_Cheat);

/** Result of matching a collision point to the captured render mesh. */
struct FHit
{
	/** Barycentrically interpolated UV, preserving coordinates outside the unit square. */
	FVector2d UV = FVector2d::ZeroVector;

	/** Triangle in the combined captured mesh, or INDEX_NONE when no match was found. */
	int32 TriangleID = INDEX_NONE;

	/** True when the nearest surface was used instead of a ray intersection. */
	bool bUsedNearestPoint = false;
};

/** Matches a collision hit to render geometry and interpolates its UV without clamping or wrapping.
 * Prefers a ray intersection near the collision point, falling back to the nearest surface within MatchDistance.
 * Collision triangle indices are not used because collision and render meshes can have different topology. */
static bool FindHit(const FMeshData& Mesh, const FMeshABBTree3& Spatial, const FRay3d& Ray,
	const FVector3d& CollisionPoint, double MatchDistance, FHit& OutHit)
{
	OutHit = FHit();
	// Spatial queries use strict distance limits; a positive minimum lets zero request an almost-exact match instead of rejecting all hits.
	const double Tolerance = FMath::Max(UE_DOUBLE_KINDA_SMALL_NUMBER, MatchDistance);
	const double ToleranceSquared = FMath::Square(Tolerance);
	FVector3d Barycentrics;
	double RayDistance;
	int32 TriangleID;

	// Restrict the ray to the neighbourhood of the collision hit, so a missing foreground surface cannot select a distant cave wall.
	const double CollisionDistance = Ray.GetParameter(CollisionPoint);
	const FRay3d LocalRay(Ray.PointAt(FMath::Max(0.0, CollisionDistance - Tolerance)), Ray.Direction);
	const Geometry::IMeshSpatial::FQueryOptions Options(2.0 * Tolerance);
	const bool bRayHit = Spatial.FindNearestHitTriangle(LocalRay, RayDistance, TriangleID, Barycentrics, Options);
	if (!bRayHit || FVector3d::DistSquared(LocalRay.PointAt(RayDistance), CollisionPoint) > ToleranceSquared)
	{
		// Collision can be simplified or offset from rendering; use a bounded nearest-surface match when the ray misses.
		double DistanceSquared;
		TriangleID = Spatial.FindNearestTriangle(CollisionPoint, DistanceSquared, Geometry::IMeshSpatial::FQueryOptions(Tolerance));
		if (TriangleID == INDEX_NONE)
		{
			return false;
		}

		const Geometry::FDistPoint3Triangle3d Distance = Geometry::TMeshQueries<FMeshData>::TriangleDistance(Mesh, TriangleID, CollisionPoint);
		Barycentrics = Distance.TriangleBaryCoords;
		OutHit.bUsedNearestPoint = true;
	}

	// Both matching paths produce barycentrics on a render triangle, so the UV marker follows the displayed geometry.
	const Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
	OutHit.UV = FVector2d(Mesh.GetChannelUV(Triangle.A)) * Barycentrics.X
		+ FVector2d(Mesh.GetChannelUV(Triangle.B)) * Barycentrics.Y
		+ FVector2d(Mesh.GetChannelUV(Triangle.C)) * Barycentrics.Z;
	OutHit.TriangleID = TriangleID;
	return true;
}

/** Clips a UV-space line segment to an axis-aligned rectangle, including its boundary.
 * Bounds may extend beyond the unit square; UVs are not wrapped into 0-1. */
static bool ClipLine(FVector2d& Start, FVector2d& End, const FBox2d& Bounds)
{
	if (Start.ContainsNaN() || End.ContainsNaN())
	{
		return false;
	}

	// Intersect the segment parameter interval with each rectangle slab before modifying either endpoint.
	const FVector2d Delta = End - Start;
	double MinT = 0.0;
	double MaxT = 1.0;

	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		if (FMath::Abs(Delta[Axis]) < UE_DOUBLE_SMALL_NUMBER)
		{
			// A segment parallel to this slab either misses it entirely or imposes no further restriction on the interval.
			if (Start[Axis] < Bounds.Min[Axis] || Start[Axis] > Bounds.Max[Axis])
			{
				return false;
			}
		}
		else
		{
			double Entry = (Bounds.Min[Axis] - Start[Axis]) / Delta[Axis];
			double Exit = (Bounds.Max[Axis] - Start[Axis]) / Delta[Axis];

			if (Entry > Exit)
			{
				Swap(Entry, Exit);
			}

			MinT = FMath::Max(MinT, Entry);
			MaxT = FMath::Min(MaxT, Exit);

			if (MinT > MaxT)
			{
				return false;
			}
		}
	}

	End = Start + MaxT * Delta;
	Start += MinT * Delta;

	return true;
}

/** Snapshot of one visible render component, including where its triangles were appended during capture. */
struct FSource
{
	/** Component whose owner identifies the render section to display after a triangle is selected. */
	TWeakObjectPtr<UMeshPartitionStaticMeshComponent> Component;

	/** Mesh asset captured from Component, also used to detect asset replacement. */
	TWeakObjectPtr<UStaticMesh> StaticMesh;

	/** Borrowed render resources; null while unavailable or compiling. Dereferenced only during synchronous capture. */
	const FStaticMeshRenderData* RenderData = nullptr;

	/** Component-to-world transform used to bake vertex positions for collision matching. */
	FTransform Transform;

	/** First available LOD selected for readback; Nanite meshes use their fallback render geometry. */
	int32 LODIndex = INDEX_NONE;

	/** Half-open [X, Y) triangle range in the combined captured mesh; populated during readback. */
	FIntPoint TriangleRange = FIntPoint::ZeroValue;

	/** Compares capture inputs for cache reuse; TriangleRange is derived output and is intentionally excluded. */
	bool operator==(const FSource& Other) const
	{
		return Component == Other.Component && StaticMesh == Other.StaticMesh && RenderData == Other.RenderData
			&& LODIndex == Other.LODIndex && Transform.Equals(Other.Transform);
	}
};

/**
 * Gathers visible render components on Actor and nearby compiled sections belonging to the same MeshPartition.
 * Collision and render variants may use different actors, grids and section sizes, so matching uses world-space bounds.
 * Runs on the game thread and retains incomplete snapshots for compiling meshes so later resource changes invalidate the cache.
 */
static TArray<FSource> GatherSources(AActor& Actor, const FVector3d& CollisionPoint)
{
	TArray<FSource> Sources;
	TInlineComponentArray<UMeshPartitionStaticMeshComponent*> Components(&Actor);

	if (const ACompiledSection* CollisionSection = Cast<ACompiledSection>(&Actor))
	{
		// Common/gameplay and platform/render variants can have different section sizes and live on different actors.
		const FSoftObjectPath& PartitionPath = CollisionSection->GetBuildInfo().MegaMeshPath;
		// Use the same minimum as FindHit so the bounds filter includes every candidate the surface query could accept.
		const double MatchDistance = FMath::Max(UE_DOUBLE_KINDA_SMALL_NUMBER, double(CVarMatchDistance.GetValueOnGameThread()));

		if (PartitionPath.IsValid())
		{
			// Search loaded actors only. The shared source path links build variants without assuming matching section coordinates.
			for (TActorIterator<ACompiledSection> It(Actor.GetWorld()); It; ++It)
			{
				if (*It == &Actor || It->GetBuildInfo().MegaMeshPath != PartitionPath)
				{
					continue;
				}

				// Bounds are only a broad filter; the captured triangles will decide which surface actually matches the hit.
				for (UMeshPartitionStaticMeshComponent* Component : It->GetMeshComponents())
				{
					if (Component && Component->Bounds.GetBox().ExpandBy(MatchDistance).IsInsideOrOn(CollisionPoint))
					{
						Components.Add(Component);
					}
				}
			}
		}
	}

	for (UMeshPartitionStaticMeshComponent* Component : Components)
	{
		UStaticMesh* StaticMesh = Component->GetStaticMesh();
		const AActor* RenderActor = Component->GetOwner();
		bool bHidden = !Component->IsVisible();

		if (Actor.GetWorld()->IsGameWorld())
		{
			bHidden |= Component->bHiddenInGame || (RenderActor && RenderActor->IsHidden());
		}
#if WITH_EDITOR
		else
		{
			// Hidden In Game does not hide a component in an editor viewport.
			bHidden = !Component->IsVisibleInEditor() || (RenderActor && RenderActor->IsHiddenEd());
		}
#endif

		if (!Component->IsRegistered() || bHidden || Component->bRayTracingFarField || !StaticMesh)
		{
			continue;
		}

		// Keep the source even while compiling: its later RenderData/LOD change must invalidate an incomplete capture.
		FSource& Source = Sources.AddDefaulted_GetRef();
		Source.Component = Component;
		Source.StaticMesh = StaticMesh;
		Source.Transform = Component->GetComponentTransform();

#if WITH_EDITOR
		if (StaticMesh->IsCompiling())
		{
			continue;
		}
#endif

		Source.RenderData = StaticMesh->GetRenderData();

		if (Source.RenderData)
		{
			Source.LODIndex = Source.RenderData->GetCurrentFirstLODIdx(StaticMesh->GetMinLODIdx());
		}
	}

	return Sources;
}

/** Owns the staging readback and optional intermediate GPU buffer for one buffer capture. */
struct FReadback
{
	/** Staging buffer mapped by the caller after the queued GPU copy completes. */
	FRHIGPUBufferReadback Buffer{FName("MeshPartitionUVProbe")};

	/** Temporary copy source when the render buffer cannot be read back directly; retained until completion. */
	FBufferRHIRef Intermediate;

	/** Number of bytes requested for the queued copy and subsequent mapping. */
	uint32 NumBytes = 0;

	/**
	 * Queues a readback of the requested buffer prefix on the render thread, restoring its render access state afterward.
	 * Returns false for a missing buffer or invalid byte count. The caller must wait for GPU completion before mapping Buffer.
	 */
	bool Enqueue(FRHICommandListImmediate& RHICmdList, FRHIBuffer* Source, uint64 RequiredBytes)
	{
		if (!Source || RequiredBytes == 0 || RequiredBytes > Source->GetSize())
		{
			return false;
		}

		NumBytes = uint32(RequiredBytes);

		constexpr ERHIAccess RenderAccess = ERHIAccess::VertexOrIndexBuffer | ERHIAccess::SRVMask;
		RHICmdList.Transition(FRHITransitionInfo(Source, RenderAccess, ERHIAccess::CopySrc));

		FRHIBuffer* CopySource = Source;

		if (!EnumHasAnyFlags(Source->GetUsage(), EBufferUsageFlags::SourceCopy))
		{
			// Some RHIs require SourceCopy for staging and cannot copy between suballocations of the same native resource.
			const FRHIBufferCreateDesc Desc = FRHIBufferCreateDesc::CreateVertex(TEXT("MeshPartitionUVProbe"), Align(NumBytes, 16))
				.AddUsage(EBufferUsageFlags::Static | EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::SourceCopy)
				.SetInitialState(ERHIAccess::CopyDest);

			Intermediate = RHICmdList.CreateBuffer(Desc);

			RHICmdList.CopyBufferRegion(Intermediate, 0, Source, 0, NumBytes);
			RHICmdList.Transition(FRHITransitionInfo(Intermediate, ERHIAccess::CopyDest, ERHIAccess::CopySrc));

			CopySource = Intermediate;
		}

		// Restore the original buffer for normal rendering; the private intermediate buffer stays a copy source until destruction.
		Buffer.EnqueueCopy(RHICmdList, CopySource, NumBytes);
		RHICmdList.Transition(FRHITransitionInfo(Source, ERHIAccess::CopySrc, RenderAccess));

		return true;
	}
};

/**
 * Reads one source LOD from GPU buffers and appends world-space vertices, the selected UV channel, and valid triangles to Mesh.
 * Runs on the render thread and blocks until the GPU copies complete; cooked meshes do not need retained CPU vertex data.
 * Returns false if the LOD, UV channel or buffer readback is unavailable. Success may still append no usable triangles.
 */
static bool AppendRenderMesh(FRHICommandListImmediate& RHICmdList, const FSource& Source, int32 UVChannel, FMeshData& Mesh)
{
	if (!Source.RenderData || !Source.RenderData->LODResources.IsValidIndex(Source.LODIndex))
	{
		return false;
	}

	const FStaticMeshLODResources& LOD = Source.RenderData->LODResources[Source.LODIndex];
	const FPositionVertexBuffer& Positions = LOD.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& Attributes = LOD.VertexBuffers.StaticMeshVertexBuffer;
	const uint32 NumVertices = Positions.GetNumVertices();
	const uint32 NumIndices = LOD.IndexBuffer.GetNumIndices();
	const uint32 NumUVs = Attributes.GetNumTexCoords();

	if (NumVertices == 0 || NumIndices == 0 || NumIndices % 3 != 0 || UVChannel < 0 || uint32(UVChannel) >= NumUVs || NumVertices != Attributes.GetNumVertices())
	{
		return false;
	}

	// UVs are interleaved by vertex and channel; positions and indices use separate buffers.
	const uint32 UVStride = Attributes.GetUseFullPrecisionUVs() ? sizeof(FVector2f) : sizeof(FVector2DHalf);
	const uint32 IndexStride = LOD.IndexBuffer.Is32Bit() ? sizeof(uint32) : sizeof(uint16);
	FReadback PositionReadback;
	FReadback UVReadback;
	FReadback IndexReadback;
	const bool bPositions = PositionReadback.Enqueue(RHICmdList, Positions.VertexBufferRHI, uint64(NumVertices) * Positions.GetStride());
	const bool bUVs = UVReadback.Enqueue(RHICmdList, Attributes.TexCoordVertexBuffer.VertexBufferRHI, uint64(NumVertices) * NumUVs * UVStride);
	const bool bIndices = IndexReadback.Enqueue(RHICmdList, LOD.IndexBuffer.IndexBufferRHI, uint64(NumIndices) * IndexStride);

	// This debug-only capture is synchronous on cache misses. All queued copies must finish even if one buffer is unavailable.
	RHICmdList.SubmitAndBlockUntilGPUIdle();

	if (!bPositions || !bUVs || !bIndices)
	{
		return false;
	}

	const uint8* PositionData = static_cast<const uint8*>(PositionReadback.Buffer.Lock(PositionReadback.NumBytes));
	const uint8* UVData = static_cast<const uint8*>(UVReadback.Buffer.Lock(UVReadback.NumBytes));
	const void* IndexData = IndexReadback.Buffer.Lock(IndexReadback.NumBytes);

	if (!PositionData || !UVData || !IndexData)
	{
		// Mapping can fail independently for each buffer; release every successful mapping before abandoning this source.
		if (PositionData)
		{
			PositionReadback.Buffer.Unlock();
		}

		if (UVData)
		{
			UVReadback.Buffer.Unlock();
		}

		if (IndexData)
		{
			IndexReadback.Buffer.Unlock();
		}

		return false;
	}

	// Preserve render-vertex splits for UV seams. Bake each component's transform so all candidates share the collision ray's space.
	const int32 VertexOffset = Mesh.MaxVertexID();
	Mesh.ReserveAdditionalVertices(NumVertices);
	Mesh.ReserveAdditionalTriangles(NumIndices / 3);

	for (uint32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
	{
		const FVector3f Position = *reinterpret_cast<const FVector3f*>(PositionData + uint64(VertexIndex) * Positions.GetStride());
		const uint8* UVAddress = UVData + (uint64(VertexIndex) * NumUVs + UVChannel) * UVStride;
		const FVector2f UV = Attributes.GetUseFullPrecisionUVs() ? *reinterpret_cast<const FVector2f*>(UVAddress) : FVector2f(*reinterpret_cast<const FVector2DHalf*>(UVAddress));
		const int32 VertexID = Mesh.AppendVertex(Source.Transform.TransformPosition(FVector3d(Position)));
		Mesh.SetChannelUV(VertexID, UV);
	}

	// Indices are local to this source; offset them into the combined mesh without welding vertices between sources.
	for (uint32 Index = 0; Index < NumIndices; Index += 3)
	{
		Geometry::FIndex3i Triangle;
		bool bValid = true;

		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			const uint32 VertexIndex = LOD.IndexBuffer.Is32Bit() ? static_cast<const uint32*>(IndexData)[Index + Corner] : static_cast<const uint16*>(IndexData)[Index + Corner];
			bValid &= VertexIndex < NumVertices;
			Triangle[Corner] = VertexOffset + VertexIndex;
		}

		if (bValid)
		{
			// Invalid coordinates and zero-area triangles cannot give a meaningful spatial hit or UV interpolation.
			FVector3d A, B, C;
			A = Mesh.GetVertex(Triangle.A);
			B = Mesh.GetVertex(Triangle.B);
			C = Mesh.GetVertex(Triangle.C);

			if (!A.ContainsNaN() && !B.ContainsNaN() && !C.ContainsNaN()
				&& !Mesh.GetChannelUV(Triangle.A).ContainsNaN() && !Mesh.GetChannelUV(Triangle.B).ContainsNaN()
				&& !Mesh.GetChannelUV(Triangle.C).ContainsNaN() && FVector3d::CrossProduct(B - A, C - A).SquaredLength() > UE_DOUBLE_SMALL_NUMBER)
			{
				Mesh.AppendTriangle(Triangle);
			}
		}
	}

	PositionReadback.Buffer.Unlock();
	UVReadback.Buffer.Unlock();
	IndexReadback.Buffer.Unlock();
	return true;
}

/**
 * Builds a colour array indexed by triangle ID, hashing each connected render-vertex component's UV bounds.
 * Split render vertices define the components, so normal or material seams can split an otherwise continuous UV shell.
 * Components with identical UV bounds receive the same colour; colours are a visual aid, not an overlap test.
 */
static TArray<FLinearColor> BuildShellColors(const FMeshData& Mesh)
{
	TArray<int32> Parents;
	Parents.SetNumUninitialized(Mesh.MaxVertexID());
	for (int32 VertexID = 0; VertexID < Parents.Num(); ++VertexID)
	{
		Parents[VertexID] = VertexID;
	}

	// Union-find groups triangles that share render vertices; path compression keeps repeated lookups cheap.
	const auto FindRoot = [&Parents](int32 VertexID)
	{
		while (Parents[VertexID] != VertexID)
		{
			Parents[VertexID] = Parents[Parents[VertexID]];
			VertexID = Parents[VertexID];
		}

		return VertexID;
	};

	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		const Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
		const int32 Root = FindRoot(Triangle.A);
		Parents[FindRoot(Triangle.B)] = Root;
		Parents[FindRoot(Triangle.C)] = Root;
	}

	// Use UV bounds instead of root vertex IDs so capture order does not change a shell's colour.
	// This deliberately leaves coincident shells with the same bounds indistinguishable by colour.
	TMap<int32, FBox2d> ShellBounds;
	for (int32 VertexID : Mesh.VertexIndicesItr())
	{
		const int32 Root = FindRoot(VertexID);
		FBox2d* Bounds = ShellBounds.Find(Root);
		if (!Bounds)
		{
			Bounds = &ShellBounds.Add(Root, FBox2d(ForceInit));
		}

		*Bounds += FVector2d(Mesh.GetChannelUV(VertexID));
	}

	TArray<FLinearColor> Colors;
	Colors.SetNum(Mesh.MaxTriangleID());
	for (int32 TriangleID : Mesh.TriangleIndicesItr())
	{
		const FBox2d& Bounds = ShellBounds.FindChecked(FindRoot(Mesh.GetTriangle(TriangleID).A));
		const uint32 Hash = HashCombineFast(GetTypeHash(Bounds.Min), GetTypeHash(Bounds.Max));
		Colors[TriangleID] = FLinearColor::MakeFromHSV8(uint8(Hash), 175, 255);
	}

	return Colors;
}

/**
 * Draws the wrapped header, unit-square background, selected UV wireframe and hit marker in the current viewport.
 * ShellColors is indexed by combined-mesh triangle ID. TriangleRanges contains half-open [X, Y) ranges for the selected section only.
 * Empty ranges draw a status panel without candidate geometry. Zoomed views center on the hit and clip to the fixed gray square.
 */
static void DrawPanel(UCanvas& Canvas, const FMeshData& Mesh, const FHit& Hit, const FString& Title, const FString& Status,	TConstArrayView<FLinearColor> ShellColors = {}, TConstArrayView<FIntPoint> TriangleRanges = {})
{
	const float AvailableSize = FMath::Min(float(Canvas.SizeX) - 32.0f, float(Canvas.SizeY) - 110.0f);
	if (AvailableSize < 64.0f)
	{
		return;
	}

	// Reserve the measured header height before positioning the UV square so long names cannot overlap the status.
	const double PanelWidth = FMath::Min(520.0f, AvailableSize);
	UFont* Font = GEngine->GetSmallFont();
	FTextSizingParameters TextParameters(0.0f, 0.0f, PanelWidth - 16.0, Canvas.SizeY, Font);
	TArray<FWrappedStringElement> HeaderLines;
	Canvas.WrapString(TextParameters, 0.0f, Title + TEXT("\n") + Status, HeaderLines);
	float HeaderHeight = 16.0f;
	for (const FWrappedStringElement& Line : HeaderLines)
	{
		HeaderHeight += Line.LineExtent.Y + 4.0f;
	}

	const double Size = FMath::Min(PanelWidth, Canvas.SizeY - HeaderHeight - 56.0);
	if (Size < 64.0)
	{
		return;
	}

	const FVector2d HeaderOrigin(Canvas.SizeX - PanelWidth - 16.0, 16.0);
	FCanvasTileItem HeaderBackground(HeaderOrigin, FVector2d(PanelWidth, HeaderHeight), FLinearColor(0.015f, 0.015f, 0.015f));
	Canvas.DrawItem(HeaderBackground);
	FVector2d TextPosition = HeaderOrigin + FVector2d(8.0);
	for (const FWrappedStringElement& Line : HeaderLines)
	{
		FCanvasTextItem TextItem(TextPosition, FText::FromString(Line.Value), Font, FLinearColor::White);
		Canvas.DrawItem(TextItem);
		TextPosition.Y += Line.LineExtent.Y + 4.0f;
	}

	// Keep the panel fixed in screen space. At 1x preserve the atlas overflow margin; zoomed views clip exactly to the gray square.
	const float RequestedZoom = CVarZoom.GetValueOnGameThread();
	const double Zoom = Hit.TriangleID != INDEX_NONE && FMath::IsFinite(RequestedZoom) ? FMath::Max(1.0f, RequestedZoom) : 1.0;
	const bool bZoomed = Zoom > 1.0;
	const FVector2d Origin(HeaderOrigin.X, HeaderOrigin.Y + HeaderHeight);
	const double UnitSquareSize = Size / 1.2;
	const FVector2d ViewCenter = bZoomed ? Hit.UV : FVector2d(0.5);
	const FVector2d ViewHalfExtent(bZoomed ? 0.5 / Zoom : 0.6);
	const FBox2d DisplayBounds(ViewCenter - ViewHalfExtent, ViewCenter + ViewHalfExtent);
	const double UVScale = UnitSquareSize * Zoom;
	const auto ToScreen = [Origin, Size, ViewCenter, UVScale](const FVector2d& UV)
	{
		return Origin + FVector2d(Size * 0.5) + (UV - ViewCenter) * UVScale;
	};

	FCanvasTileItem Margin(Origin, FVector2d(Size), FLinearColor(0.015f, 0.015f, 0.015f, 0.9f));
	Margin.BlendMode = SE_BLEND_Translucent;
	Canvas.DrawItem(Margin);
	FCanvasTileItem UnitSquare(Origin + FVector2d(UnitSquareSize * 0.1), FVector2d(UnitSquareSize), FLinearColor(0.12f, 0.12f, 0.12f));
	Canvas.DrawItem(UnitSquare);

	// Submit the wireframe as a line batch; clipping in UV space keeps long edges from spilling over the rest of the viewport.
	FBatchedElements* Lines = Canvas.Canvas->GetBatchedElements(FCanvas::ET_Line);
	const auto DrawUVLine = [Lines, &ToScreen, &DisplayBounds](FVector2d A, FVector2d B, const FLinearColor& Color)
	{
		if (ClipLine(A, B, DisplayBounds))
		{
			const FVector2d ScreenA = ToScreen(A);
			const FVector2d ScreenB = ToScreen(B);
			Lines->AddLine(FVector(ScreenA.X, ScreenA.Y, 0), FVector(ScreenB.X, ScreenB.Y, 0), Color, FHitProxyId());
		}
	};

	DrawUVLine(FVector2d(0, 0), FVector2d(1, 0), FLinearColor::Gray);
	DrawUVLine(FVector2d(1, 0), FVector2d(1, 1), FLinearColor::Gray);
	DrawUVLine(FVector2d(1, 1), FVector2d(0, 1), FLinearColor::Gray);
	DrawUVLine(FVector2d(0, 1), FVector2d(0, 0), FLinearColor::Gray);

	bool bOutsideUnitSquare = false;
	for (const FIntPoint& Range : TriangleRanges)
	{
		for (int32 TriangleID = Range.X; TriangleID < Range.Y; ++TriangleID)
		{
			const Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
			FVector2d UVs[3];
			bool bOutside = false;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				UVs[Corner] = FVector2d(Mesh.GetChannelUV(Triangle[Corner]));
				bOutside |= UVs[Corner].X < 0.0 || UVs[Corner].Y < 0.0 || UVs[Corner].X > 1.0 || UVs[Corner].Y > 1.0;
			}

			bOutsideUnitSquare |= bOutside;
			const FLinearColor Color = ShellColors.IsValidIndex(TriangleID) ? ShellColors[TriangleID] : FLinearColor::White;
			for (int32 Edge = 0; Edge < 3; ++Edge)
			{
				DrawUVLine(UVs[Edge], UVs[(Edge + 1) % 3], Color);
			}
		}
	}

	if (Hit.TriangleID != INDEX_NONE)
	{
		const Geometry::FIndex3i Triangle = Mesh.GetTriangle(Hit.TriangleID);
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			DrawUVLine(FVector2d(Mesh.GetChannelUV(Triangle[Edge])), FVector2d(Mesh.GetChannelUV(Triangle[(Edge + 1) % 3])), FLinearColor::Yellow);
		}

		if (DisplayBounds.IsInsideOrOn(Hit.UV))
		{
			// Do not clamp an off-panel hit onto the border, which would suggest a different UV. Yellow marks a nearest-surface estimate.
			const FVector2d Point = ToScreen(Hit.UV);
			FCanvasTileItem Dot(Point - FVector2d(3), FVector2d(6), Hit.bUsedNearestPoint ? FLinearColor::Yellow : FLinearColor::White);
			Canvas.DrawItem(Dot);
		}
	}

	// Fixed corner labels describe the atlas overview only; zoomed coordinates follow the moving query point.
	if (!bZoomed)
	{
		Canvas.DrawText(Font, TEXT("(0,0)"), ToScreen(FVector2d(0, 0)).X, Origin.Y + 2.0);
		Canvas.DrawText(Font, TEXT("(1,1)"), ToScreen(FVector2d(1, 1)).X - 30.0, Origin.Y + Size - 15.0);
	}

	if (bOutsideUnitSquare)
	{
		Canvas.DrawText(Font, bZoomed ? TEXT("UVs outside 0-1") : TEXT("UVs outside 0-1 (view clipped to -0.1 .. 1.1)"), Origin.X, Origin.Y + Size + 4.0);
	}
}

struct FSectionCache
{
	/** Collision-section actor used as the cache key; the render sources can belong to different actors. */
	TWeakObjectPtr<AActor> Actor;

	/** Capture inputs and triangle ownership ranges for the nearby render components. */
	TArray<FSource> Sources;

	/** Combined world-space render geometry for hit matching, with the inspected channel stored in channel UVs. */
	FMeshData Mesh;

	/** Cached wireframe colours indexed by triangle ID in Mesh. */
	TArray<FLinearColor> ShellColors;

	/** Spatial tree referencing Mesh; absent when capture produced no usable triangles. */
	TUniquePtr<FMeshABBTree3> Spatial;

	/** Source static-mesh UV channel used to populate Mesh. */
	int32 UVChannel = INDEX_NONE;

	/** Sources whose capture failed because geometry, the UV channel or GPU buffers were unavailable. */
	int32 MissingMeshes = 0;

	/** Sources still compiling when this capture began; zero outside editor builds. */
	int32 CompilingMeshes = 0;

	/** Set by mesh rebuild notifications to force recapture on the next lookup. */
	bool bDirty = true;

	/** Last cache lookup time from FPlatformTime::Seconds, used for expiry and oldest-entry eviction. */
	double LastUsedTime = 0.0;

	/** Capture start time from FPlatformTime::Seconds, used to throttle retries of missing mesh data. */
	double LastCaptureTime = 0.0;

#if WITH_EDITOR
	/** Mesh rebuild subscriptions owned by this cache and removed before it is destroyed. */
	TArray<TPair<TWeakObjectPtr<UStaticMesh>, FDelegateHandle>> BuildHandles;

	/** Removes raw rebuild callbacks before this cache and its captured data are destroyed. */
	~FSectionCache()
	{
		for (const TPair<TWeakObjectPtr<UStaticMesh>, FDelegateHandle>& Entry : BuildHandles)
		{
			if (UStaticMesh* StaticMesh = Entry.Key.Get())
			{
				StaticMesh->OnPostMeshBuild().Remove(Entry.Value);
			}
		}
	}

	/** Defers recapture until the next viewport lookup after a source mesh finishes rebuilding. */
	void OnMeshBuilt(UStaticMesh*) { bDirty = true; }
#endif
};

/** Reuses or synchronously captures render candidates near CollisionPoint for the collision actor and UV channel.
 * Must run on the game thread. The returned reference remains valid until this cache is invalidated or evicted. */
static FSectionCache& GetSection(TArray<TUniquePtr<FSectionCache>>& Sections, AActor& Actor, int32 UVChannel, const FVector3d& CollisionPoint)
{
	const double Now = FPlatformTime::Seconds();
	// Refresh the candidate list even on cache hits: streaming and camera movement can change nearby render actors independently of collision.
	TArray<FSource> Sources = GatherSources(Actor, CollisionPoint);
	const int32 CacheIndex = Sections.IndexOfByPredicate([&Actor](const TUniquePtr<FSectionCache>& Cache) { return Cache->Actor == &Actor; });

	if (CacheIndex != INDEX_NONE)
	{
		FSectionCache& Cache = *Sections[CacheIndex];

		// Missing GPU resources can become available without a mesh-rebuild event; retry at most once per second.
		const bool bRetryMissing = Cache.MissingMeshes > 0 && Now - Cache.LastCaptureTime > 1.0;
		if (!Cache.bDirty && !bRetryMissing && Cache.UVChannel == UVChannel && Cache.Sources == Sources)
		{
			Cache.LastUsedTime = Now;
			return Cache;
		}

		// Replacing the whole entry also removes rebuild subscriptions and discards the spatial tree referencing its old mesh.
		Sections.RemoveAt(CacheIndex);
	}

	// Bound memory while keeping multiple editor/split-screen views from continually evicting each other's section.
	if (Sections.Num() >= 4)
	{
		int32 OldestIndex = 0;
		for (int32 Index = 1; Index < Sections.Num(); ++Index)
		{
			if (Sections[Index]->LastUsedTime < Sections[OldestIndex]->LastUsedTime)
			{
				OldestIndex = Index;
			}
		}

		Sections.RemoveAt(OldestIndex);
	}

	// The heap allocation keeps the cache address stable for raw rebuild callbacks when the owning array grows or removes entries.
	TUniquePtr<FSectionCache> NewCache = MakeUnique<FSectionCache>();
	FSectionCache& Cache = *NewCache;
	Cache.Actor = &Actor;
	Cache.Sources = MoveTemp(Sources);
	Cache.UVChannel = UVChannel;
	Cache.LastUsedTime = Now;
	Cache.LastCaptureTime = Now;
	Cache.bDirty = false;

#if WITH_EDITOR
	for (const FSource& Source : Cache.Sources)
	{
		if (UStaticMesh* StaticMesh = Source.StaticMesh.Get())
		{
			Cache.CompilingMeshes += StaticMesh->IsCompiling() ? 1 : 0;
			Cache.BuildHandles.Emplace(StaticMesh, StaticMesh->OnPostMeshBuild().AddRaw(&Cache, &FSectionCache::OnMeshBuilt));
		}
	}
#endif

	if (!Cache.Sources.IsEmpty())
	{
		// The game thread waits below, so the source render resources and Cache outlive this command.
		ENQUEUE_RENDER_COMMAND(MeshPartitionUVProbeCapture)([&Cache](FRHICommandListImmediate& RHICmdList)
		{
			for (FSource& Source : Cache.Sources)
			{
				// Record ownership as we append: a combined-mesh hit must map back to exactly one source component for display.
				Source.TriangleRange.X = Cache.Mesh.MaxTriangleID();

				if (!AppendRenderMesh(RHICmdList, Source, Cache.UVChannel, Cache.Mesh))
				{
					++Cache.MissingMeshes;
				}

				Source.TriangleRange.Y = Cache.Mesh.MaxTriangleID();
			}
		});

		FlushRenderingCommands();
	}

	if (Cache.Mesh.TriangleCount() > 0)
	{
		Cache.Spatial = MakeUnique<FMeshABBTree3>(&Cache.Mesh);
		Cache.Spatial->Build();
		Cache.ShellColors = BuildShellColors(Cache.Mesh);
	}

	Sections.Add(MoveTemp(NewCache));

	return Cache;
}
} // namespace UVProbe

FMeshPartitionUVProbe::FMeshPartitionUVProbe()
{
	DrawHandle = UDebugDrawService::Register(TEXT("OnScreenDebug"), FDebugDrawDelegate::CreateRaw(this, &FMeshPartitionUVProbe::Draw));
}

FMeshPartitionUVProbe::~FMeshPartitionUVProbe()
{
	UDebugDrawService::Unregister(DrawHandle);
}

void FMeshPartitionUVProbe::Draw(UCanvas* Canvas, APlayerController* PlayerController)
{
	if (!UVProbe::CVarEnabled.GetValueOnGameThread())
	{
		Sections.Reset();
		return;
	}

	if (!Canvas || !Canvas->SceneView || !Canvas->SceneView->Family || !Canvas->SceneView->Family->Scene)
	{
		return;
	}

	UWorld* World = Canvas->SceneView->Family->Scene->GetWorld();
	if (!World || (World->WorldType != EWorldType::Editor && World->WorldType != EWorldType::PIE && World->WorldType != EWorldType::Game))
	{
		return;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartitionUVProbe);
	// Use wall-clock time for expiry so paused PIE and time dilation do not retain unused captures indefinitely.
	const double Now = FPlatformTime::Seconds();
	Sections.RemoveAll([Now](const TUniquePtr<UVProbe::FSectionCache>& Cache) { return !Cache->Actor.IsValid() || Now - Cache->LastUsedTime > 5.0; });

	// The drawn view supplies the camera in editor, PIE, standalone and debug-camera mode; a player controller is not always available.
	const FSceneView& View = *Canvas->SceneView;
	const FIntRect& ViewRect = View.UnscaledViewRect;
	const FVector2d ScreenCentre = FVector2d(ViewRect.Min) + FVector2d(ViewRect.Size()) * 0.5;
	FVector RayOrigin, RayDirection;
	FSceneView::DeprojectScreenToWorld(ScreenCentre, ViewRect, View.ViewMatrices.GetClipToWorld(), RayOrigin, RayDirection);
	const double TraceDistance = FMath::Max(0.0f, UVProbe::CVarTraceDistance.GetValueOnGameThread());
	FCollisionQueryParams Params(SCENE_QUERY_STAT(MeshPartitionUVProbe), true);

	if (PlayerController)
	{
		Params.AddIgnoredActor(PlayerController->GetPawn().Get());
	}

	FHitResult CollisionHit;
	bool bFoundHit = false;

	// Retrace the same ray after excluding each hidden blocker, preserving nearest-hit ordering among the remaining components.
	for (int32 Attempt = 0; Attempt < 32; ++Attempt)
	{
		if (!World->LineTraceSingleByChannel(CollisionHit, RayOrigin, RayOrigin + RayDirection * TraceDistance, ECC_Visibility, Params))
		{
			break;
		}

		UPrimitiveComponent* HitComponent = CollisionHit.GetComponent();
		AActor* HitActor = CollisionHit.GetActor();

		// Hidden HLOD proxies can retain collision after their source cells load. Terrain collision itself is intentionally hidden.
		if (HitComponent && !HitComponent->IsA<UMeshPartitionCollisionComponent>())
		{
			bool bHidden = !HitComponent->IsVisible();
			if (World->IsGameWorld())
			{
				bHidden |= HitComponent->bHiddenInGame || (HitActor && HitActor->IsHidden());
			}
#if WITH_EDITOR
			else
			{
				// Match editor visibility so a visible blocker is not skipped just because it is hidden in game.
				bHidden = !HitComponent->IsVisibleInEditor() || (HitActor && HitActor->IsHiddenEd());
			}
#endif

			if (bHidden)
			{
				Params.AddIgnoredComponent(HitComponent);
				continue;
			}
		}

		bFoundHit = true;
		break;
	}

	if (!bFoundHit)
	{
		UVProbe::DrawPanel(*Canvas, FMeshData(), UVProbe::FHit(), TEXT("MeshPartition UV probe"), TEXT("No visible collision hit (or too many hidden blockers)"));
		return;
	}

	UPrimitiveComponent* Component = CollisionHit.GetComponent();
	AActor* Actor = CollisionHit.GetActor();
	const bool bTerrainHit = Actor && Component && (Component->IsA<UMeshPartitionCollisionComponent>() || Component->IsA<UMeshPartitionStaticMeshComponent>());
	const FColor HitColor = bTerrainHit ? FColor::Red : FColor(48, 48, 48);

	// A frame-only marker must not accumulate when gameplay is paused or slowed down.
	DrawDebugLine(World, CollisionHit.ImpactPoint, CollisionHit.ImpactPoint + CollisionHit.ImpactNormal * 100.0, HitColor, false, 0.0f, 0, 2.0f);

	if (!bTerrainHit)
	{
		const FString Status = FString::Printf(TEXT("Hit %s (%s); not a MeshPartition section"),
			*GetNameSafe(Actor), *GetNameSafe(Component ? Component->GetClass() : nullptr));
		UVProbe::DrawPanel(*Canvas, FMeshData(), UVProbe::FHit(), TEXT("MeshPartition UV probe"), Status);
		return;
	}

	const int32 UVChannel = FMath::Max(0, UVProbe::CVarUVChannel.GetValueOnGameThread());
	UVProbe::FSectionCache& Cache = UVProbe::GetSection(Sections, *Actor, UVChannel, CollisionHit.ImpactPoint);
	UVProbe::FHit Hit;

	if (Cache.Spatial)
	{
		UVProbe::FindHit(Cache.Mesh, *Cache.Spatial, FRay3d(RayOrigin, RayDirection), CollisionHit.ImpactPoint,
			UVProbe::CVarMatchDistance.GetValueOnGameThread(), Hit);
	}

	// The collision actor may have no render mesh at all; recover the display actor from the matched render triangle's source range.
	AActor* RenderSection = nullptr;
	for (const UVProbe::FSource& Source : Cache.Sources)
	{
		if (Hit.TriangleID >= Source.TriangleRange.X && Hit.TriangleID < Source.TriangleRange.Y)
		{
			if (UMeshPartitionStaticMeshComponent* RenderComponent = Source.Component.Get())
			{
				RenderSection = RenderComponent->GetOwner();
			}

			break;
		}
	}

	// Candidate sections are combined for hit matching only. Display UVs from the matched render section alone.
	TArray<FIntPoint, TInlineAllocator<4>> TriangleRanges;
	bool bNanite = false;

	if (RenderSection)
	{
		for (const UVProbe::FSource& Source : Cache.Sources)
		{
			UMeshPartitionStaticMeshComponent* RenderComponent = Source.Component.Get();
			if (RenderComponent && RenderComponent->GetOwner() == RenderSection)
			{
				TriangleRanges.Add(Source.TriangleRange);
				if (UStaticMesh* StaticMesh = Source.StaticMesh.Get())
				{
					bNanite |= StaticMesh->HasValidNaniteData();
				}
			}
		}
	}

	const FString Title = RenderSection
		? FString::Printf(TEXT("%s | UV %d | %s"), *RenderSection->GetName(), UVChannel, bNanite ? TEXT("Nanite fallback") : TEXT("render mesh"))
		: FString::Printf(TEXT("MeshPartition UV probe | UV %d"), UVChannel);

	// Report the earliest incomplete stage so absent render data is not mistaken for a ray miss or endless mesh compilation.
	FString Status;

	if (Cache.Sources.IsEmpty())
	{
		Status = TEXT("No loaded visible render section near the collision hit");
	}
	else if (Cache.CompilingMeshes > 0)
	{
		Status = FString::Printf(TEXT("Waiting for %d static meshes to compile"), Cache.CompilingMeshes);
	}
	else if (Cache.MissingMeshes > 0)
	{
		Status = FString::Printf(TEXT("Render buffers or UV %d unavailable on %d meshes"), UVChannel, Cache.MissingMeshes);
	}
	else if (!Cache.Spatial)
	{
		Status = TEXT("Render mesh contains no usable triangles");
	}
	else if (Hit.TriangleID == INDEX_NONE)
	{
		Status = TEXT("No render surface within match distance");
	}
	else
	{
		Status = FString::Printf(TEXT("UV %.4f, %.4f | %s"), Hit.UV.X, Hit.UV.Y, Hit.bUsedNearestPoint ? TEXT("nearest surface (approximate)") : TEXT("ray hit"));
	}

	UVProbe::DrawPanel(*Canvas, Cache.Mesh, Hit, Title, Status, Cache.ShellColors, TriangleRanges);
}
}

#endif // UE_ENABLE_DEBUG_DRAWING
