// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionPreviewComponents.h"

#include "PrimitiveSceneProxy.h"
#include "DynamicMeshBuilder.h"
#include "SceneInterface.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "SceneView.h"
#include "Engine/Engine.h"
#include "MaterialShared.h"
#include "Materials/MaterialRenderProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "MaterialCache/MaterialCache.h"
#include "MaterialCache/MaterialCacheVirtualTexture.h"
#include "ProfilingDebugging/ScopedTimers.h"
#include "MeshPartitionEditorModule.h"

#if RHI_RAYTRACING
#include "RayTracingInstance.h"
#endif // RHI_RAYTRACING

#include "MaterialCachedData.h"
#include "MeshPartitionMeshData.h"

namespace UE::MeshPartition
{
static TAutoConsoleVariable<bool> CVarCustomMeshGeneratePhysics(TEXT("MegaMesh.Preview.CustomPreviewMeshGeneratePhysics"),
	true,
	TEXT("Generate physics data for Mesh Terrain preview meshes, to aid editor interaction."));

static TAutoConsoleVariable<bool> CVarCustomMeshAsyncPhysics(TEXT("MegaMesh.Preview.CustomPreviewMeshAsyncPhysics"),
	true, 
	TEXT("Allow async generation of physics data for Mesh Terrain preview meshes."));

HHitProxy* UStaticMeshPreviewComponent::CreateMeshHitProxy(int32 SectionIndex, int32 MaterialIndex) const
{
	return new MeshPartition::HPreviewProxy(this);
}

UPreviewMeshComponent::UPreviewMeshComponent()
{
	MeshData = MakeShared<const FMeshData>();
}

void UPreviewMeshComponent::GetResourceSizeEx(FResourceSizeEx& Size)
{
	Super::GetResourceSizeEx(Size);

	Size.AddDedicatedSystemMemoryBytes(MeshData ? MeshData->GetByteCount() : 0);
}

void UPreviewMeshComponent::SetMeshData(TSharedRef<const MeshPartition::FMeshData> InMeshData)
{
	MeshData = InMeshData;
	
	MarkRenderStateDirty();
	UpdateBounds();
	{
		double Time = 0.0;
		FDurationTimer Timer(Time);
		Timer.Start();

		RebuildPhysicsData();

		Timer.Stop();
		UE_LOG(LogMegaMeshEditor, Verbose, TEXT("UPreviewMeshComponent::SetMeshData created physics state in %.2f seconds"), Time);
	}
}

void UPreviewMeshComponent::SetMeshData(FMeshData&& InMeshData)
{
	SetMeshData(MakeShared<const FMeshData>(MoveTemp(InMeshData)));
}

FBoxSphereBounds UPreviewMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	FBox Result;

	for (int VertexID : MeshData->VertexIndicesItr())
	{
		Result += MeshData->GetVertex(VertexID);
	}
	if (!Result.IsValid)
	{
		// If bbox is empty, set a very small bbox to avoid log spam/etc in other engine systems.
		// The check used is generally IsNearlyZero(), which defaults to KINDA_SMALL_NUMBER, so set 
		// a slightly larger box here to be above that threshold
		constexpr double Extent = (double)(KINDA_SMALL_NUMBER + SMALL_NUMBER);
		Result = FBox(FVector(-Extent), FVector(Extent));
	}
	return FBoxSphereBounds(Result).TransformBy(LocalToWorld);
}

void UPreviewMeshComponent::OnRegister()
{
	Super::OnRegister();
}

void UPreviewMeshComponent::OnUnregister()
{
	Super::OnUnregister();

	for (TObjectPtr VirtualTexture : MaterialCacheTextures)
	{
		VirtualTexture->Unregister();
	}

	MaterialCacheTextures.Empty();

	AbortPendingPhysicsCook();
}

