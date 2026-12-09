// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WaterMeshComponent.h"
#include "MaterialDomain.h"
#include "PSOPrecacheParams.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/Material.h"
#include "PhysicsEngine/BodySetup.h"
#include "PSOPrecacheParams.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "WaterBodyComponent.h"
#include "WaterBodyInterface.h"
#include "WaterMeshSceneProxy.h"
#include "WaterModule.h"
#include "WaterSplineInterface.h"
#include "WaterSubsystem.h"
#include "WaterUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WaterMeshComponent)

/** Scalability CVars*/
static TAutoConsoleVariable<int32> CVarWaterMeshLODCountBias(
	TEXT("r.Water.WaterMesh.LODCountBias"), 0,
	TEXT("This value is added to the LOD Count of each Water Mesh Component. Negative values will lower the quality(fewer and larger water tiles at the bottom level of the water quadtree), higher values will increase quality (more and smaller water tiles at the bottom level of the water quadtree)"),
	ECVF_Scalability);

static TAutoConsoleVariable<int32> CVarWaterMeshTessFactorBias(
	TEXT("r.Water.WaterMesh.TessFactorBias"), 0,
	TEXT("This value is added to the tessellation factor of each Mesh Component. Negative values will lower the overall density/resolution or the vertex grid, higher values will increase the density/resolution "),
	ECVF_Scalability);

static TAutoConsoleVariable<float> CVarWaterMeshLODScaleBias(
	TEXT("r.Water.WaterMesh.LODScaleBias"), 0.0f,
	TEXT("This value is added to the LOD Scale of each Mesh Component. Negative values will lower the overall density/resolution or the vertex grid and make the LODs smaller, higher values will increase the density/resolution and make the LODs larger. Smallest value is -0.5. That will make the inner LOD as tight and optimized as possible"),
	ECVF_Scalability);

static TAutoConsoleVariable<int32> CVarWaterMeshMaxDimensionInTiles(
	TEXT("r.Water.WaterMesh.MaxDimensionInTiles"), 256,
	TEXT("Maximum dimension of a water mesh in tiles (max of either X or Y). If a water mesh attempts to generate a quadtree with more than this many tiles in X or Y, it will be biased back below this threshold via the same process as the LODScaleBias (iteratively dividing tile size by 2 until compliance). Having too many tiles can create very large GPU allocations."),
	ECVF_Scalability);

TAutoConsoleVariable<int32> CVarWaterMeshGPUQuadTree(
	TEXT("r.Water.WaterMesh.GPUQuadTree"),
	0,
	TEXT("Builds the water quadtree on the GPU and does indirect draws of water tiles, driven by the GPU."),
	ECVF_RenderThreadSafe
);

// Cap on a zone's half extent in tiles per axis; its power-of-two round-up still fits an int32.
// An overflow guard only; r.Water.WaterMesh.MaxDimensionInTiles is the size budget.
static constexpr int32 WaterMeshMaxHalfExtentInTiles = 1 << 30;

/** Debug CVars */ 
static TAutoConsoleVariable<int32> CVarWaterMeshShowTileGenerationGeometry(
	TEXT("r.Water.WaterMesh.ShowTileGenerationGeometry"),
	0,
	TEXT("This debug option will display the geometry used for intersecting the water grid and generating tiles"),
	ECVF_Default
);

static TAutoConsoleVariable<int32> CVarWaterMeshForceRebuildMeshPerFrame(
	TEXT("r.Water.WaterMesh.ForceRebuildMeshPerFrame"),
	0,
	TEXT("Force rebuilding the entire mesh each frame"),
	ECVF_Default
);

TAutoConsoleVariable<int32> CVarWaterMeshEnabled(
	TEXT("r.Water.WaterMesh.Enabled"),
	1,
	TEXT("If the water mesh is enabled or disabled. This affects both rendering and the water tile generation"),
	ECVF_RenderThreadSafe
);

