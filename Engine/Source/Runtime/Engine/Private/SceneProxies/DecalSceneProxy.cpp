// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneProxies/DecalSceneProxy.h"
#include "ShowFlags/PrimitiveShowFlags.h"

#include "Decals/DecalDesc.h"
#include "DynamicMeshBuilder.h"
#include "Engine/EngineTypes.h"
#include "Engine/TextureStreamingTypes.h"
#include "LocalVertexFactory.h"
#include "MaterialDomain.h"
#include "Materials/MaterialInterfaceEngineData.h"
#include "Math/Float16.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MeshBatch.h"
#include "MeshMaterialShader.h"
#include "MeshUVChannelInfo.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveViewRelevance.h"
#include "PSOPrecacheParams.h"
#include "RenderingThread.h"
#include "StateStream/StateStreamPrimitiveUtils.h"
#include "RenderUtils.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "StaticMeshVertexBuffers.h"

/** The decal box has a single (unused) UV channel. */
static constexpr int32 GDecalBoxNumTexCoords = 1;

/** Shader types that draw the decal box, see FDecalSceneProxy::RegisterBoxShaderType. */
static TArray<FDecalSceneProxy::FGetBoxShaderType, TInlineAllocator<4>>& GetDecalBoxShaderTypes()
{
	static TArray<FDecalSceneProxy::FGetBoxShaderType, TInlineAllocator<4>> ShaderTypes;
	return ShaderTypes;
}

void FDecalSceneProxy::RegisterBoxShaderType(FGetBoxShaderType InGetShaderType)
{
	GetDecalBoxShaderTypes().Add(InGetShaderType);
}

void FDecalSceneProxy::UnregisterBoxShaderType(FGetBoxShaderType InGetShaderType)
{
	GetDecalBoxShaderTypes().RemoveSingleSwap(InGetShaderType);
}

/**
 * Vertex factory of the projected decal box. A local vertex factory with its own type, so that decal materials compile
 * the projected decal shaders for it whatever their mesh usage flags say, without opening the local vertex factory to them.
 * It compiles for the registered shader types only, any other mesh material shader type that accepts decal materials
 * (base pass, runtime virtual texture) would otherwise add unused shaders to every decal material.
 */
class FDecalBoxVertexFactory final : public FLocalVertexFactory
{
	DECLARE_VERTEX_FACTORY_TYPE(FDecalBoxVertexFactory);

public:
	explicit FDecalBoxVertexFactory(const ERHIFeatureLevel::Type InFeatureLevel)
		: FLocalVertexFactory(InFeatureLevel, "FDecalBoxVertexFactory")
	{
	}

	static bool ShouldCompilePermutation(FVertexFactoryShaderPermutationParameters const& InParameters)
	{
		if (InParameters.MaterialParameters.MaterialDomain != MD_DeferredDecal)
		{
			return false;
		}

		for (const FDecalSceneProxy::FGetBoxShaderType GetShaderType : GetDecalBoxShaderTypes())
		{
			if (GetShaderType() == InParameters.ShaderType)
			{
				return true;
			}
		}
		return false;
	}
};

IMPLEMENT_VERTEX_FACTORY_PARAMETER_TYPE(FDecalBoxVertexFactory, SF_Vertex, FLocalVertexFactoryShaderParameters);

// No lighting, position only, ray tracing or skinning flags, the box only draws in the mesh decal passes.
IMPLEMENT_VERTEX_FACTORY_TYPE(FDecalBoxVertexFactory, "/Engine/Private/LocalVertexFactory.ush",
	  EVertexFactoryFlags::UsedWithMaterials
	| EVertexFactoryFlags::SupportsCachingMeshDrawCommands
	| EVertexFactoryFlags::SupportsGPUScene
	| EVertexFactoryFlags::SupportsManualVertexFetch
	| EVertexFactoryFlags::SupportsPSOPrecaching
);

/**
 * Binds the vertex streams of the decal box. Shared by the vertex factory of the draws and by the vertex declaration
 * of the precached PSOs, which must stay identical.
 */
static void BindDecalBoxVertexData(FStaticMeshVertexBuffers const& InBuffers, FLocalVertexFactory const* InVertexFactory, FLocalVertexFactory::FDataType& OutData)
{
	InBuffers.PositionVertexBuffer.BindPositionVertexBuffer(InVertexFactory, OutData);
	InBuffers.StaticMeshVertexBuffer.BindTangentVertexBuffer(InVertexFactory, OutData);
	InBuffers.StaticMeshVertexBuffer.BindPackedTexCoordVertexBuffer(InVertexFactory, OutData);
	InBuffers.StaticMeshVertexBuffer.BindLightMapVertexBuffer(InVertexFactory, OutData, 0);
	InBuffers.ColorVertexBuffer.BindColorVertexBuffer(InVertexFactory, OutData);
}

