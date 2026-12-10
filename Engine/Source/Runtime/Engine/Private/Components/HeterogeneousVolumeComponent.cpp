// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/HeterogeneousVolumeComponent.h"

#include "Components/BillboardComponent.h"
#include "ContentStreaming.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamicEngineData.h"
#include "Materials/MaterialInterfaceEngineData.h"
#include "Stats/Stats.h"
#include "HeterogeneousVolumeInterface.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "PrimitiveViewRelevance.h"
#include "PrimitiveSceneProxy.h"
#include "SceneInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneView.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "StaticMeshResources.h"
#include "UObject/ConstructorHelpers.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(HeterogeneousVolumeComponent)

#define HETEROGENEOUS_VOLUMES_SHOW_FLAGS(Flag, FixedFlag) \
	FixedFlag(1, Enabled, NSLOCTEXT("UnrealEd", "HeterogeneousVolumesSF", "Heterogeneous Volumes"))

UE_DEFINE_MODULAR_SHOW_FLAGS(FHeterogeneousVolumesShowFlags, HeterogeneousVolumes, SFG_Advanced, HETEROGENEOUS_VOLUMES_SHOW_FLAGS)
#undef HETEROGENEOUS_VOLUMES_SHOW_FLAGS

DECLARE_CYCLE_STAT(TEXT("Get Dynamic Mesh Elements"), STAT_HeterogeneousVolumeComponentGetDynamicMeshElements, STATGROUP_HeterogeneousVolumesRT);
DECLARE_CYCLE_STAT(TEXT("Post Edit Change Property"), STAT_HeterogeneousVolumeComponentPostEditChangeProperty, STATGROUP_HeterogeneousVolumesGT);
DECLARE_CYCLE_STAT(TEXT("Component Tick"), STAT_HeterogeneousVolumeComponentTick, STATGROUP_HeterogeneousVolumesGT);

#define LOCTEXT_NAMESPACE "HeterogeneousVolumeComponent"

static float GSVTStreamingRequestMipBias = 1.0f;
static FAutoConsoleVariableRef CVarSVTStreamingRequestMipBias(
	TEXT("r.SparseVolumeTexture.Streaming.RequestMipBias"),
	GSVTStreamingRequestMipBias,
	TEXT("Bias to apply the calculated mip level to stream at. This is used to account for the mip estimation based on projected screen space size being very conservative. ")
	TEXT("The default value of 1.0 was found empirically to roughly result in a 1:1 voxel to pixel ratio."),
	ECVF_Default
);

// Computes the optimal mip level to stream the SVT at, based on projected screen space size and voxel resolution.
static float GetOptimalStreamingMipLevel(const USparseVolumeTexture& SparseVolumeTexture, const FBoxSphereBounds& Bounds, float MipBias)
{
	check(IsInGameThread());
	float ResultMipLevel = 0.0f;
	if (IStreamingManager* StreamingManager = IStreamingManager::Get_Concurrent())
	{
		ResultMipLevel = FLT_MAX;
		const int32 NumViews = StreamingManager->GetNumViews();
		for (int32 ViewIndex = 0; ViewIndex < NumViews; ++ViewIndex)
		{
			const FStreamingViewInfo& ViewInfo = StreamingManager->GetViewInformation(ViewIndex);

			// Determine the pixel-width at the near-plane.
			const float PixelWidth = 1.0f / (ViewInfo.FOVScreenSize * 0.5f); // FOVScreenSize = ViewRect.Width / Tan(FOV * 0.5)

			// Project to nearest distance of volume bounds.
			const float Distance = FMath::Max<float>(1.0f, ((ViewInfo.ViewOrigin - Bounds.Origin).GetAbs() - Bounds.BoxExtent).Length());
			const float VoxelWidth = Distance * PixelWidth;

			// MIP is defined as the log of the ratio of native voxel resolution to pixel-coverage of volume bounds.
			// We want to be conservative here (use potentially lower mip), so try to minimize the term we pass into Log2() by using
			// the maximum dimension of the bounds and the minimum extent of the volume resolution. The bounds are axis aligned, so
			// we can't assume that a given dimension in SVT UV space aligns with any particular dimension of the axis aligned bounds.
			const float PixelWidthCoverage = (2.0f * Bounds.BoxExtent.GetMax()) / VoxelWidth;
			const float VoxelResolution = SparseVolumeTexture.GetVolumeResolution().GetMin();
			float ViewMipLevel = FMath::Log2(VoxelResolution / PixelWidthCoverage) + MipBias + GSVTStreamingRequestMipBias;
			ViewMipLevel = FMath::Clamp(ViewMipLevel, 0.0f, SparseVolumeTexture.GetNumMipLevels() - 1.0f);

			ResultMipLevel = FMath::Min(ViewMipLevel, ResultMipLevel);
		}
	}
	return ResultMipLevel;
}