void UPreviewMeshComponent::RebuildPhysicsData()
{
	if (AsyncBodySetup)
	{
		AsyncBodySetup->AbortPhysicsMeshAsyncCreation();
		AsyncBodySetup = nullptr;
	}

	if (!CVarCustomMeshAsyncPhysics.GetValueOnGameThread() || !CVarCustomMeshGeneratePhysics.GetValueOnGameThread() ||
		!MeshData.IsValid() || MeshData->VertexCount() <= 0)
	{
		MeshBodySetup = nullptr;
		// Generate synchronously
		RecreatePhysicsState();
		return;
	}

	AsyncBodySetup = CreateBodySetupHelper();
	UE_LOG(LogMegaMeshEditor, Verbose, TEXT("UPreviewMeshComponent::RebuildPhysicsData enqueuing async physics generation.  guid=%s"), *AsyncBodySetup->BodySetupGuid.ToString());

	AsyncBodySetup->CreatePhysicsMeshesAsync(FOnAsyncPhysicsCookFinished::CreateUObject(this, &UPreviewMeshComponent::FinishPhysicsAsyncCook, AsyncBodySetup.Get()));
}

void UPreviewMeshComponent::FinishPhysicsAsyncCook(bool bSuccess, UBodySetup* FinishedBodySetup)
{
	if (FinishedBodySetup != AsyncBodySetup)
	{
		UE_LOG(LogMegaMeshEditor, Display, TEXT("UPreviewMeshComponent::FinishPhysicsAsyncCook discarding cancelled UBodySetup generation.  guid=%s"), *FinishedBodySetup->BodySetupGuid.ToString());
		return;
	}

	// Received the UBodySetup containing the cooked physics data.  Apply it.
	UE_LOG(LogMegaMeshEditor, Verbose, TEXT("UPreviewMeshComponent::FinishPhysicsAsyncCook applying new UBodySetup.  guid=%s"), *FinishedBodySetup->BodySetupGuid.ToString());
	MeshBodySetup = FinishedBodySetup;
	AsyncBodySetup = nullptr;

	RecreatePhysicsState();
}

void UPreviewMeshComponent::AbortPendingPhysicsCook()
{
	if (AsyncBodySetup)
	{
		UE_LOG(LogMegaMeshEditor, Display, TEXT("UPreviewMeshComponent::AbortPendingPhysicsCook aborting stale UBodySetup generation.  guid=%s"), *AsyncBodySetup->BodySetupGuid.ToString());
		AsyncBodySetup->AbortPhysicsMeshAsyncCreation();
		AsyncBodySetup = nullptr;
	}
}

UBodySetup* UPreviewMeshComponent::GetBodySetup()
{
	if (!MeshBodySetup)
	{
		MeshBodySetup = CreateBodySetupHelper();
	}

	return MeshBodySetup;
}

UBodySetup* UPreviewMeshComponent::CreateBodySetupHelper()
{
	UBodySetup* NewBodySetup = NewObject<UBodySetup>(this, NAME_None, RF_NoFlags);
	NewBodySetup->BodySetupGuid = FGuid::NewGuid();

	NewBodySetup->bGenerateMirroredCollision = false;
	NewBodySetup->bDoubleSidedGeometry = true;
	NewBodySetup->CollisionTraceFlag = CTF_UseComplexAsSimple;

	NewBodySetup->DefaultInstance.SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	NewBodySetup->bSupportUVsAndFaceRemap = false;

	return NewBodySetup;
}

bool UPreviewMeshComponent::GetPhysicsTriMeshData(struct FTriMeshCollisionData* CollisionData, bool InUseAllTriData)
{
	if (MeshData.IsValid() && CVarCustomMeshGeneratePhysics.GetValueOnGameThread())
	{
		return MeshData->ConvertToTriMeshCollisionData(CollisionData);
	}
	return false; 
}

bool UPreviewMeshComponent::ContainsPhysicsTriMeshData(bool /*InUseAllTriData*/) const
{
	return CVarCustomMeshGeneratePhysics.GetValueOnGameThread() && MeshData.IsValid() && MeshData->VertexCount() > 0;
}