/**
 * Unit box [-1, 1] mesh shared by every decal primitive, with one vertex factory per feature level.
 * Sharing one vertex factory (and so one vertex factory uniform buffer) keeps the cached mesh draw commands of decals
 * with the same material identical, which drawing them in one instanced draw needs.
 * The index buffer uses the GCubeIndices winding, for which the default cull mode CM_CW culls the faces that point
 * towards the camera, so decal boxes draw their back faces.
 */
class FDecalBoxMesh : public FRenderResource
{
public:
	virtual void InitRHI(FRHICommandListBase& RHICmdList) override
	{
		// Buffers and vertex factories are created on first use, see EnsureVertexFactory.
	}

	void InitBuffers(FRHICommandListBase& RHICmdList)
	{
		constexpr int32 NumVertices = 8;

		Buffers.PositionVertexBuffer.Init(NumVertices);
		Buffers.StaticMeshVertexBuffer.Init(NumVertices, GDecalBoxNumTexCoords);
		Buffers.ColorVertexBuffer.Init(NumVertices);

		for (uint32 Z = 0; Z < 2; Z++)
		{
			for (uint32 Y = 0; Y < 2; Y++)
			{
				for (uint32 X = 0; X < 2; X++)
				{
					const uint32 VertexIndex = GetCubeVertexIndex(X, Y, Z);
					const FVector3f Position(X ? -1.0f : 1.0f, Y ? -1.0f : 1.0f, Z ? -1.0f : 1.0f);
					Buffers.PositionVertexBuffer.VertexPosition(VertexIndex) = Position;
					Buffers.StaticMeshVertexBuffer.SetVertexTangents(VertexIndex, FVector3f(1, 0, 0), FVector3f(0, 1, 0), FVector3f(0, 0, 1));
					Buffers.StaticMeshVertexBuffer.SetVertexUV(VertexIndex, 0, FVector2f(0.0f, 0.0f));
					Buffers.ColorVertexBuffer.VertexColor(VertexIndex) = FColor::White;
				}
			}
		}

		Buffers.SetOwnerName(TEXT("DecalBoxMesh"));
		Buffers.PositionVertexBuffer.InitResource(RHICmdList);
		Buffers.StaticMeshVertexBuffer.InitResource(RHICmdList);
		Buffers.ColorVertexBuffer.InitResource(RHICmdList);

		IndexBuffer.Indices.Append(GCubeIndices, UE_ARRAY_COUNT(GCubeIndices));
		IndexBuffer.InitResource(RHICmdList);
	}

	/** Creates the vertex factory of a feature level on first use (render thread, the RHI feature level is known by then). */
	void EnsureVertexFactory(FRHICommandListBase& RHICmdList, ERHIFeatureLevel::Type InFeatureLevel)
	{
		check(IsInRenderingThread());
		if (InFeatureLevel < 0 || InFeatureLevel >= ERHIFeatureLevel::Num || VertexFactories[InFeatureLevel])
		{
			return;
		}

		if (!bBuffersInitialized)
		{
			InitBuffers(RHICmdList);
			bBuffersInitialized = true;
		}

		{
			TUniquePtr<FDecalBoxVertexFactory>& VertexFactory = VertexFactories[InFeatureLevel];
			VertexFactory = MakeUnique<FDecalBoxVertexFactory>(InFeatureLevel);

			FLocalVertexFactory::FDataType Data;
			BindDecalBoxVertexData(Buffers, VertexFactory.Get(), Data);
			VertexFactory->SetData(RHICmdList, Data);
			VertexFactory->InitResource(RHICmdList);
		}
	}

	virtual void ReleaseRHI() override
	{
		for (TUniquePtr<FDecalBoxVertexFactory>& VertexFactory : VertexFactories)
		{
			if (VertexFactory)
			{
				VertexFactory->ReleaseResource();
				VertexFactory.Reset();
			}
		}

		if (bBuffersInitialized)
		{
			IndexBuffer.ReleaseResource();
			IndexBuffer.Indices.Empty();
			Buffers.PositionVertexBuffer.ReleaseResource();
			Buffers.StaticMeshVertexBuffer.ReleaseResource();
			Buffers.ColorVertexBuffer.ReleaseResource();
			bBuffersInitialized = false;
		}
	}

	const FLocalVertexFactory* GetVertexFactory(ERHIFeatureLevel::Type InFeatureLevel) const
	{
		if (InFeatureLevel < 0 || InFeatureLevel >= ERHIFeatureLevel::Num)
		{
			return nullptr;
		}
		return VertexFactories[InFeatureLevel].Get();
	}

	FStaticMeshVertexBuffers Buffers;
	FDynamicMeshIndexBuffer16 IndexBuffer;
	TUniquePtr<FDecalBoxVertexFactory> VertexFactories[ERHIFeatureLevel::Num];
	bool bBuffersInitialized = false;
};

static TGlobalResource<FDecalBoxMesh> GDecalBoxMesh;