class FHeterogeneousVolumeSceneProxy : public FPrimitiveSceneProxy
{
public:
	FHeterogeneousVolumeSceneProxy(UHeterogeneousVolumeComponent* InComponent);
	virtual ~FHeterogeneousVolumeSceneProxy();

	//~ Begin FPrimitiveSceneProxy Interface.
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;

	virtual void GetDynamicMeshElements(
		const TArray<const FSceneView*>& Views,
		const FSceneViewFamily& ViewFamily,
		uint32 VisibilityMap,
		FMeshElementCollector& Collector) const override;

	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}
#if RHI_RAYTRACING
	virtual bool IsRayTracingRelevant() const override  { return true; }
	virtual bool HasRayTracingRepresentation() const override { return true; }
#endif // RHI_RAYTRACING
	virtual uint32 GetMemoryFootprint(void) const override { return sizeof(*this) + GetAllocatedSize(); }
	uint32 GetAllocatedSize(void) const { return FPrimitiveSceneProxy::GetAllocatedSize(); }
	//~ End FPrimitiveSceneProxy Interface.

private:
	FLocalVertexFactory VertexFactory;
	FStaticMeshVertexBuffers StaticMeshVertexBuffers;
	FHeterogeneousVolumeData HeterogeneousVolumeData;

	// Cache UObject values
	TWeakObjectPtr<UMaterialInterface> WeakMaterialInterface;
	FMaterialRelevance MaterialRelevance;
};

/*=============================================================================
	FHeterogeneousVolumeSceneProxy implementation.
=============================================================================*/

FHeterogeneousVolumeSceneProxy::FHeterogeneousVolumeSceneProxy(UHeterogeneousVolumeComponent* InComponent)
	: FPrimitiveSceneProxy(InComponent)
	, VertexFactory(GetScene().GetFeatureLevel(), "FHeterogeneousVolumeSceneProxy")
#if ACTOR_HAS_LABELS
	, HeterogeneousVolumeData(this, InComponent->GetReadableName())
#else
	, HeterogeneousVolumeData(this)