bool UPreviewMeshComponent::GetTriMeshSizeEstimates(struct FTriMeshCollisionDataEstimates& OutTriMeshEstimates, bool /*InUseAllTriData*/) const
{
	if (MeshData.IsValid())
	{
		OutTriMeshEstimates.VerticeCount = MeshData->VertexCount();
	}
	else
	{
		OutTriMeshEstimates.VerticeCount = 0;
	}
	return true;
}

void UPreviewMeshComponent::GetMeshId(FString& OutMeshId)
{
	// This is the opportunity to mark the physics inputs with an ID for ddc to cache the physics body.
}

UMaterialCacheVirtualTexture* GetMaterialCacheVirtualTexture(MeshPartition::UPreviewMeshComponent* Component, FGuid TagGuid)
{
	// Linear search
	for (TObjectPtr MaterialCacheVirtualTexture : Component->MaterialCacheTextures)
	{
		UMaterialCacheVirtualTextureTag* TagHandle = MaterialCacheVirtualTexture->Tag.Get();
		if ((TagHandle ? TagHandle->Guid : FGuid()) == TagGuid)
		{
			return MaterialCacheVirtualTexture;
		}
	}

	return nullptr;
}

void UPreviewMeshComponent::SetMaterial(int32 ElementIndex, UMaterialInterface* Material)
{
	Super::SetMaterial(ElementIndex, Material);

	if (!ensure(Material != nullptr))
	{
		return;
	}

	const FMaterialCachedExpressionData& ExpressionData = Material->GetCachedExpressionData();

	for (TObjectPtr Tag : ExpressionData.MaterialCacheTags)
	{
		// May already have the tag
		UMaterialCacheVirtualTextureTag* TagHandle = Tag.Get();
		if (GetMaterialCacheVirtualTexture(this, TagHandle ? TagHandle->Guid : FGuid()))
		{
			continue;
		}

		static IConsoleVariable* CVarMaterialCacheTileCount = IConsoleManager::Get().FindConsoleVariable(TEXT("MegaMesh.MaterialCache.TileCount"));
		const int32 TileCount = CVarMaterialCacheTileCount ? CVarMaterialCacheTileCount->GetInt() : 8;
		
		UMaterialCacheVirtualTexture* VirtualTexture = NewObject<UMaterialCacheVirtualTexture>(this);
		VirtualTexture->OwningComponent = this;
		VirtualTexture->Tag = Tag;
		VirtualTexture->TileCount = FIntPoint(TileCount, TileCount);
		VirtualTexture->UpdateResourceWithParams(UTexture::EUpdateResourceFlags::None);
		MaterialCacheTextures.Add(VirtualTexture);
	}
}

void UPreviewMeshComponent::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	Super::GetUsedMaterials(OutMaterials, bGetDebugMaterials);
}