FDecalLifetimeFade FDecalLifetimeFade::Make(const float InAbsSpawnTime, const float InFadeDuration, const float InFadeStartDelay, const float InFadeInDuration, const float InFadeInStartDelay)
{
	FDecalLifetimeFade Result;
	Result.SpawnTime = InAbsSpawnTime;
	if (InFadeDuration > 0.0f)
	{
		Result.FadeOutStartDelay = InFadeStartDelay;
		Result.FadeOutDuration = InFadeDuration;
	}
	if (InFadeInDuration > 0.0f)
	{
		Result.FadeInStartDelay = InFadeInStartDelay;
		Result.FadeInDuration = InFadeInDuration;
	}
	return Result;
}

FDecalLifetimeFade FDecalLifetimeFade::MakeFromNormalized(const float InInvFadeDuration, const float InFadeStartDelayNormalized, const float InInvFadeInDuration, const float InFadeInStartDelayNormalized)
{
	// The fade in default (1, 0) of FDeferredDecalProxy means no fade in.
	const bool bFadeOut = InInvFadeDuration > 0.0f;
	const bool bFadeIn = InInvFadeInDuration > 0.0f && !(InInvFadeInDuration == 1.0f && InFadeInStartDelayNormalized == 0.0f);
	const float FadeOutDuration = bFadeOut ? 1.0f / InInvFadeDuration : 0.0f;
	const float FadeInDuration = bFadeIn ? 1.0f / InInvFadeInDuration : 0.0f;
	const float FadeOutStart = bFadeOut ? InFadeStartDelayNormalized * FadeOutDuration - FadeOutDuration : 0.0f;
	const float FadeInStart = bFadeIn ? -InFadeInStartDelayNormalized * FadeInDuration : 0.0f;

	FDecalLifetimeFade Result;
	Result.SpawnTime = bFadeIn ? FadeInStart : FadeOutStart;
	Result.FadeOutStartDelay = bFadeOut ? FadeOutStart - Result.SpawnTime : 0.0f;
	Result.FadeOutDuration = FadeOutDuration;
	Result.FadeInDuration = FadeInDuration;
	return Result;
}

void FDecalLifetimeFade::Rebase(const float InSpawnTime)
{
	const float Shift = InSpawnTime - SpawnTime;
	SpawnTime = InSpawnTime;
	FadeOutStartDelay = FadeOutDuration > 0.0f ? FadeOutStartDelay - Shift : 0.0f;
	FadeInStartDelay = FadeInDuration > 0.0f ? FadeInStartDelay - Shift : 0.0f;
}

float FDecalLifetimeFade::Evaluate(const float InWorldTimeSeconds) const
{
	// Certain engine captures (e.g. environment reflection) don't have a tick. Default to fully opaque.
	if (InWorldTimeSeconds == 0.0f)
	{
		return 1.0f;
	}
	const float Age = InWorldTimeSeconds - SpawnTime;
	const float FadeOut = FadeOutDuration > 0.0f ? 1.0f - (Age - FadeOutStartDelay) / FadeOutDuration : 1.0f;
	const float FadeIn = FadeInDuration > 0.0f ? (Age - FadeInStartDelay) / FadeInDuration : 1.0f;
	return FMath::Clamp(FMath::Min(FadeOut, FadeIn), 0.0f, 1.0f);
}

namespace UE::Decal::Payload::Private
{
	/** Matches PackDecalHalf2 in DecalPayloadLayout.ush. */
	static float PackHalf2(const float InLow, const float InHigh)
	{
		// An infinite delay would give NaN in the shader.
		const FFloat16 Low(FMath::Clamp(InLow, -FFloat16::MaxF16Float, FFloat16::MaxF16Float));
		const FFloat16 High(FMath::Clamp(InHigh, -FFloat16::MaxF16Float, FFloat16::MaxF16Float));
		const uint32 Packed = uint32(Low.Encoded) | (uint32(High.Encoded) << 16);
		return FMath::AsFloat(Packed);
	}

	static void UnpackHalf2(const float InPacked, float& OutLow, float& OutHigh)
	{
		const uint32 Packed = FMath::AsUInt(InPacked);
		FFloat16 Low;
		Low.Encoded = uint16(Packed & 0xFFFFu);
		FFloat16 High;
		High.Encoded = uint16(Packed >> 16);
		OutLow = Low.GetFloat();
		OutHigh = High.GetFloat();
	}
}

void FDecalInstance::WritePayload(TArrayView<FVector4f> OutPayload) const
{
	using namespace UE::Decal::Payload;

	check(OutPayload.Num() >= NumFloat4s);
	OutPayload[ColorFloat4] = FVector4f(Color.R, Color.G, Color.B, Color.A);
	OutPayload[FadeFloat4] = FVector4f(
		LifetimeFade.SpawnTime,
		UE::Decal::Payload::Private::PackHalf2(LifetimeFade.FadeOutStartDelay, LifetimeFade.FadeOutDuration),
		UE::Decal::Payload::Private::PackHalf2(LifetimeFade.FadeInStartDelay, LifetimeFade.FadeInDuration),
		FadeScreenSize);
}