#endif
	, WeakMaterialInterface(InComponent->GetMaterial(0))
{
	bIsHeterogeneousVolume = true;
	bCastDynamicShadow = InComponent->CastShadow;

	// Heterogeneous volumes do not deform internally
	bHasDeformableMesh = false;
	ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Static;

	HeterogeneousVolumeData.VoxelResolution = InComponent->VolumeResolution;
	HeterogeneousVolumeData.InstanceToLocal = InComponent->FrameTransform.ToMatrixWithScale();

	// Infer minimum voxel size from bounds and resolution
	FVector VoxelSize = 2.0 * InComponent->Bounds.BoxExtent;
	VoxelSize.X /= InComponent->VolumeResolution.X;
	VoxelSize.Y /= InComponent->VolumeResolution.Y;
	VoxelSize.Z /= InComponent->VolumeResolution.Z;
	HeterogeneousVolumeData.MinimumVoxelSize = FMath::Max(VoxelSize.GetMin(), 0.001);

	if (InComponent->MaterialInstanceDynamic)
	{
		WeakMaterialInterface = InComponent->MaterialInstanceDynamic.Get();
	}

	if (UMaterialInterface* MaterialInterface = WeakMaterialInterface.Get())
	{
		MaterialRelevance = MaterialInterface->GetRelevance_Concurrent(GetScene().GetShaderPlatform());
	}

	HeterogeneousVolumeData.StepFactor = InComponent->StepFactor;
	HeterogeneousVolumeData.ShadowStepFactor = InComponent->ShadowStepFactor;
	HeterogeneousVolumeData.ShadowBiasFactor = InComponent->ShadowBiasFactor;
	HeterogeneousVolumeData.LightingDownsampleFactor = InComponent->LightingDownsampleFactor;
	HeterogeneousVolumeData.MipBias = InComponent->StreamingMipBias;
	HeterogeneousVolumeData.bPivotAtCentroid = InComponent->bPivotAtCentroid;
	HeterogeneousVolumeData.bHoldout = InComponent->bHoldout;
	HeterogeneousVolumeData.SortPriority = InComponent->TranslucencySortPriority;

	// Initialize vertex buffer data for a quad
	StaticMeshVertexBuffers.PositionVertexBuffer.Init(4);
	StaticMeshVertexBuffers.StaticMeshVertexBuffer.Init(4, 1);
	StaticMeshVertexBuffers.ColorVertexBuffer.Init(4);

	for (uint32 VertexIndex = 0; VertexIndex < 4; ++VertexIndex)
	{
		StaticMeshVertexBuffers.ColorVertexBuffer.VertexColor(VertexIndex) = FColor::White;
	}

	StaticMeshVertexBuffers.PositionVertexBuffer.VertexPosition(0) = FVector3f(-1.0, -1.0, -1.0);
	StaticMeshVertexBuffers.PositionVertexBuffer.VertexPosition(1) = FVector3f(-1.0, 1.0, -1.0);
	StaticMeshVertexBuffers.PositionVertexBuffer.VertexPosition(2) = FVector3f(1.0, -1.0, -1.0);
	StaticMeshVertexBuffers.PositionVertexBuffer.VertexPosition(3) = FVector3f(1.0, 1.0, -1.0);

	StaticMeshVertexBuffers.StaticMeshVertexBuffer.SetVertexUV(0, 0, FVector2f(0, 0));
	StaticMeshVertexBuffers.StaticMeshVertexBuffer.SetVertexUV(1, 0, FVector2f(0, 1));
	StaticMeshVertexBuffers.StaticMeshVertexBuffer.SetVertexUV(2, 0, FVector2f(1, 0));
	StaticMeshVertexBuffers.StaticMeshVertexBuffer.SetVertexUV(3, 0, FVector2f(1, 1));

	FHeterogeneousVolumeSceneProxy* Self = this;
	ENQUEUE_RENDER_COMMAND(FHeterogeneousVolumeSceneProxyInit)(
		[Self](FRHICommandListImmediate& RHICmdList)
		{
			Self->StaticMeshVertexBuffers.PositionVertexBuffer.InitResource(RHICmdList);
			Self->StaticMeshVertexBuffers.StaticMeshVertexBuffer.InitResource(RHICmdList);
			Self->StaticMeshVertexBuffers.ColorVertexBuffer.InitResource(RHICmdList);

			FLocalVertexFactory::FDataType Data;
			Self->StaticMeshVertexBuffers.PositionVertexBuffer.BindPositionVertexBuffer(&Self->VertexFactory, Data);
			Self->StaticMeshVertexBuffers.StaticMeshVertexBuffer.BindTangentVertexBuffer(&Self->VertexFactory, Data);
			Self->StaticMeshVertexBuffers.StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(&Self->VertexFactory, Data);
			Self->StaticMeshVertexBuffers.StaticMeshVertexBuffer.BindLightMapVertexBuffer(&Self->VertexFactory, Data, 0);
			Self->StaticMeshVertexBuffers.ColorVertexBuffer.BindColorVertexBuffer(&Self->VertexFactory, Data);
			Self->VertexFactory.SetData(RHICmdList, Data);

			Self->VertexFactory.InitResource(RHICmdList);
		}
	);
}

/** Virtual destructor. */
FHeterogeneousVolumeSceneProxy::~FHeterogeneousVolumeSceneProxy()
{
	VertexFactory.ReleaseResource();
	StaticMeshVertexBuffers.PositionVertexBuffer.ReleaseResource();
	StaticMeshVertexBuffers.StaticMeshVertexBuffer.ReleaseResource();
	StaticMeshVertexBuffers.ColorVertexBuffer.ReleaseResource();
}