extern TAutoConsoleVariable<float> CVarWaterSplineResampleMaxDistance;


// ----------------------------------------------------------------------------------

UWaterMeshComponent::UWaterMeshComponent()
{
	bAutoActivate = true;
	bHasPerInstanceHitProxies = true;

	SetMobility(EComponentMobility::Static);
}

void UWaterMeshComponent::PostLoad()
{
	Super::PostLoad();
}

void UWaterMeshComponent::CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams)
{
	const FVertexFactoryType* WaterVertexFactoryNonIndirectType = GetWaterVertexFactoryType(/*bWithWaterSelectionSupport = */ false, EWaterVertexFactoryDrawMode::NonIndirect);
	const FVertexFactoryType* WaterVertexFactoryIndirectType = GetWaterVertexFactoryType(/*bWithWaterSelectionSupport = */ false, EWaterVertexFactoryDrawMode::Indirect);
	const FVertexFactoryType* WaterVertexFactoryIndirectISRType = GetWaterVertexFactoryType(/*bWithWaterSelectionSupport = */ false, EWaterVertexFactoryDrawMode::IndirectInstancedStereo);
	if (FarDistanceMaterial)
	{
		FMaterialInterfacePSOPrecacheParams& ComponentParams = OutParams[OutParams.AddDefaulted()];
		ComponentParams.Priority = EPSOPrecachePriority::High;
		ComponentParams.MaterialInterface = FarDistanceMaterial;
		ComponentParams.VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(WaterVertexFactoryNonIndirectType));
		ComponentParams.PSOPrecacheParams = BasePrecachePSOParams;
	}
	for (UMaterialInterface* MaterialInterface : UsedMaterials)
	{
		if (MaterialInterface)
		{
			FMaterialInterfacePSOPrecacheParams& ComponentParams = OutParams[OutParams.AddDefaulted()];
			ComponentParams.Priority = EPSOPrecachePriority::High;
			ComponentParams.MaterialInterface = MaterialInterface;
			ComponentParams.VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(WaterVertexFactoryNonIndirectType));
			ComponentParams.VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(WaterVertexFactoryIndirectType));
			ComponentParams.VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(WaterVertexFactoryIndirectISRType));
			ComponentParams.PSOPrecacheParams = BasePrecachePSOParams;
		}
	}
}

void UWaterMeshComponent::PostInitProperties()
{
	Super::PostInitProperties();

	UpdateBounds();
	MarkRenderTransformDirty();
}

FPrimitiveSceneProxy* UWaterMeshComponent::CreateSceneProxy()
{
	// Early out
	if (!bIsEnabled)
	{
		return nullptr;
	}
	
	if (CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority::Highest) && GetPSOPrecacheProxyCreationStrategy() != EPSOPrecacheProxyCreationStrategy::AlwaysCreate)
	{
		UE_LOGF(LogWater, Verbose, "Skipping CreateSceneProxy for UWaterMeshComponent %ls (Its PSOs are still compiling)", *GetFullName());
		return nullptr;
	}

	return new FWaterMeshSceneProxy(this);
}

void UWaterMeshComponent::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	for (UMaterialInterface* Mat : UsedMaterials)
	{
		if (Mat)
		{
			OutMaterials.Add(Mat);
		}
	}
}

void UWaterMeshComponent::SetMaterial(int32 ElementIndex, UMaterialInterface* Material)
{
	UE_LOGF(LogWater, Warning, "SetMaterial is not compatible with UWaterMeshComponent since all materials on this component are auto-populated from the Water Bodies contained within it.");
}

#if WITH_EDITOR