void FDecalInstance::ReadPayload(TConstArrayView<FVector4f> InPayload)
{
	using namespace UE::Decal::Payload;

	if (InPayload.Num() < NumFloat4s)
	{
		Color = FLinearColor::White;
		LifetimeFade = FDecalLifetimeFade();
		FadeScreenSize = 0.0f;
		return;
	}

	const FVector4f& PackedColor = InPayload[ColorFloat4];
	const FVector4f& PackedFade = InPayload[FadeFloat4];
	Color = FLinearColor(PackedColor.X, PackedColor.Y, PackedColor.Z, PackedColor.W);
	LifetimeFade.SpawnTime = PackedFade.X;
	UE::Decal::Payload::Private::UnpackHalf2(PackedFade.Y, LifetimeFade.FadeOutStartDelay, LifetimeFade.FadeOutDuration);
	UE::Decal::Payload::Private::UnpackHalf2(PackedFade.Z, LifetimeFade.FadeInStartDelay, LifetimeFade.FadeInDuration);
	FadeScreenSize = PackedFade.W;
}

FMatrix44f FDecalInstance::MakeLocalToPrimitive(const FTransform& InDecalToPrimitive, const FVector& InDecalSize)
{
	FTransform WithSize = InDecalToPrimitive;
	WithSize.SetScale3D(WithSize.GetScale3D() * InDecalSize);
	return FMatrix44f(WithSize.ToMatrixWithScale());
}

FDecalPrimitiveSceneProxyDesc::FDecalPrimitiveSceneProxyDesc()
{
	static const FCustomPrimitiveData EmptyCustomPrimitiveData;
	CustomPrimitiveData = &EmptyCustomPrimitiveData;
}

void FDecalPrimitiveSceneProxyDesc::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	if (AssignedDecalMaterial)
	{
		OutMaterials.Add(AssignedDecalMaterial);
	}
	// The proxy verifies the materials it draws with against this list (FPrimitiveSceneProxy::VerifyUsedMaterial), so the
	// default decal material a non decal assigned material falls back to is listed too. Owners report the assigned one only.
	if (DecalMaterial && DecalMaterial != AssignedDecalMaterial)
	{
		OutMaterials.Add(DecalMaterial);
	}
}

UMaterialInterface* FDecalSceneProxy::GetEffectiveDecalMaterial(UMaterialInterface* InMaterial)
{
	if (InMaterial)
	{
		const UMaterial* BaseMaterial = InMaterial->GetMaterial();
		if (BaseMaterial && BaseMaterial->MaterialDomain == MD_DeferredDecal)
		{
			return InMaterial;
		}
	}
	return UMaterial::GetDefaultMaterial(MD_DeferredDecal);
}

FBoxSphereBounds FDecalSceneProxy::GetUnitBoxLocalBounds()
{
	return FBoxSphereBounds(FVector::ZeroVector, FVector::OneVector, FMath::Sqrt(3.0f));
}

FBoxSphereBounds FDecalSceneProxy::GetInstancesLocalBounds(TConstArrayView<FDecalInstance> InInstances)
{
	if (InInstances.IsEmpty())
	{
		return GetUnitBoxLocalBounds();
	}

	FBox LocalBox(ForceInit);
	for (const FDecalInstance& Instance : InInstances)
	{
		LocalBox += GetUnitBoxLocalBounds().GetBox().TransformBy(FMatrix(Instance.LocalToPrimitive));
	}
	return FBoxSphereBounds(LocalBox);
}

/** Largest scale of the decal box face axes (local Y and Z), the axes the decal UVs span. */
static float GetInstanceFaceScale(FMatrix44f const& InLocalToPrimitive)
{
	return FMath::Max(InLocalToPrimitive.GetScaledAxis(EAxis::Y).Size(), InLocalToPrimitive.GetScaledAxis(EAxis::Z).Size());
}