FPrimitiveViewRelevance FHeterogeneousVolumeSceneProxy::GetViewRelevance(const FSceneView* View) const
{
	FPrimitiveViewRelevance Result;

	MaterialRelevance.SetPrimitiveViewRelevance(Result);
	Result.bDrawRelevance = IsShown(View) && View->Family->EngineShowFlags.As<FHeterogeneousVolumesShowFlags>().Enabled;
	Result.bOpaque = false;
	Result.bStaticRelevance = false;
	Result.bDynamicRelevance = true;
	Result.bShadowRelevance = IsShadowCast(View);
	Result.bRenderInMainPass = ShouldRenderInMainPass();

	return Result;
}

void FHeterogeneousVolumeSceneProxy::GetDynamicMeshElements(
	const TArray<const FSceneView*>& Views,
	const FSceneViewFamily& ViewFamily,
	uint32 VisibilityMap,
	FMeshElementCollector& Collector) const
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(Effects);
	SCOPE_CYCLE_COUNTER(STAT_HeterogeneousVolumeComponentGetDynamicMeshElements);
	if (Views.IsEmpty())
	{
		return;
	}

	if (ViewFamily.EngineShowFlags.As<FHeterogeneousVolumesShowFlags>().Enabled)
	{
		// IsValid - bEvenIfPendingKill = false, bThreadsafeTest = true
		UMaterialInterface* MaterialInterface = WeakMaterialInterface.IsValid(false, true) ? WeakMaterialInterface.GetEvenIfUnreachable() : nullptr;

		for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ViewIndex++)
		{
			if (VisibilityMap & (1 << ViewIndex))
			{
				if (MaterialInterface)
				{
					// Set up MeshBatch
					FMeshBatch& Mesh = Collector.AllocateMesh();

					Mesh.VertexFactory = &VertexFactory;
					Mesh.MaterialRenderProxy = MaterialInterface->GetRenderProxy();
					Mesh.LCI = NULL;
					Mesh.ReverseCulling = IsLocalToWorldDeterminantNegative() ? true : false;
					Mesh.CastShadow = CastsDynamicShadow();
					Mesh.Type = PT_TriangleStrip;
					Mesh.bDisableBackfaceCulling = true;

					// Set up the FMeshBatchElement.
					FMeshBatchElement& BatchElement = Mesh.Elements[0];
					BatchElement.IndexBuffer = NULL;
					BatchElement.FirstIndex = 0;
					BatchElement.MinVertexIndex = 0;
					BatchElement.MaxVertexIndex = 3;
					BatchElement.NumPrimitives = 2;
					BatchElement.BaseVertexIndex = 0;

					// Heterogeneous Volume Interface is passed through UserData.
					BatchElement.UserData = &HeterogeneousVolumeData;

					Mesh.bCanApplyViewModeOverrides = true;
					Mesh.bUseWireframeSelectionColoring = IsSelected();
					Mesh.bUseSelectionOutline = false;
					Mesh.bSelectable = false;

					Collector.AddMesh(ViewIndex, Mesh);
				}

				const FSceneView* View = Views[ViewIndex];
				RenderBounds(Collector.GetPDI(ViewIndex), View->Family->EngineShowFlags, GetBounds(), IsSelected());
			}
		}
	}
}

/*=============================================================================
	HeterogeneousVolumeComponent implementation.
=============================================================================*/

UHeterogeneousVolumeComponent::UHeterogeneousVolumeComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
	// What is this?
	PrimaryComponentTick.TickGroup = TG_DuringPhysics;

#if WITH_EDITORONLY_DATA
	bTickInEditor = true;
#endif // WITH_EDITORONLY_DATA

	MaterialInstanceDynamic = nullptr;
	VolumeResolution = FIntVector(128);
	FrameRate = 24.0f;
	bPlaying = false;
	bLooping = false;
	Frame = 0;
	StartFrame = 0;
	EndFrame = 0;
	StepFactor = 1.0f;
	ShadowStepFactor = 2.0f;
	ShadowBiasFactor = 0.5f;
	LightingDownsampleFactor = 2.0f;
	StreamingMipBias = 0.0f;
	bIssueBlockingRequests = false;
	bPivotAtCentroid = false;
	PreviousSVT = nullptr;
}

void UHeterogeneousVolumeComponent::SetStreamingMipBias(int32 NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& StreamingMipBias != NewValue)
	{
		StreamingMipBias = NewValue;
		MarkRenderStateDirty();
	}
}