bool UWaterMeshComponent::ShouldRenderSelected() const
{
	if (bSelectable)
	{
		bool bShouldRender = Super::ShouldRenderSelected();
		if (!bShouldRender)
		{
			if (IWaterZoneInterface* WaterZone = GetWaterZoneInterface())
			{
				WaterZone->ForEachWaterBody([&bShouldRender](IWaterBodyInterface* WaterBody)
				{
					check(WaterBody);
					bShouldRender |= WaterBody->ShouldRenderWaterBodySelected();

					// Stop iterating over water bodies by returning false as soon as one body says it should be "render selected" :
					return !bShouldRender;
				});
			}
		}

		return bShouldRender;
	}
	return false;
}

#endif // WITH_EDITOR

// Deprecated 5.7
FMaterialRelevance UWaterMeshComponent::GetWaterMaterialRelevance(ERHIFeatureLevel::Type InFeatureLevel) const
{
	return GetWaterMaterialRelevance(GetFeatureLevelShaderPlatform_Checked(InFeatureLevel));
}

FMaterialRelevance UWaterMeshComponent::GetWaterMaterialRelevance(EShaderPlatform InShaderPlatform) const
{
	// Combine the material relevance for all materials.
	FMaterialRelevance Result;
	for (UMaterialInterface* Mat : UsedMaterials)
	{
		Result |= Mat->GetRelevance_Concurrent(InShaderPlatform);
	}

	return Result;
}

FVector2D UWaterMeshComponent::GetGlobalWaterMeshCenter() const
{
	const float LODCountBiasFactor = FMath::Pow(2.0f, (float)CVarWaterMeshLODCountBias.GetValueOnGameThread());
	const float EffectiveTileSize = TileSize / LODCountBiasFactor;
	FVector2D Result = FVector2D(FMath::GridSnap<FVector::FReal>(GetComponentLocation().X, EffectiveTileSize), FMath::GridSnap<FVector::FReal>(GetComponentLocation().Y, EffectiveTileSize));
	return Result;
}

IWaterZoneInterface* UWaterMeshComponent::GetWaterZoneInterface() const
{
	return Cast<IWaterZoneInterface>(GetOwner());
}

bool UWaterMeshComponent::IsLocalOnlyTessellationEnabled() const
{
	if (const IWaterZoneInterface* WaterZone = GetWaterZoneInterface())
	{
		return WaterZone->IsLocalOnlyTessellationEnabled();
	}
	return false;
}

void UWaterMeshComponent::SetTileSize(float NewTileSize)
{
	TileSize = NewTileSize;
	MarkWaterMeshGridDirty();
	MarkRenderStateDirty();
}

FIntPoint UWaterMeshComponent::GetExtentInTiles() const
{
	if (const IWaterZoneInterface* WaterZone = GetWaterZoneInterface(); ensureMsgf(WaterZone != nullptr, TEXT("WaterMeshComponent has no owning IWaterZoneInterface. This is not supported!")))
	{
		const double MeshTileSize = TileSize;
		const FVector2D ZoneHalfExtent = FVector2D(WaterZone->GetDynamicWaterInfoExtent()) / 2.0;
		const double MaxHalfExtentInTiles = (double)WaterMeshMaxHalfExtentInTiles;
		// Divided per axis; FVector2D / double multiplies by a reciprocal that can land an exact multiple one tile low.
		// NaN, inf and a tile size <= 0 go to -1 so the clamp gives 1; Clamp alone would turn NaN into the max.
		const FVector2D Ratio = MeshTileSize > 0.0
			? FVector2D(ZoneHalfExtent.X / MeshTileSize, ZoneHalfExtent.Y / MeshTileSize) : FVector2D(-1.0, -1.0);
		const double TilesX = FMath::IsFinite(Ratio.X) ? Ratio.X : -1.0;
		const double TilesY = FMath::IsFinite(Ratio.Y) ? Ratio.Y : -1.0;
		const int32 HalfExtentInTilesX = (int32)FMath::RoundUpToPowerOfTwo((uint32)FMath::Clamp(TilesX, 1.0, MaxHalfExtentInTiles));
		const int32 HalfExtentInTilesY = (int32)FMath::RoundUpToPowerOfTwo((uint32)FMath::Clamp(TilesY, 1.0, MaxHalfExtentInTiles));
		const FIntPoint HalfExtentInTiles = FIntPoint(HalfExtentInTilesX, HalfExtentInTilesY);

		// QuadTreeResolution caches the resolution so it is clearly visible to the user in the details panel. It represents the full extent rather than the half extent
		QuadTreeResolution = FIntPoint(FMath::Min(HalfExtentInTilesX, MAX_int32 / 2) * 2,
			FMath::Min(HalfExtentInTilesY, MAX_int32 / 2) * 2);

		return HalfExtentInTiles;
	}

	return FIntPoint(1, 1);
}