void FDecalSceneProxy::InitProxyDesc(const FDecalDesc& InDecalDesc, FDecalPrimitiveSceneProxyDesc& OutProxyDesc)
{
	OutProxyDesc.SingleInstance = FDecalInstance();
	OutProxyDesc.SingleInstance.Color = InDecalDesc.DecalColor;
	OutProxyDesc.SingleInstance.FadeScreenSize = InDecalDesc.FadeScreenSize;
	if (InDecalDesc.bShouldFade)
	{
		OutProxyDesc.SingleInstance.LifetimeFade = FDecalLifetimeFade::Make(InDecalDesc.InitializationWorldTimeSeconds, InDecalDesc.FadeDuration, InDecalDesc.FadeStartDelay, InDecalDesc.FadeInDuration, InDecalDesc.FadeInStartDelay);
	}

	OutProxyDesc.DecalMaterial = GetEffectiveDecalMaterial(InDecalDesc.DecalMaterial);
	OutProxyDesc.AssignedDecalMaterial = InDecalDesc.DecalMaterial;
	OutProxyDesc.AdditionalStatObjectPtr = OutProxyDesc.DecalMaterial;

	// Draw visibility, owner-see and owners
	OutProxyDesc.bIsVisible = InDecalDesc.bDrawInGame;
	OutProxyDesc.bIsVisibleEditor = InDecalDesc.bDrawInEditor;
	OutProxyDesc.bIsHidden = false;
	OutProxyDesc.bIsHiddenEd = false;
	OutProxyDesc.bOnlyOwnerSee = InDecalDesc.bOnlyOwnerSee;
	OutProxyDesc.bOwnerNoSee = InDecalDesc.bOwnerNoSee;
	OutProxyDesc.ActorOwners = InDecalDesc.ActorOwners;
	// Decals have no precomputed visibility entry, the desc default (0) is the bit of some other primitive.
	OutProxyDesc.VisibilityId = INDEX_NONE;

	// Decals are drawn in the mesh decal passes only. They do not cast shadows, are not lit, are not in Lumen, distance
	// fields or ray tracing (the path tracer reads them from the decal scene extension), and cannot be clicked.
	OutProxyDesc.Mobility = EComponentMobility::Movable;
	OutProxyDesc.CastShadow = false;
	OutProxyDesc.bCastDynamicShadow = false;
	OutProxyDesc.bCastStaticShadow = false;
	OutProxyDesc.bCastContactShadow = false;
	OutProxyDesc.bCastVolumetricTranslucentShadow = false;
	OutProxyDesc.bAffectDynamicIndirectLighting = false;
	OutProxyDesc.bAffectIndirectLightingWhileHidden = false;
	OutProxyDesc.bAffectDistanceFieldLighting = false;
	OutProxyDesc.bVisibleInRayTracing = false;
	OutProxyDesc.bRenderInDepthPass = false;
	OutProxyDesc.bReceivesDecals = false;
	OutProxyDesc.bUseAsOccluder = false;
	OutProxyDesc.bSelectable = false;
	OutProxyDesc.bWantsSelectionOutline = false;
	OutProxyDesc.bHasPerInstanceHitProxies = false;
	OutProxyDesc.bRenderCustomDepth = false;
	OutProxyDesc.bSupportsWorldPositionOffsetVelocity = false;
	OutProxyDesc.LightingChannels.bChannel0 = false;
	OutProxyDesc.LightingChannels.bChannel1 = false;
	OutProxyDesc.LightingChannels.bChannel2 = false;
}

FDecalSceneProxy::FDecalSceneProxy(const FDecalPrimitiveSceneProxyDesc& InProxyDesc, const FDecalDesc& InDecalDesc)
	: FPrimitiveSceneProxy(InProxyDesc, InProxyDesc.DecalMaterial ? InProxyDesc.DecalMaterial->GetFName() : NAME_None)
	, DecalMaterial(InProxyDesc.DecalMaterial ? InProxyDesc.DecalMaterial : GetEffectiveDecalMaterial(InDecalDesc.DecalMaterial))
	, SortOrder(InDecalDesc.SortOrder)
	, InstanceSceneData(/*InbInstanceDataIsGPUOnly=*/InProxyDesc.NumGPUInstances > 0)
{
	bIsProjectedDecal = true;
	bWillEverBeLit = false;
	bVisibleInLumenScene = false;
	bSupportsDistanceFieldRepresentation = false;
	bStaticElementsAlwaysUseProxyPrimitiveUniformBuffer = true;
	bImplementsStreamableAssetGathering = true;
	bAllowApproximateOcclusion = true;

	EnableGPUSceneSupportFlags();

	MaterialRelevance = DecalMaterial->GetRelevance_Concurrent(GetScene().GetShaderPlatform());

	// Every decal is one instance with the decal values in its payload extension (UE::Decal::Payload).
	bGPUOnlyInstances = InProxyDesc.NumGPUInstances > 0;
	check(!bGPUOnlyInstances || InProxyDesc.Instances.IsEmpty());
	const bool bCPUMultiInstance = !bGPUOnlyInstances && InProxyDesc.Instances.Num() > 0;
	// Any explicit instance list (even of one) has its own instance transforms, single-instance primitives an identity one.
	bMultiInstance = bGPUOnlyInstances || bCPUMultiInstance;
	VisibilityOwnerComponentId = InProxyDesc.VisibilityOwnerComponentId;

	// Multi-instance draws fetch the instance count from the scene, the count may change without re-caching the draw commands.
	bDoesMeshBatchesUseSceneInstanceCount = bMultiInstance;

	const TConstArrayView<FDecalInstance> Instances = bCPUMultiInstance ? InProxyDesc.Instances : TConstArrayView<FDecalInstance>(&InProxyDesc.SingleInstance, 1);
	const int32 NumFloat4s = UE::Decal::Payload::NumFloat4s;

	FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
	FInstanceSceneDataBuffers::FWriteView InstanceData = InstanceSceneData.BeginWriteAccess(AccessTag);
	InstanceSceneData.SetPrimitiveLocalToWorld(FMatrix::Identity, AccessTag);
	InstanceData.Flags.bHasPerInstancePayloadExtension = true;
	InstanceData.NumPayloadExtensionFloat4s = NumFloat4s;
	InstanceData.InstanceLocalBounds.Add(FRenderBounds(FVector3f(-1.0f), FVector3f(1.0f)));
	if (bGPUOnlyInstances)
	{
		InstanceData.NumInstancesGPUOnly = InProxyDesc.NumGPUInstances;
	}
	else
	{
		InstanceData.InstanceToPrimitiveRelative.SetNumUninitialized(Instances.Num());
		InstanceData.InstancePayloadExtension.SetNumZeroed(Instances.Num() * NumFloat4s);
		if (bCPUMultiInstance)
		{
			InstanceLocalToPrimitive.Reserve(Instances.Num());
		}

		for (int32 InstanceIndex = 0; InstanceIndex < Instances.Num(); ++InstanceIndex)
		{
			const FDecalInstance& Instance = Instances[InstanceIndex];
			Instance.WritePayload(TArrayView<FVector4f>(InstanceData.InstancePayloadExtension.GetData() + InstanceIndex * NumFloat4s, NumFloat4s));
			InstanceData.InstanceToPrimitiveRelative[InstanceIndex] = FRenderTransform(Instance.LocalToPrimitive);
			if (bCPUMultiInstance)
			{
				// The cull mode of the draw comes from the primitive, a mirrored instance would draw its front faces.
				UE_CLOGF(Instance.LocalToPrimitive.Determinant() < 0.0f, LogTemp, Warning, "Decal primitive %ls: instance %d is mirrored relative to its primitive, it will not render correctly. Put mirrored decals in their own primitive.", *GetOwnerName().ToString(), InstanceIndex);
				InstanceLocalToPrimitive.Add(Instance.LocalToPrimitive);
				MaxInstanceFaceScale = FMath::Max(MaxInstanceFaceScale, GetInstanceFaceScale(Instance.LocalToPrimitive));
			}
		}
	}
	InstanceSceneData.EndWriteAccess(AccessTag);
	InstanceSceneData.ValidateData();

	SetupInstanceSceneDataBuffers(&InstanceSceneData);
}