class FMegaMeshCustomPreviewSceneProxy : public FPrimitiveSceneProxy
{
public:
	FMegaMeshCustomPreviewSceneProxy(MeshPartition::UPreviewMeshComponent* InComponent)
		: FPrimitiveSceneProxy(InComponent)
		, VertexFactory(GetScene().GetFeatureLevel(), "MegaMeshCustomPreviewVertexFactory")
		, MaterialRelevance(InComponent->GetMaterialRelevance(GetScene().GetShaderPlatform()))
	{
		if (ensure(InComponent->GetMeshData()->VertexCount() > 0))
		{
			InitResources(*InComponent->GetMeshData());

			if (!InComponent->MaterialCacheTextures.IsEmpty() && InComponent->MaterialCacheTextures[0]->IsCurrentlyVirtualTextured())
			{
				for (UMaterialCacheVirtualTexture* MaterialCacheTexture : InComponent->MaterialCacheTextures)
				{
					MaterialCacheRenderProxies.Emplace(MaterialCacheTexture->CreateRenderProxy(0));
				}
			}

			ENQUEUE_RENDER_COMMAND(FMegaMeshCustomPreviewSceneProxyInitialize)(
				[&](FRHICommandListImmediate& RHICmdList)
			{
				PositionVertexBuffer.InitResource(RHICmdList);
				StaticMeshVertexBuffer.InitResource(RHICmdList);
				ColorVertexBuffer.InitResource(RHICmdList);

				FLocalVertexFactory::FDataType Data;
				PositionVertexBuffer.BindPositionVertexBuffer(&VertexFactory, Data);
				StaticMeshVertexBuffer.BindTangentVertexBuffer(&VertexFactory, Data);
				StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(&VertexFactory, Data);
				ColorVertexBuffer.BindColorVertexBuffer(&VertexFactory, Data);

				VertexFactory.SetData(RHICmdList, Data);

				VertexFactory.InitResource(RHICmdList);

				
				PositionVertexBuffer.InitResource(RHICmdList);
				StaticMeshVertexBuffer.InitResource(RHICmdList);
				ColorVertexBuffer.InitResource(RHICmdList);
				IndexBuffer.InitResource(RHICmdList);

#if RHI_RAYTRACING
				InitRayTracingGeometry(RHICmdList);
#endif // RHI_RAYTRACING
			});
		}

		Material = InComponent->GetMaterial(0);

		bSupportsRuntimeVirtualTexture = true;

		if (FMaterial* MaterialResource = Material->GetMaterialResource(GShaderPlatformForFeatureLevel[GetScene().GetFeatureLevel()]))
		{
			bSupportsMaterialCache = MaterialResource->SamplesMaterialCache();
		}
	}

	~FMegaMeshCustomPreviewSceneProxy()
	{
		VertexFactory.ReleaseResource();
		PositionVertexBuffer.ReleaseResource();
		StaticMeshVertexBuffer.ReleaseResource();
		ColorVertexBuffer.ReleaseResource();
		IndexBuffer.ReleaseResource();
#if RHI_RAYTRACING
		RayTracingGeometry.ReleaseResource();
#endif // RHI_RAYTRACING
	}

	void InitResources(const FMeshData& Mesh)
	{
		constexpr int32 NumTexCoords = 1;

		TArray<uint32>& Indices = IndexBuffer.Indices;

		Tasks::FTask BuildIndexBuffer = Tasks::Launch(TEXT("BuildIndexBuffer"),
			[&]()
			{
				Indices.Reserve(Mesh.MaxTriangleID() * 3);

				TArray<TArray<int>> IndexGroups;
				ParallelForWithTaskContext(IndexGroups, Mesh.MaxTriangleID(),
				[&](TArray<int>& OutIndexGroup, int TriangleID)
				{
					if (!Mesh.IsTriangle(TriangleID))
					{
						return;
					}
					const Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleID);
					OutIndexGroup.Add(Triangle[0]);
					OutIndexGroup.Add(Triangle[1]);
					OutIndexGroup.Add(Triangle[2]);
				});

				for (TArray<int>& IndexGroup : IndexGroups)
				{
					Indices.Append(MoveTemp(IndexGroup));
				}
			});

		Tasks::FTask BuildVertexBuffers = Tasks::Launch(TEXT("BuildVertexBuffers"),
			[&]()
			{
				StaticMeshVertexBuffer.SetUseFullPrecisionUVs(true);
				StaticMeshVertexBuffer.SetUseHighPrecisionTangentBasis(true);

				PositionVertexBuffer.Init(Mesh.MaxVertexID());
				StaticMeshVertexBuffer.Init(Mesh.MaxVertexID(), NumTexCoords);
				ColorVertexBuffer.Init(Mesh.MaxVertexID());

				ParallelFor(Mesh.MaxVertexID(), [&](int VertexID)
				{
					if (!Mesh.IsVertex(VertexID))
					{
						return;
					}

					const FVector3f Normal = FVector3f(Mesh.GetVertexNormal(VertexID));
					PositionVertexBuffer.VertexPosition(VertexID) = FVector3f(Mesh.GetVertex(VertexID));
					StaticMeshVertexBuffer.SetVertexTangents(VertexID, FVector3f(1, 0, 0), FVector3f(0, 1, 0), Normal);
					ColorVertexBuffer.VertexColor(VertexID) = FColor::Black;
			
					StaticMeshVertexBuffer.SetVertexUV(VertexID, 0, Mesh.GetVertexUV(VertexID));
				});
			});