FBoxSphereBounds UWaterMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	FBox NewBounds = FBox(ForceInit);
	
	// With the water quadtree building moved into the scene proxy, the scene proxy is free to create quadtree(s) anywhere within the water zone.
	// To ensure that the scene proxy isn't frustum culled, we need to be conservative and use the water zone bounds instead. The quadtree does
	// fine grained frustum culling internally anyways, so this shouldn't be a performance issue.
	if (const IWaterZoneInterface* WaterZone = GetWaterZoneInterface())
	{
		NewBounds = WaterZone->GetZoneBounds();
	}
	
	// Add the far distance to the bounds if it's valid
	if (FarDistanceMaterial)
	{
		NewBounds = NewBounds.ExpandBy(FVector(FarDistanceMeshExtent, FarDistanceMeshExtent, 0.0f));
	}

	// Zone bounds are already world-space. Preserve them exactly for rendering; honor other requested transforms for local and input bounds.
	const FTransform& ComponentTransform = GetComponentTransform();
	if (LocalToWorld.Equals(ComponentTransform, 0.0))
	{
		return NewBounds;
	}

	return NewBounds.TransformBy(ComponentTransform.ToInverseMatrixWithScale() * LocalToWorld.ToMatrixWithScale());
}

static bool IsMaterialUsedWithWater(const UMaterialInterface* InMaterial)
{
	return (InMaterial && InMaterial->CheckMaterialUsage_Concurrent(EMaterialUsage::MATUSAGE_Water));
}