void FDecalSceneProxy::OnTransformChanged(FRHICommandListBase& RHICmdList)
{
	FPrimitiveSceneProxy::OnTransformChanged(RHICmdList);
	UpdateInstanceTransforms();
}

void FDecalSceneProxy::UpdateInstanceTransforms()
{
	FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
	FInstanceSceneDataBuffers::FWriteView InstanceData = InstanceSceneData.BeginWriteAccess(AccessTag);
	InstanceSceneData.SetPrimitiveLocalToWorld(GetLocalToWorld(), AccessTag);
	if (!bGPUOnlyInstances)
	{
		if (InstanceLocalToPrimitive.IsEmpty())
		{
			// Single decal, the instance is the primitive (exact, no orthogonalization).
			for (FRenderTransform& InstanceToRelativeWorld : InstanceData.InstanceToPrimitiveRelative)
			{
				InstanceToRelativeWorld = InstanceData.PrimitiveToRelativeWorld;
			}
		}
		else
		{
			check(InstanceLocalToPrimitive.Num() == InstanceData.InstanceToPrimitiveRelative.Num());
			for (int32 InstanceIndex = 0; InstanceIndex < InstanceLocalToPrimitive.Num(); ++InstanceIndex)
			{
				InstanceData.InstanceToPrimitiveRelative[InstanceIndex] = InstanceSceneData.ComputeInstanceToPrimitiveRelative(InstanceLocalToPrimitive[InstanceIndex], AccessTag);
			}
		}
	}
	InstanceSceneData.EndWriteAccess(AccessTag);
}

void FDecalSceneProxy::SetDecalInstances_RenderThread(const int32 InFirstInstance, TConstArrayView<FDecalInstance> InInstances)
{
	check(IsInRenderingThread());
	if (bGPUOnlyInstances)
	{
		return;
	}

	const int32 NumFloat4s = UE::Decal::Payload::NumFloat4s;
	FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
	FInstanceSceneDataBuffers::FWriteView InstanceData = InstanceSceneData.BeginWriteAccess(AccessTag);
	const int32 NumInstances = InstanceData.InstanceToPrimitiveRelative.Num();
	for (int32 Index = 0; Index < InInstances.Num(); ++Index)
	{
		const int32 InstanceIndex = InFirstInstance + Index;
		if (!ensure(InstanceIndex >= 0 && InstanceIndex < NumInstances))
		{
			continue;
		}

		const FDecalInstance& Instance = InInstances[Index];
		Instance.WritePayload(TArrayView<FVector4f>(InstanceData.InstancePayloadExtension.GetData() + InstanceIndex * NumFloat4s, NumFloat4s));
		if (!InstanceLocalToPrimitive.IsEmpty())
		{
			InstanceLocalToPrimitive[InstanceIndex] = Instance.LocalToPrimitive;
			InstanceData.InstanceToPrimitiveRelative[InstanceIndex] = InstanceSceneData.ComputeInstanceToPrimitiveRelative(Instance.LocalToPrimitive, AccessTag);
			// Only grows, the largest scale of the instances that were replaced is not tracked.
			MaxInstanceFaceScale = FMath::Max(MaxInstanceFaceScale, GetInstanceFaceScale(Instance.LocalToPrimitive));
		}
	}
	InstanceSceneData.EndWriteAccess(AccessTag);
}