		Tasks::Wait( MakeArrayView({ BuildIndexBuffer, BuildVertexBuffers }));
	}

	virtual void DrawStaticElements(FStaticPrimitiveDrawInterface* PDI) override
	{
		FMeshBatch BaseMeshBatch;
		BaseMeshBatch.VertexFactory = &VertexFactory;
		BaseMeshBatch.MaterialRenderProxy = Material ? Material->GetRenderProxy() : UMaterial::GetDefaultMaterial(MD_Surface)->GetRenderProxy();
		BaseMeshBatch.ReverseCulling = IsLocalToWorldDeterminantNegative();
		BaseMeshBatch.Type = PT_TriangleList;
		BaseMeshBatch.DepthPriorityGroup = SDPG_World;
		BaseMeshBatch.LODIndex = 0;
		BaseMeshBatch.SegmentIndex = 0;
		BaseMeshBatch.MeshIdInPrimitive = 0;
		BaseMeshBatch.LCI = nullptr;
		BaseMeshBatch.CastShadow = true;
		BaseMeshBatch.bUseForMaterial = true;
		BaseMeshBatch.bDitheredLODTransition = false;
		BaseMeshBatch.bUseForDepthPass = true;
		BaseMeshBatch.bUseAsOccluder = ShouldUseAsOccluder();

		FMeshBatchElement& BatchElement = BaseMeshBatch.Elements[0];
		
		BatchElement.IndexBuffer = &IndexBuffer;
		BatchElement.PrimitiveUniformBuffer = GetUniformBuffer();
		BatchElement.NumPrimitives = IndexBuffer.Indices.Num() / 3;
		BatchElement.FirstIndex = 0;
		BatchElement.MinVertexIndex = 0;
		BatchElement.MaxVertexIndex = PositionVertexBuffer.GetNumVertices() - 1;

		PDI->DrawMesh(BaseMeshBatch, FLT_MAX);

		{
			FMeshBatch VTMeshBatch(BaseMeshBatch);
			VTMeshBatch.CastShadow = false;
			VTMeshBatch.bUseAsOccluder = false;
			VTMeshBatch.bUseForDepthPass = false;
			VTMeshBatch.bUseForMaterial = false;
			VTMeshBatch.bDitheredLODTransition = false;
			VTMeshBatch.bRenderToVirtualTexture = true;
			for (ERuntimeVirtualTextureMaterialType MaterialType : RuntimeVirtualTextureMaterialTypes)
			{
				VTMeshBatch.RuntimeVirtualTextureMaterialType = (uint32)MaterialType;
				PDI->DrawMesh(VTMeshBatch, FLT_MAX);
			}
		}
	}

	virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
	{
		const FEngineShowFlags& EngineShowFlags = ViewFamily.EngineShowFlags;
		const bool bWireframe = (AllowDebugViewmodes() && EngineShowFlags.Wireframe);
		const bool bIsSelected = IsSelected();

		FMaterialRenderProxy* WireframeMaterialProxy = nullptr;
		if (bWireframe)
		{
			const FLinearColor WireframeColorOverride = bIsSelected ? GEngine->GetSelectedMaterialColor() : GetWireframeColor();
			WireframeMaterialProxy = new FColoredMaterialRenderProxy(GEngine->WireframeMaterial->GetRenderProxy(), WireframeColorOverride);
			Collector.RegisterOneFrameMaterialProxy(WireframeMaterialProxy);
		}

		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
		{
			if (VisibilityMap & (1 << ViewIndex))
			{
				FMaterialRenderProxy* MaterialProxy = Material ? Material->GetRenderProxy() : UMaterial::GetDefaultMaterial(MD_Surface)->GetRenderProxy();

				FDynamicPrimitiveUniformBuffer& DynamicPrimitiveUniformBuffer = Collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>();
				FPrimitiveUniformShaderParametersBuilder Builder;
				BuildUniformShaderParameters(Builder);
				DynamicPrimitiveUniformBuffer.Set(Collector.GetRHICommandList(), Builder);

				if (IndexBuffer.Indices.Num() > 0)
				{
					FMeshBatch& MeshBatch = Collector.AllocateMesh();
					FMeshBatchElement& BatchElement = MeshBatch.Elements[0];
					BatchElement.IndexBuffer = &IndexBuffer;
					MeshBatch.bWireframe = bWireframe;
					MeshBatch.bDisableBackfaceCulling = bWireframe;
					MeshBatch.VertexFactory = &VertexFactory;
					MeshBatch.MaterialRenderProxy = bWireframe ? WireframeMaterialProxy : MaterialProxy;
					MeshBatch.bRenderToVirtualTexture = true;

					BatchElement.PrimitiveUniformBufferResource = &DynamicPrimitiveUniformBuffer.UniformBuffer;

					BatchElement.FirstIndex = 0;
					BatchElement.NumPrimitives = IndexBuffer.Indices.Num() / 3;
					BatchElement.MinVertexIndex = 0;
					BatchElement.MaxVertexIndex = PositionVertexBuffer.GetNumVertices() - 1;
					MeshBatch.ReverseCulling = IsLocalToWorldDeterminantNegative();
					MeshBatch.Type = PT_TriangleList;
					MeshBatch.DepthPriorityGroup = SDPG_World;
					Collector.AddMesh(ViewIndex, MeshBatch);
				}
			}
		}
	}
	