void UWaterMeshComponent::RebuildWaterMesh(float InTileSize, const FIntPoint& InExtentInTiles)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UWaterMeshComponent::RebuildWaterMesh);

	IWaterZoneInterface* WaterZone = GetWaterZoneInterface();
	if (!ensure(WaterZone != nullptr))
	{
		return;
	}

	bool bAnyWaterMeshesNotReady = false;
	const bool bIsGPUQuadTree = CVarWaterMeshGPUQuadTree.GetValueOnGameThread() != 0;
	
	UMaterialInterface* FarDistanceMaterialInterface = IsMaterialUsedWithWater(FarDistanceMaterial) ? FarDistanceMaterial.Get() : nullptr;
	WaterQuadTreeBuilder.Init(WaterZone->GetZoneBounds2D(), InExtentInTiles, InTileSize, FarDistanceMaterialInterface, FarDistanceMeshExtent, FarDistanceMeshHeightWithoutOcean, bUseFarMeshWithoutOcean, bIsGPUQuadTree);

	UsedMaterials.Empty();

	bool bUsesFarDistanceMaterial = bUseFarMeshWithoutOcean;

	WaterZone->ForEachWaterBody([&](IWaterBodyInterface* WaterBodyInterface) -> bool
	{
		check(WaterBodyInterface);
		const UWaterBodyComponent* BodyComp = Cast<UWaterBodyComponent>(WaterBodyInterface);
		AActor* Actor = BodyComp ? BodyComp->GetOwner() : Cast<AActor>(WaterBodyInterface);

		// Skip invisible water bodies
		if (!WaterBodyInterface->ShouldRenderWaterBody() || !WaterBodyInterface->AffectsWaterMesh())
		{
			return true;
		}

		bool bIsMeshCompiling = false;
		FStaticMeshRenderData* StaticMeshRenderData = WaterBodyInterface->GetWaterInfoMeshRenderData(bIsMeshCompiling);
		bAnyWaterMeshesNotReady |= bIsMeshCompiling;
		if (!StaticMeshRenderData)
		{
			return true;
		}

		bUsesFarDistanceMaterial = bUsesFarDistanceMaterial || (WaterBodyInterface->GetWaterBodyType() == EWaterBodyType::Ocean);

		auto GetMaterialInterface = [&](UMaterialInstanceDynamic* MID, bool bUseFallback) -> UMaterialInterface*
		{
			UMaterialInterface* MaterialInterface = nullptr;
			if (!MID || !IsMaterialUsedWithWater(MID))
			{
				MaterialInterface = bUseFallback ? UMaterial::GetDefaultMaterial(MD_Surface) : nullptr;
			}
			else
			{
				MaterialInterface = MID;
			}
			if (MaterialInterface)
			{
				UsedMaterials.Add(MaterialInterface);
				return MaterialInterface;
			}
			return nullptr;
		};

		const bool bIsRiver = WaterBodyInterface->GetWaterBodyType() == EWaterBodyType::River;

		FWaterQuadTreeBuilder::FWaterBody WaterBody = {};
		WaterBody.Material = GetMaterialInterface(WaterBodyInterface->GetWaterMaterialInstance(), false);
		WaterBody.RiverToLakeMaterial = bIsRiver ? GetMaterialInterface(WaterBodyInterface->GetRiverToLakeTransitionMaterialInstance(), false) : nullptr;
		WaterBody.RiverToOceanMaterial = bIsRiver ? GetMaterialInterface(WaterBodyInterface->GetRiverToOceanTransitionMaterialInstance(), false) : nullptr;
		WaterBody.StaticMeshRenderData = StaticMeshRenderData;
		WaterBody.LocalToWorld = WaterBodyInterface->GetWaterBodyTransform();
		WaterBody.Bounds = WaterBodyInterface->GetWaterBodyBounds();
		WaterBody.OverlapMaterialPriority = WaterBodyInterface->GetOverlapMaterialPriority();
		WaterBody.Type = WaterBodyInterface->GetWaterBodyType();
		WaterBody.WaterBodyIndex = WaterBodyInterface->GetWaterBodyIndex();
		WaterBody.SurfaceBaseHeight = WaterBodyInterface->GetWaterBodyLocation().Z;
		WaterBody.MaxWaveHeight = WaterBodyInterface->GetMaxWaveHeight();
#if WITH_WATER_SELECTION_SUPPORT
		WaterBody.HitProxy = WaterBodyInterface->CreateWaterBodyHitProxy();
		WaterBody.bWaterBodySelected = WaterBodyInterface->IsWaterBodySelected();
#endif // WITH_WATER_SELECTION_SUPPORT

		if (!bIsGPUQuadTree)
		{
			switch (WaterBody.Type)
			{
			case EWaterBodyType::River:
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(River);

				TArray<FBox, TInlineAllocator<16>> Boxes;
				TArray<UPrimitiveComponent*> CollisionComponents = WaterBodyInterface->GetCollisionComponents();
				for (UPrimitiveComponent* Comp : CollisionComponents)
				{
					if (UBodySetup* BodySetup = (Comp != nullptr) ? Comp->GetBodySetup() : nullptr)
					{
						// Go through all sub shapes on the bodysetup to get a tight fit along water body
						for (const FKConvexElem& ConvElem : BodySetup->AggGeom.ConvexElems)
						{
							TRACE_CPUPROFILER_EVENT_SCOPE(Add);

							FBox SubBox = ConvElem.ElemBox.TransformBy(Comp->GetComponentTransform().ToMatrixWithScale());
							SubBox.Max.Z += WaterBodyInterface->GetMaxWaveHeight();

							Boxes.Add(SubBox);
						}
					}
					else
					{
						// fallback on global AABB: 
						FBox Box(ForceInit);
						if (Actor != nullptr)
						{
							FVector Center;
							FVector Extent;
							Actor->GetActorBounds(false, Center, Extent);
							Box = FBox::BuildAABB(Center, Extent);
						}
						else
						{
							Box = WaterBodyInterface->GetWaterBodyBounds().GetBox();
						}
						Box.Max.Z += WaterBodyInterface->GetMaxWaveHeight();
						Boxes.Add(Box);
					}
				}
				
				for (const FBox& Box : Boxes)
				{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
					if (!!CVarWaterMeshShowTileGenerationGeometry.GetValueOnGameThread())
					{
						DrawDebugBox(GetWorld(), Box.GetCenter(), Box.GetExtent(), FColor::Red);
					}
#endif
				}
				WaterBody.RiverBoxes = Boxes;
				break;
			}
			case EWaterBodyType::Lake:
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(Lake);

				const IWaterSpline* WaterSpline = WaterBodyInterface->GetWaterSplineInterface();
				if (WaterSpline == nullptr)
				{
					return true;
				}
				const int32 NumOriginalSplinePoints = WaterSpline->GetNumberOfSplinePoints();

				FBox LakeBounds = Actor ? Actor->GetComponentsBoundingBox(/* bNonColliding = */true) : WaterBodyInterface->GetWaterBodyBounds().GetBox();
				LakeBounds.Max.Z += WaterBodyInterface->GetMaxWaveHeight();

				// Skip lakes with less than 3 spline points
				if (NumOriginalSplinePoints < 3)
				{
					return true;
				}

				TArray<TArray<FVector2D>> PolygonBatches;
				// Reuse the convex hulls generated for the physics shape because the work has already been done, but we can fallback to a simple spline evaluation method in case there's no physics:
				bool bUseFallbackMethod = true;

				TArray<UPrimitiveComponent*> CollisionComponents = WaterBodyInterface->GetCollisionComponents();
				if (CollisionComponents.Num() > 0)
				{
					UPrimitiveComponent* Comp = CollisionComponents[0];
					if (UBodySetup* BodySetup = (Comp != nullptr) ? Comp->GetBodySetup() : nullptr)
					{
						FTransform CompTransform = Comp->GetComponentTransform();
						// Go through all sub shapes on the bodysetup to get a tight fit along water body
						for (const FKConvexElem& ConvElem : BodySetup->AggGeom.ConvexElems)
						{
							TRACE_CPUPROFILER_EVENT_SCOPE(Add);

							// Vertex data contains the bottom vertices first, then the top ones :
							int32 TotalNumVertices = ConvElem.VertexData.Num();
							check(TotalNumVertices % 2 == 0);
							int32 NumVertices = TotalNumVertices / 2;
							if (NumVertices > 0)
							{
								bUseFallbackMethod = false;

								// Because the physics shape is made of multiple convex hulls, we cannot simply add their vertices to one big list but have to have 1 batch of polygons per convex hull
								TArray<FVector2D>& Polygon = PolygonBatches.Emplace_GetRef();
								Polygon.SetNum(NumVertices);
								for (int32 i = 0; i < NumVertices; ++i)
								{
									// Gather the top vertices :
									Polygon[i] = FVector2D(CompTransform.TransformPosition(ConvElem.VertexData[NumVertices + i]));
								}
							}
						}
					}
				}

				if (bUseFallbackMethod)
				{
					TArray<FVector> PolyLineVertices;
					WaterSpline->ConvertSplineToPolyLine(ESplineCoordinateSpace::World, FMath::Square(CVarWaterSplineResampleMaxDistance.GetValueOnGameThread()), PolyLineVertices);

					TArray<FVector2D>& Polygon = PolygonBatches.Emplace_GetRef();
					Polygon.Reserve(PolyLineVertices.Num());
					Algo::Transform(PolyLineVertices, Polygon, [](const FVector& Vertex) { return FVector2D(Vertex); });
				}

				for (const TArray<FVector2D>& Polygon : PolygonBatches)
				{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
					if (!!CVarWaterMeshShowTileGenerationGeometry.GetValueOnGameThread())
					{
						float Z = WaterSpline->GetLocationAtDistanceAlongSpline(0.0f, ESplineCoordinateSpace::World).Z;
						int32 NumVertices = Polygon.Num();
						for (int32 i = 0; i < NumVertices; i++)
						{
							const FVector2D& Point0 = Polygon[i];
							const FVector2D& Point1 = Polygon[(i + 1) % NumVertices];
							DrawDebugLine(GetWorld(), FVector(Point0.X, Point0.Y, Z), FVector(Point1.X, Point1.Y, Z), FColor::Green);
						}
					}
#endif // !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
				}

				WaterBody.PolygonBounds = LakeBounds;
				WaterBody.PolygonBatches = MoveTemp(PolygonBatches);

				break;
			}
			case EWaterBodyType::Ocean:
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(Ocean);

				const IWaterSpline* WaterSpline = WaterBodyInterface->GetWaterSplineInterface();
				if (WaterSpline == nullptr)
				{
					return true;
				}
				const int32 NumOriginalSplinePoints = WaterSpline->GetNumberOfSplinePoints();

				// Skip oceans with less than 3 spline points
				if (NumOriginalSplinePoints < 3)
				{
					return true;
				}

				TArray<FVector2D> Polygon;

				TArray<FVector> PolyLineVertices;
				WaterSpline->ConvertSplineToPolyLine(ESplineCoordinateSpace::World, FMath::Square(CVarWaterSplineResampleMaxDistance.GetValueOnGameThread()), PolyLineVertices);

				Polygon.Reserve(PolyLineVertices.Num());
				Algo::Transform(PolyLineVertices, Polygon, [](const FVector& Vertex) { return FVector2D(Vertex); });

				FBox OceanBounds = WaterBodyInterface->GetWaterBodyBounds().GetBox();
				OceanBounds.Max.Z += WaterBodyInterface->GetMaxWaveHeight();

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
				if (!!CVarWaterMeshShowTileGenerationGeometry.GetValueOnGameThread())
				{
					float Z = WaterSpline->GetLocationAtDistanceAlongSpline(0.0f, ESplineCoordinateSpace::World).Z;
					int32 NumVertices = Polygon.Num();
					for (int32 i = 0; i < NumVertices; i++)
					{
						const FVector2D& Point0 = Polygon[i];
						const FVector2D& Point1 = Polygon[(i + 1) % NumVertices];
						DrawDebugLine(GetWorld(), FVector(Point0.X, Point0.Y, Z), FVector(Point1.X, Point1.Y, Z), FColor::Blue);
					}

					DrawDebugBox(GetWorld(), OceanBounds.GetCenter(), OceanBounds.GetExtent(), FColor::Blue);
				}
#endif //!(UE_BUILD_SHIPPING || UE_BUILD_TEST)

				WaterBody.PolygonBounds = OceanBounds;
				WaterBody.PolygonBatches.Add(MoveTemp(Polygon));

				break;
			}
			case EWaterBodyType::Transition:
				// Transitions dont require rendering
				break;
			default:
				ensureMsgf(false, TEXT("This water body type is not implemented and will not produce any water tiles. "));
			}
		}

		WaterQuadTreeBuilder.AddWaterBody(MoveTemp(WaterBody));

		return true;
	});

	if (bUsesFarDistanceMaterial && FarDistanceMaterialInterface && (FarDistanceMeshExtent > 0.0f))
	{
		UsedMaterials.Add(FarDistanceMaterial);
	}

	MarkRenderStateDirty();

	// Force another rebuild next frame if water body meshes are still compiling
	if (bIsGPUQuadTree && bAnyWaterMeshesNotReady)
	{
		bNeedsRebuild = true;
	}
}