void UHeterogeneousVolumeComponent::SetVolumeResolution(FIntVector NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& VolumeResolution != NewValue)
	{
		VolumeResolution = NewValue;
		MarkRenderStateDirty();
	}
}

void UHeterogeneousVolumeComponent::SetFrame(float NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& Frame != NewValue)
	{
		Frame = NewValue;
		MarkRenderStateDirty();
	}
}

void UHeterogeneousVolumeComponent::SetFrameRate(float NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& FrameRate != NewValue)
	{
		FrameRate = NewValue;
		MarkRenderStateDirty();
	}
}

void UHeterogeneousVolumeComponent::SetStartFrame(float NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& StartFrame != NewValue)
	{
		StartFrame = NewValue;
		MarkRenderStateDirty();
	}
}

void UHeterogeneousVolumeComponent::SetEndFrame(float NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& EndFrame != NewValue)
	{
		EndFrame = NewValue;
		MarkRenderStateDirty();
	}
}

void UHeterogeneousVolumeComponent::SetPlaying(bool NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& bPlaying != NewValue)
	{
		bPlaying = NewValue;
		MarkRenderStateDirty();
	}
}

void UHeterogeneousVolumeComponent::SetLooping(bool NewValue)
{
	if (AreDynamicDataChangesAllowed()
		&& bLooping != NewValue)
	{
		bLooping = NewValue;
		MarkRenderStateDirty();
	}
}

void UHeterogeneousVolumeComponent::Play()
{
	if (AreDynamicDataChangesAllowed())
	{
		bPlaying = 1;
		Frame = 0;
		MarkRenderStateDirty();
	}
}

FPrimitiveSceneProxy* UHeterogeneousVolumeComponent::CreateSceneProxy()
{
	return new FHeterogeneousVolumeSceneProxy(this);
}

FBoxSphereBounds UHeterogeneousVolumeComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	FBoxSphereBounds NewBounds;

	FVector HalfVolumeResolution = FVector(VolumeResolution) * 0.5;
	if (bPivotAtCentroid)
	{
		NewBounds.Origin = FVector::ZeroVector;
	}
	else
	{
		NewBounds.Origin = HalfVolumeResolution;
	}
	NewBounds.BoxExtent = HalfVolumeResolution;
	NewBounds.SphereRadius = NewBounds.BoxExtent.Length();
	return NewBounds.TransformBy(FrameTransform * LocalToWorld);
}

void UHeterogeneousVolumeComponent::PostLoad()
{
	Super::PostLoad();

	MaterialInstanceDynamic = nullptr;
	if (UMaterialInterface* MaterialInterface = GetHeterogeneousVolumeMaterial())
	{
		MaterialInstanceDynamic = CreateOrCastToMID(MaterialInterface);
	}
}

void UHeterogeneousVolumeComponent::PostInitProperties()
{
	Super::PostInitProperties();

	if (IsInGameThread())
	{
		MaterialInstanceDynamic = nullptr;
		if (UMaterialInterface* MaterialInterface = GetHeterogeneousVolumeMaterial())
		{
			MaterialInstanceDynamic = CreateOrCastToMID(MaterialInterface);
		}
	}
}

void UHeterogeneousVolumeComponent::PostReinitProperties()
{
	Super::PostReinitProperties();

	if (IsInGameThread())
	{
		MaterialInstanceDynamic = nullptr;
		if (UMaterialInterface* MaterialInterface = GetHeterogeneousVolumeMaterial())
		{
			MaterialInstanceDynamic = CreateOrCastToMID(MaterialInterface);
		}
	}
}