void FDecalSceneProxy::UpdateInstances(FSceneInterface& InScene, FPrimitiveSceneDesc& InPrimitiveSceneDesc, const int32 InFirstInstance, TArray<FDecalInstance>&& InInstances)
{
	FDecalSceneProxy* DecalProxy = static_cast<FDecalSceneProxy*>(InPrimitiveSceneDesc.GetSceneProxy());
	if (!DecalProxy || InInstances.IsEmpty())
	{
		return;
	}

	// The proxy lives until the render thread processes its removal, which is queued after this command.
	ENQUEUE_RENDER_COMMAND(FDecalSceneProxyUpdateInstances)(
		[DecalProxy, InFirstInstance, Instances = MoveTemp(InInstances)](FRHICommandListBase&)
		{
			DecalProxy->SetDecalInstances_RenderThread(InFirstInstance, Instances);
		});
	UE::StateStream::Primitive::UpdatePrimitiveInstances(InScene, &InPrimitiveSceneDesc);
}

int32 FDecalSceneProxy::GetNumDecalInstances() const
{
	return InstanceSceneData.GetNumInstances();
}

FDecalSceneProxy::~FDecalSceneProxy() = default;

SIZE_T FDecalSceneProxy::GetTypeHash() const
{
	static size_t UniquePointer;
	return reinterpret_cast<size_t>(&UniquePointer);
}

void FDecalSceneProxy::CreateRenderThreadResources(FRHICommandListBase& RHICmdList)
{
	FPrimitiveSceneProxy::CreateRenderThreadResources(RHICmdList);
	GDecalBoxMesh.EnsureVertexFactory(RHICmdList, GetScene().GetFeatureLevel());
}

const FLocalVertexFactory* FDecalSceneProxy::GetBoxVertexFactory(ERHIFeatureLevel::Type InFeatureLevel)
{
	return GDecalBoxMesh.GetVertexFactory(InFeatureLevel);
}

const FVertexFactoryType* FDecalSceneProxy::GetBoxVertexFactoryType()
{
	return &FDecalBoxVertexFactory::StaticType;
}

FPSOPrecacheVertexFactoryData FDecalSceneProxy::GetBoxPSOPrecacheVertexFactoryData()
{
	// PSOs are precached for the runtime switched feature level, which can be below the maximum one.
	const ERHIFeatureLevel::Type FeatureLevel = GetRuntimeSwitchedFeatureLevel();
	if (FDecalBoxVertexFactory::StaticType.SupportsManualVertexFetch(FeatureLevel))
	{
		return FPSOPrecacheVertexFactoryData(&FDecalBoxVertexFactory::StaticType);
	}

	// Without manual vertex fetch the vertex declaration is part of the PSO, and the default one of the vertex
	// factory has more texture coordinates than the box. The layout does not depend on the vertex count.
	FStaticMeshVertexBuffers Buffers;
	Buffers.PositionVertexBuffer.Init(1);
	Buffers.StaticMeshVertexBuffer.Init(1, GDecalBoxNumTexCoords);
	Buffers.ColorVertexBuffer.Init(1);

	FLocalVertexFactory::FDataType Data;
	BindDecalBoxVertexData(Buffers, nullptr, Data);

	FVertexDeclarationElementList Elements;
	FLocalVertexFactory::GetVertexElements(FeatureLevel, EVertexInputStreamType::Default, false, Data, Elements);
	return FPSOPrecacheVertexFactoryData(&FDecalBoxVertexFactory::StaticType, Elements);
}

const FMaterialRenderProxy* FDecalSceneProxy::GetDecalMaterialRenderProxy() const
{
	return DecalMaterial ? DecalMaterial->GetRenderProxy() : nullptr;
}

void FDecalSceneProxy::DrawStaticElements(FStaticPrimitiveDrawInterface* PDI)
{
	const FLocalVertexFactory* VertexFactory = GetBoxVertexFactory(GetScene().GetFeatureLevel());
	const FMaterialRenderProxy* MaterialRenderProxy = GetDecalMaterialRenderProxy();
	if (!VertexFactory || !MaterialRenderProxy)
	{
		return;
	}

	PDI->ReserveMemoryForMeshes(1);

	FMeshBatch Mesh;
	Mesh.VertexFactory = VertexFactory;
	Mesh.MaterialRenderProxy = MaterialRenderProxy;
	Mesh.ReverseCulling = IsLocalToWorldDeterminantNegative();
	Mesh.Type = PT_TriangleList;
	Mesh.DepthPriorityGroup = SDPG_World;
	Mesh.LODIndex = 0;
	Mesh.SegmentIndex = 0;
	Mesh.MeshIdInPrimitive = 0;
	Mesh.bCanApplyViewModeOverrides = false;
	Mesh.bUseForMaterial = true;
	Mesh.bUseForDepthPass = false;
	Mesh.bUseAsOccluder = false;
	Mesh.bSelectable = false;
	Mesh.CastShadow = false;
#if RHI_RAYTRACING
	Mesh.CastRayTracedShadow = false;
#endif

	FMeshBatchElement& BatchElement = Mesh.Elements[0];
	BatchElement.IndexBuffer = &GDecalBoxMesh.IndexBuffer;
	BatchElement.VertexFactoryUserData = VertexFactory->GetUniformBuffer();
	BatchElement.FirstIndex = 0;
	BatchElement.NumPrimitives = UE_ARRAY_COUNT(GCubeIndices) / 3;
	BatchElement.MinVertexIndex = 0;
	BatchElement.MaxVertexIndex = 7;
	// Multi-instance primitives draw all their instances, the count comes from the scene.
	BatchElement.NumInstances = bMultiInstance ? GetNumDecalInstances() : 1;
	BatchElement.bFetchInstanceCountFromScene = bMultiInstance;
	// Overlapping decals blend, their order inside an instanced draw must not change from frame to frame.
	BatchElement.bPreserveInstanceOrder = true;

	PDI->DrawMesh(Mesh, FLT_MAX);
}