#if RHI_RAYTRACING
	void InitRayTracingGeometry(FRHICommandListBase& RHICmdList)
	{
		if (!IsRayTracingEnabled())
		{
			return;
		}

		RayTracingGeometry.ReleaseResource();
		
		FRayTracingGeometryInitializer Initializer;
		Initializer.IndexBuffer = IndexBuffer.IndexBufferRHI;
		Initializer.TotalPrimitiveCount = IndexBuffer.Indices.Num() / 3;
		Initializer.GeometryType = RTGT_Triangles;
		Initializer.bFastBuild = true;
		Initializer.bAllowUpdate = false;

		FRayTracingGeometrySegment Segment;
		Segment.VertexBuffer = PositionVertexBuffer.VertexBufferRHI;
		Segment.NumPrimitives = Initializer.TotalPrimitiveCount;
		Segment.MaxVertices = PositionVertexBuffer.GetNumVertices();

		Initializer.Segments.Add(Segment);

		RayTracingGeometry.SetInitializer(MoveTemp(Initializer));
		RayTracingGeometry.InitResource(RHICmdList);
	}

	virtual bool IsRayTracingRelevant() const override
	{
		return true;
	}

	virtual bool HasRayTracingRepresentation() const override
	{
		return true;
	}

	virtual void GetDynamicRayTracingInstances(FRayTracingInstanceCollector& Collector) override
	{
		TConstArrayView<const FSceneView*> Views = Collector.GetViews();
		const uint32 VisibilityMap = Collector.GetVisibilityMap();

		// RT geometry will be generated based on first active view and then reused for all other views
		// TODO: Expose a way for developers to control whether to reuse RT geometry or create one per-view
		const int32 FirstActiveViewIndex = FMath::CountTrailingZeros(VisibilityMap);
		checkf(Views.IsValidIndex(FirstActiveViewIndex), TEXT("There should be at least one active view when calling GetDynamicRayTracingInstances(...)."));

		const FSceneView* FirstActiveView = Views[FirstActiveViewIndex];

		FRayTracingInstance RayTracingInstance;
		RayTracingInstance.Geometry = &RayTracingGeometry;
		RayTracingInstance.InstanceTransforms.Add(GetLocalToWorld());
	
		FMeshBatch MeshBatch;
	
		MeshBatch.VertexFactory = &VertexFactory;
		MeshBatch.SegmentIndex = 0;
		MeshBatch.MaterialRenderProxy = Material ? Material->GetRenderProxy() : UMaterial::GetDefaultMaterial(MD_Surface)->GetRenderProxy();
		MeshBatch.Type = PT_TriangleList;
		MeshBatch.DepthPriorityGroup = SDPG_World;
		MeshBatch.CastRayTracedShadow = IsShadowCast(FirstActiveView);
	
		FMeshBatchElement& BatchElement = MeshBatch.Elements[0];
		BatchElement.IndexBuffer = &IndexBuffer;
		BatchElement.PrimitiveUniformBuffer = GetUniformBuffer();
		BatchElement.FirstIndex = 0;
		BatchElement.NumPrimitives = IndexBuffer.Indices.Num() / 3;
		BatchElement.MinVertexIndex = 0;
		BatchElement.MaxVertexIndex = PositionVertexBuffer.GetNumVertices() - 1;
	
		RayTracingInstance.Materials.Add(MeshBatch);

		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
		{
			if ((VisibilityMap & (1 << ViewIndex)) == 0)
			{
				continue;
			}

			Collector.AddRayTracingInstance(ViewIndex, RayTracingInstance);
		}
	}