USparseVolumeTexture* UHeterogeneousVolumeComponent::GetSparseVolumeTexture(UMaterialInterface* MaterialInterface, int32 ParameterIndex, FName* OutParamName)
{
	USparseVolumeTexture* SparseVolumeTexture = nullptr;

	if (MaterialInterface)
	{
		// Get parameter infos for all SVTs in the material
		TArray<FMaterialParameterInfo> ParameterInfo;
		TArray<FGuid> ParameterIds;
		MaterialInterface->GetAllSparseVolumeTextureParameterInfo(ParameterInfo, ParameterIds);

		// Get the SVT object
		if (ParameterInfo.IsValidIndex(ParameterIndex))
		{
			MaterialInterface->GetPartial<FMaterialInterfaceEngineData>().GetSparseVolumeTextureParameterValue(ParameterInfo[ParameterIndex], SparseVolumeTexture);
		}

		// The SVT in MaterialInterface might be a frame of a UStreamableSparseVolumeTexture. In that case we try to get the owning SVT object.
		if (SparseVolumeTexture && SparseVolumeTexture->IsA<USparseVolumeTextureFrame>())
		{
			USparseVolumeTextureFrame* Frame = Cast<USparseVolumeTextureFrame>(SparseVolumeTexture);
			UObject* FrameOuter = Frame->GetOuter();
			check(FrameOuter->IsA<UStreamableSparseVolumeTexture>());
			SparseVolumeTexture = Cast<USparseVolumeTexture>(FrameOuter);
			check(SparseVolumeTexture);
		}

		if (SparseVolumeTexture && OutParamName)
		{
			*OutParamName = ParameterInfo[ParameterIndex].Name;
		}
	}

	return SparseVolumeTexture;
}

UMaterialInstanceDynamic* UHeterogeneousVolumeComponent::CreateOrCastToMID(UMaterialInterface* MaterialInterface)
{
	if (MaterialInterface->IsA<UMaterialInstanceDynamic>())
	{
		return Cast<UMaterialInstanceDynamic>(MaterialInterface);
	}
	else
	{
		return UMaterialInstanceDynamic::Create(MaterialInterface, nullptr);
	}
}

void UHeterogeneousVolumeComponent::OnSparseVolumeTextureChanged(const USparseVolumeTexture* SparseVolumeTexture)
{
	if (SparseVolumeTexture != PreviousSVT)
	{
		if (SparseVolumeTexture)
		{
			VolumeResolution = SparseVolumeTexture->GetVolumeResolution();
			StartFrame = 0;
			EndFrame = SparseVolumeTexture->GetNumFrames() - 1;
			Frame = FMath::Clamp(Frame, StartFrame, EndFrame);
		}
		else
		{
			VolumeResolution = FIntVector(128);
			Frame = 0.0f;
			StartFrame = 0.0f;
			EndFrame = 0.0f;
		}

		PreviousSVT = SparseVolumeTexture;
		MarkRenderStateDirty();
	}
}

UMaterialInterface* UHeterogeneousVolumeComponent::GetHeterogeneousVolumeMaterial() const
{
	const uint32 MaterialIndex = 0;
	UMaterialInterface* MaterialInterface = GetMaterial(MaterialIndex);
	if (MaterialInterface)
	{
		const UMaterial* Material = MaterialInterface->GetMaterial();
		if (Material && Material->MaterialDomain == EMaterialDomain::MD_Volume)
		{
			MaterialInterface->CheckMaterialUsage(MATUSAGE_HeterogeneousVolumes);
			return MaterialInterface;
		}
	}
	return nullptr;
}