FPrimitiveViewRelevance FDecalSceneProxy::GetViewRelevance(const FSceneView* View) const
{
	FPrimitiveViewRelevance Result;

	Result.bDrawRelevance = IsShown(View) && View->Family->EngineShowFlags.As<FPrimitiveShowFlags>().Decals;
	Result.bShadowRelevance = false;
	Result.bStaticRelevance = true;
	Result.bDynamicRelevance = false;
	Result.bRenderInMainPass = ShouldRenderInMainPass();
	Result.bRenderInDepthPass = false;
	Result.bUsesLightingChannels = false;
	Result.bRenderCustomDepth = false;
	Result.bTranslucentSelfShadow = false;
	Result.bVelocityRelevance = false;
	MaterialRelevance.SetPrimitiveViewRelevance(Result);

	// Projected decals draw only in the mesh decal passes (bDecal), never in a translucency pass. Decal domain materials
	// report translucent blend modes, so the material relevance sets the translucency bits, and every visible decal would
	// make the renderer count translucent primitives, run the translucency lighting volume and set up empty translucency
	// passes. Clear them here. Mesh decals keep them, a mesh can mix decal and translucent sections.
	Result.bNormalTranslucency = false;
	Result.bSeparateTranslucency = false;
	Result.bTranslucencyModulate = false;
	Result.bPostMotionBlurTranslucency = false;
	Result.bTranslucentSurfaceLighting = false;
	Result.bUsesSceneColorCopy = false;

	return Result;
}

bool FDecalSceneProxy::CanBeOccluded() const
{
	return true;
}

uint32 FDecalSceneProxy::GetMemoryFootprint() const
{
	return sizeof(*this) + GetAllocatedSize() + InstanceLocalToPrimitive.GetAllocatedSize();
}

void FDecalSceneProxy::GetStreamableRenderAssetInfo(const FBoxSphereBounds& InPrimitiveBounds, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamableRenderAssets) const
{
	if (!DecalMaterial)
	{
		return;
	}

	const TSharedPtr<const FMaterialCachedTexturesSamplingInfo> CachedSamplingInfo = DecalMaterial->GetCachedTexturesSamplingInfo();
	if (!CachedSamplingInfo)
	{
		return;
	}

	// Decal UVs span the projected box faces, 2 local units per UV. The proxy has no transform yet when the primitive is
	// registered, the streamer applies the primitive scale itself (see CanApplyStreamableRenderAssetScaleFactor), here
	// only the instance scale relative to the primitive is known.
	// Unknown GPU-only instance sizes, assume decals up to the size of the primitive bounds, which are already in world space.
	const float ComponentScaling = bGPUOnlyInstances ? (float)InPrimitiveBounds.SphereRadius : MaxInstanceFaceScale;
	const FMeshUVChannelInfo UVChannelData(2.0f);
	const EMaterialQualityLevel::Type QualityLevel = GetCurrentMaterialQualityLevelChecked();
	const int32 FirstAssetIndex = OutStreamableRenderAssets.Num();
	UE::MaterialEngine::GetStreamingRenderAssetPrimitiveInfo(*CachedSamplingInfo, InPrimitiveBounds, ComponentScaling, UVChannelData, QualityLevel, OutStreamableRenderAssets);

	if (bGPUOnlyInstances)
	{
		for (int32 AssetIndex = FirstAssetIndex; AssetIndex < OutStreamableRenderAssets.Num(); ++AssetIndex)
		{
			OutStreamableRenderAssets[AssetIndex].bAffectedByComponentScale = false;
		}
	}
}

HHitProxy* FDecalSceneProxy::CreateHitProxies(UPrimitiveComponent* Component, TArray<TRefCountPtr<HHitProxy>>& OutHitProxies)
{
	// Decal boxes are not clickable, they would steal clicks from the surfaces they project onto.
	return nullptr;
}

HHitProxy* FDecalSceneProxy::CreateHitProxies(IPrimitiveComponent* ComponentInterface, TArray<TRefCountPtr<HHitProxy>>& OutHitProxies)
{
	return nullptr;
}