void UWaterMeshComponent::Update()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UWaterMeshComponent::Update);
	bIsEnabled = FWaterUtils::IsWaterMeshEnabled(/*bIsRenderThread = */false) && FApp::CanEverRender();

	// Early out
	if (!bIsEnabled)
	{
		return;
	}

	const int32 NewLODCountBias = CVarWaterMeshLODCountBias.GetValueOnGameThread();
	const int32 NewTessFactorBias = CVarWaterMeshTessFactorBias.GetValueOnGameThread();
	const float NewLODScaleBias = CVarWaterMeshLODScaleBias.GetValueOnGameThread();
	if (bNeedsRebuild 
		|| !!CVarWaterMeshShowTileGenerationGeometry.GetValueOnGameThread() 
		|| !!CVarWaterMeshForceRebuildMeshPerFrame.GetValueOnGameThread() 
		|| (NewLODCountBias != LODCountBiasScalability)
		|| (NewTessFactorBias != TessFactorBiasScalability) 
		|| (NewLODScaleBias != LODScaleBiasScalability))
	{
		LODCountBiasScalability = NewLODCountBias;
		TessFactorBiasScalability = NewTessFactorBias;
		LODScaleBiasScalability = NewLODScaleBias;
		const FIntPoint ExtentInTiles = GetExtentInTiles();

		const int32 MaxDimensionInTiles = CVarWaterMeshMaxDimensionInTiles.GetValueOnGameThread();

		int32 Bias = 0;
		float LODCountBiasFactor;
		do
		{
			LODCountBiasFactor = FMath::Pow(2.0f, (float)LODCountBiasScalability - Bias);
		}
		// Cap the loop at 100 iterations in case users input a bad MaxExtentInTiles.
		// note: the shortcircuiting of the increment of bias in this condition evaluation is import for detecting if the loop falls through or was executed.
		while (ExtentInTiles.GetMax() * LODCountBiasFactor > MaxDimensionInTiles && ++Bias < 100);

		if (Bias != 0)
		{
			UE_LOGF(LogWater, Warning, "Width of water quad tree tiles (%d) for Water Mesh Component (%ls) has exceeded the cap for this platform (%d). Tile sizes have been biased by a factor of %.2f to prevent exceeding the cap. If a high tile count is intended by the user, the scalability cvar `r.Water.WaterMesh.MaxWidthInTiles` should be adjusted accordingly.", ExtentInTiles.GetMax(), *GetPathName(), MaxDimensionInTiles, LODCountBiasFactor);
		}

		RebuildWaterMesh(TileSize / LODCountBiasFactor, FIntPoint(FMath::CeilToInt(ExtentInTiles.X * LODCountBiasFactor), FMath::CeilToInt(ExtentInTiles.Y * LODCountBiasFactor)));
		PrecachePSOs();
		bNeedsRebuild = false;
	}
}

#if WITH_EDITOR
void UWaterMeshComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	FProperty* PropertyThatChanged = PropertyChangedEvent.MemberProperty;
	if (PropertyThatChanged)
	{
		const FName PropertyName = PropertyThatChanged->GetFName();

		// Properties that needs the scene proxy to be rebuilt
		if (PropertyName == GET_MEMBER_NAME_CHECKED(UWaterMeshComponent, LODScale)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UWaterMeshComponent, TessellationFactor)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UWaterMeshComponent, TileSize)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UWaterMeshComponent, ForceCollapseDensityLevel)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UWaterMeshComponent, FarDistanceMaterial)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UWaterMeshComponent, FarDistanceMeshExtent)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UWaterMeshComponent, FarDistanceMeshHeightWithoutOcean)
			|| PropertyName == GET_MEMBER_NAME_CHECKED(UWaterMeshComponent, bUseFarMeshWithoutOcean))
		{
			MarkWaterMeshGridDirty();
			MarkRenderStateDirty();
		}
	}
}
#endif