#if WITH_EDITOR
void UHeterogeneousVolumeComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(Effects);
	SCOPE_CYCLE_COUNTER(STAT_HeterogeneousVolumeComponentPostEditChangeProperty);
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const int32 SVTParameterIndex = 0;

	FName PropertyName;
	if (PropertyChangedEvent.Property)
	{
		PropertyName = PropertyChangedEvent.Property->GetFName();
	}

	// When this component is copied/duplicated in the editor, PostEditChangeProperty() is called with a null PropertyChangedEvent, so we also 
	// create the MID in that case. Otherwise the component will be copied but not play back because MaterialInstanceDynamic stays nullptr.
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UHeterogeneousVolumeComponent, OverrideMaterials) || PropertyChangedEvent.Property == nullptr)
	{
		MaterialInstanceDynamic = nullptr; // Reset internal MID. We either create a new one from the new material or leave it as null if the material was unset
		UMaterialInterface* MaterialInterface = GetHeterogeneousVolumeMaterial();
		if (MaterialInterface)
		{
			MaterialInstanceDynamic = CreateOrCastToMID(MaterialInterface);
		}
		OnSparseVolumeTextureChanged(GetSparseVolumeTexture(MaterialInterface, SVTParameterIndex));
		MarkRenderStateDirty();
	}

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UHeterogeneousVolumeComponent, VolumeResolution))
	{
		// Prevent resolution changes when using SVT
		const USparseVolumeTexture* SparseVolumeTexture = GetSparseVolumeTexture(GetHeterogeneousVolumeMaterial(), SVTParameterIndex);
		if (SparseVolumeTexture)
		{
			VolumeResolution = SparseVolumeTexture->GetVolumeResolution();
		}
	}

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UHeterogeneousVolumeComponent, Frame))
	{
		const USparseVolumeTexture* SparseVolumeTexture = GetSparseVolumeTexture(GetHeterogeneousVolumeMaterial(), SVTParameterIndex);
		if (SparseVolumeTexture)
		{
			Frame = FMath::Clamp(Frame, StartFrame, EndFrame);
		}
	}

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UHeterogeneousVolumeComponent, StartFrame))
	{
		const USparseVolumeTexture* SparseVolumeTexture = GetSparseVolumeTexture(GetHeterogeneousVolumeMaterial(), SVTParameterIndex);
		if (SparseVolumeTexture)
		{
			StartFrame = FMath::Clamp(StartFrame, 0, EndFrame);
			Frame = FMath::Clamp(Frame, StartFrame, EndFrame);
		}
	}

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UHeterogeneousVolumeComponent, EndFrame))
	{
		const USparseVolumeTexture* SparseVolumeTexture = GetSparseVolumeTexture(GetHeterogeneousVolumeMaterial(), SVTParameterIndex);
		if (SparseVolumeTexture)
		{
			const int32 FrameCount = SparseVolumeTexture->GetNumFrames();
			EndFrame = FMath::Clamp(EndFrame, StartFrame, FrameCount - 1);
			Frame = FMath::Clamp(Frame, StartFrame, EndFrame);
		}
	}
}
#endif // WITH_EDITOR

void UHeterogeneousVolumeComponent::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	UMeshComponent::GetUsedMaterials(OutMaterials, bGetDebugMaterials);
	
	if (MaterialInstanceDynamic)
	{
		OutMaterials.Add(MaterialInstanceDynamic);
	}
}

bool UHeterogeneousVolumeComponent::IsMaterialSlotNameValid(FName MaterialSlotName) const
{
	return GetMaterialIndex(MaterialSlotName) >= 0;
}

int32 UHeterogeneousVolumeComponent::GetMaterialIndex(FName MaterialSlotName) const
{
	TArray<UMaterialInterface*> Materials;
	GetUsedMaterials(Materials);
	for (int32 MaterialIndex = 0; MaterialIndex < Materials.Num(); ++MaterialIndex)
	{
		if (Materials[MaterialIndex]->GetFName() == MaterialSlotName)
		{
			return MaterialIndex;
		}
	}

	return INDEX_NONE;
}

void UHeterogeneousVolumeComponent::SetMaterial(int32 ElementIndex, UMaterialInterface* Material)
{
	Super::SetMaterial(ElementIndex, Material);
	if (Material && ElementIndex == 0)
	{
		MaterialInstanceDynamic = nullptr; // Reset internal MID. We either create a new one from the new material or leave it as null if the material was unset
		UMaterialInterface* MaterialInterface = GetHeterogeneousVolumeMaterial();
		if (MaterialInterface)
		{
			MaterialInstanceDynamic = CreateOrCastToMID(MaterialInterface);
		}
		OnSparseVolumeTextureChanged(GetSparseVolumeTexture(MaterialInterface, 0 /*SVTParameterIndex*/));

		MarkRenderStateDirty();
	}
}

void UHeterogeneousVolumeComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(Effects);
	SCOPE_CYCLE_COUNTER(STAT_HeterogeneousVolumeComponentTick);
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	// Forcibly update the MID if it's not initialized
	if (!MaterialInstanceDynamic)
	{
		UMaterialInterface* MaterialInterface = GetHeterogeneousVolumeMaterial();
		if (MaterialInterface)
		{
			MaterialInstanceDynamic = CreateOrCastToMID(MaterialInterface);

			MarkRenderStateDirty();
		}
	}

	// Aligning renderable state behavior with Instanced Static Mesh and Skinned Mesh. HV is currently not supporoted in indirect lighting and ray-tracing far field.
	if ((ShouldRender() || bCastHiddenShadow) && DoesRuntimeSupportHeterogeneousVolumes(GetWorld()->Scene->GetShaderPlatform()) && MaterialInstanceDynamic)
	{
		const int32 SVTParameterIndex = 0;
		FName SVTParameterName;
		USparseVolumeTexture* SparseVolumeTexture = GetSparseVolumeTexture(GetHeterogeneousVolumeMaterial(), SVTParameterIndex, &SVTParameterName);

#if WITH_EDITOR
		// Detect an update to the material
		if (SparseVolumeTexture != PreviousSVT)
		{
			OnSparseVolumeTextureChanged(SparseVolumeTexture);
		}
#endif // WITH_EDITOR

		if (SparseVolumeTexture)
		{
			const int32 FrameCount = SparseVolumeTexture->GetNumFrames();

			// Determine active frame based on animation controls if playing
			if (bPlaying)
			{
				Frame += DeltaTime * FrameRate;
			}

			if (bLooping)
			{
				float FrameRange = EndFrame - StartFrame + 1;
				Frame = FMath::Fmod(Frame - StartFrame, (float)FrameRange) + StartFrame;
			}
			else
			{
				Frame = FMath::Clamp(Frame, StartFrame, EndFrame);
			}

			const bool bIsBlocking = bIssueBlockingRequests != 0;
			const bool bHasValidFrameRate = bPlaying != 0;
			const float MipLevel = GetOptimalStreamingMipLevel(*SparseVolumeTexture, Bounds, StreamingMipBias);
			USparseVolumeTextureFrame* SparseVolumeTextureFrame = USparseVolumeTextureFrame::GetFrameAndIssueStreamingRequest(SparseVolumeTexture, GetTypeHash(this), FrameRate, Frame, MipLevel, bIsBlocking, bHasValidFrameRate);
			if (SparseVolumeTextureFrame)
			{
				FIntVector PerFrameVolumeResolution = SparseVolumeTextureFrame->GetVolumeResolution();
				if (VolumeResolution != PerFrameVolumeResolution)
				{
					VolumeResolution = PerFrameVolumeResolution;
					MarkRenderTransformDirty();
				}

				FTransform PerFrameTransform = SparseVolumeTextureFrame->GetFrameTransform();
				if (!PerFrameTransform.Equals(FrameTransform))
				{
					FrameTransform = PerFrameTransform;
					MarkRenderStateDirty();
				}
			}

			MaterialInstanceDynamic->GetPartial<FMaterialInstanceDynamicEngineData>().SetSparseVolumeTextureParameterValue(SVTParameterName, SparseVolumeTextureFrame);
		}
	}
}

AHeterogeneousVolume::AHeterogeneousVolume(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HeterogeneousVolumeComponent = CreateDefaultSubobject<UHeterogeneousVolumeComponent>(TEXT("HeterogeneousVolumeComponent"));
	RootComponent = HeterogeneousVolumeComponent;

#if WITH_EDITORONLY_DATA

	if (!IsRunningCommandlet())
	{
		// Structure to hold one-time initialization
		struct FConstructorStatics
		{
			FName ID_HeterogeneousVolume;
			FText NAME_HeterogeneousVolume;
			FConstructorStatics()
				: ID_HeterogeneousVolume(TEXT("Fog"))
				, NAME_HeterogeneousVolume(NSLOCTEXT("SpriteCategory", "Fog", "Fog"))
			{
			}
		};
		static FConstructorStatics ConstructorStatics;
		if (GetSpriteComponent())
		{
			GetSpriteComponent()->SetRelativeScale3D(FVector(0.5f, 0.5f, 0.5f));
			GetSpriteComponent()->bHiddenInGame = true;
			GetSpriteComponent()->bIsScreenSizeScaled = true;
			GetSpriteComponent()->SpriteInfo.Category = ConstructorStatics.ID_HeterogeneousVolume;
			GetSpriteComponent()->SpriteInfo.DisplayName = ConstructorStatics.NAME_HeterogeneousVolume;
			GetSpriteComponent()->SetupAttachment(HeterogeneousVolumeComponent);
			GetSpriteComponent()->bReceivesDecals = false;
		}
	}
#endif // WITH_EDITORONLY_DATA

	PrimaryActorTick.bCanEverTick = true;
	SetHidden(false);
}

#undef LOCTEXT_NAMESPACE