#endif // RHI_RAYTRACING

	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		const FEngineShowFlags& EngineShowFlags = View->Family->EngineShowFlags;

		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = IsShown(View);
		Result.bShadowRelevance = IsShadowCast(View);
		Result.bStaticRelevance = !EngineShowFlags.Wireframe;
		Result.bDynamicRelevance = EngineShowFlags.Wireframe;
		Result.bEditorVisualizeLevelInstanceRelevance = IsEditingLevelInstanceChild();
		Result.bEditorStaticSelectionRelevance = (IsSelected() || IsHovered());
		Result.bRenderInMainPass = ShouldRenderInMainPass();
		Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
		Result.bTranslucentSelfShadow = bCastVolumetricTranslucentShadow;
		Result.bRenderCustomDepth = ShouldRenderCustomDepth();

		MaterialRelevance.SetPrimitiveViewRelevance(Result);

		Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;

		return Result;
	}
	
	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}


	virtual HHitProxy* CreateHitProxies(UPrimitiveComponent* Component, TArray<TRefCountPtr<HHitProxy> >& OutHitProxies) override
	{
		MeshPartition::HPreviewProxy* HProxy = new MeshPartition::HPreviewProxy(Component);
		OutHitProxies.Add(HProxy);
		return HProxy;
	}

	virtual uint32 GetMemoryFootprint(void) const override { return(sizeof(*this) + GetAllocatedSize()); }
	uint32 GetAllocatedSize(void) const { return(FPrimitiveSceneProxy::GetAllocatedSize()); }

private:
	FLocalVertexFactory VertexFactory;

	FMaterialRelevance MaterialRelevance;
	UMaterialInterface* Material = nullptr;

	FStaticMeshVertexBuffer StaticMeshVertexBuffer;
	FPositionVertexBuffer PositionVertexBuffer;
	FColorVertexBuffer ColorVertexBuffer;
	
	FDynamicMeshIndexBuffer32 IndexBuffer;

#if RHI_RAYTRACING
	FRayTracingGeometry RayTracingGeometry;
#endif // RHI_RAYTRACING
};

FPrimitiveSceneProxy* UPreviewMeshComponent::CreateSceneProxy()
{
	if (MeshData->VertexCount() == 0)
	{
		return nullptr;
	}
	return new FMegaMeshCustomPreviewSceneProxy(this);
}

HPreviewProxy::HPreviewProxy(const UActorComponent* InComponent)
	: HComponentVisProxy(InComponent, EHitProxyPriority::HPP_World)
	, Actor(InComponent ? InComponent->GetOwner() : nullptr)
{}

IMPLEMENT_HIT_PROXY(MeshPartition::HPreviewProxy, HComponentVisProxy);
} // namespace UE::MeshPartition