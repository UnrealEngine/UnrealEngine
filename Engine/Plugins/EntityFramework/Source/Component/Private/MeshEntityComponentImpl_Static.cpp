// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshEntityComponentImpl_Static.h"

#include "ExecutionManager.h"
#include "EntityMassHelper.h"
#include "MeshEntityComponent.h"
#include "MassEngineTypes.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "ObjectCacheEventSink.h"
#include "SceneInterface.h"
#include "StaticMeshSceneProxyDesc.h"
#include "NaniteSceneProxy.h"
#include "StaticMeshComponentHelper.h"
#include "StaticMeshResources.h"
#include "Engine/StaticMeshSocket.h"
#include "Assets/AssetTypes.h"
#include "VerseVM/VVMNames.h"
#include "StaticMeshComponentLODInfo.h"
#include "ShadowMap.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshEntityComponentImpl_Static)

void UMeshEntityComponentImpl_Static::BeginDestroy()
{
	Super::BeginDestroy();

#if WITH_EDITOR
	FObjectCacheEventSink::NotifyStaticMeshChanged_Concurrent(this);
#endif
}

void UMeshEntityComponentImpl_Static::InitializeMass(TNotNull<verse::entity*> Entity)
{
	UE::SceneGraphAPI::Mass::AddConstFragmentToShare(Entity, FInstancedStruct::Make(FMassStaticMeshFragment(GetStaticMesh())));
	UE::SceneGraphAPI::Mass::AddInitializationSignal(Entity, UE::Mass::Signals::MeshChanged);
}

void UMeshEntityComponentImpl_Static::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	if (UStaticMesh* StaticMesh = GetStaticMesh())
	{
		StaticMesh->GetUsedMaterials(OutMaterials, [this, StaticMesh](int32 Index) 
		{ 
			UMaterialInterface* Material = GetMaterial(Index);
			if (Material == nullptr)
			{
				Material = StaticMesh->GetMaterial(Index);
			}
			return Material;
		});
	}
}

#if WITH_EDITOR
void UMeshEntityComponentImpl_Static::OnMeshRebuild(bool bRenderDataChanged)
{
	// Invalidate vertex color + static lighting here (if any)
}

void UMeshEntityComponentImpl_Static::PreStaticMeshCompilation()
{
}

void UMeshEntityComponentImpl_Static::PostStaticMeshCompilation()
{
	RecreateRenderState();
}
#endif

UStaticMesh* UMeshEntityComponentImpl_Static::GetStaticMesh() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	return MeshComponent ? Cast<UStaticMesh>(MeshComponent->GetUEAsset()) : nullptr;
}

IPrimitiveComponent* UMeshEntityComponentImpl_Static::GetPrimitiveComponentInterface()
{
	return this;
}

void UMeshEntityComponentImpl_Static::InitializeSceneProxyDescDynamicProperties()
{
	Super::InitializeSceneProxyDescDynamicProperties();

	if (UStaticMesh* StaticMesh = GetStaticMesh())
	{
		SceneProxyDesc.StaticMesh = StaticMesh;
		if (const verse::mesh_component* MeshComponent = GetMeshComponent())
		{
			SceneProxyDesc.bCollisionEnabled = MeshComponent->IsCollidable();
		}
#if WITH_EDITOR
		SceneProxyDesc.TextureStreamingTransformScale = GetTransform().GetMaximumAxisScale();
#endif

		if (FStaticMeshRenderData* RenderData = StaticMesh->GetRenderData())
		{
			SceneProxyDesc.NaniteResources = RenderData->GetNaniteResources();
		}

		GetMaterialsFromComponent(OverrideMaterials);
		SceneProxyDesc.OverrideMaterials = OverrideMaterials;
	}
}

FPrimitiveSceneProxy* UMeshEntityComponentImpl_Static::CreateSceneProxy()
{
	if (UStaticMesh* StaticMesh = GetStaticMesh())
	{
		check(GetWorld());
		FSceneInterface* Scene = GetScene();
		
		check(Scene);

		InitializeSceneProxyDescDynamicProperties();

		check(SceneProxyDesc.Scene);
		check(SceneProxyDesc.Scene == Scene);
		check(SceneProxyDesc.World == Scene->GetWorld());
		check(SceneProxyDesc.FeatureLevel == Scene->GetFeatureLevel());
		check(SceneProxyDesc.ComponentId == PrimitiveSceneData.PrimitiveSceneId);

		FStaticMeshComponentHelper::ESceneProxyCreationError SceneProxyCreationError;
		return FStaticMeshComponentHelper::CreateSceneProxy<UMeshEntityComponentImpl_Static, /*bRenderDataReady=*/false>(*this, &SceneProxyCreationError);
	}

	return nullptr;
}

FPrimitiveSceneProxy* UMeshEntityComponentImpl_Static::CreateStaticMeshSceneProxy(const Nanite::FMaterialAudit& NaniteMaterials, bool bCreateNanite)
{
	check(GetWorld());
	check(SceneProxyDesc.Scene);

	if (bCreateNanite)
	{
		PrimitiveSceneData.SceneProxy = ::new Nanite::FSceneProxy(NaniteMaterials, SceneProxyDesc);
	}
	else
	{
		PrimitiveSceneData.SceneProxy = ::new FStaticMeshSceneProxy(SceneProxyDesc, false);
	}
	return PrimitiveSceneData.SceneProxy;
}

FBoxSphereBounds UMeshEntityComponentImpl_Static::ComputeBounds(const FTransform& LocalToWorld) const
{
	if (UStaticMesh* StaticMesh = GetStaticMesh())
	{
		// Graphics bounds.
		FBoxSphereBounds NewBounds = StaticMesh->GetBounds().TransformBy(LocalToWorld);
		return NewBounds;
	}
	else
	{
		return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector::ZeroVector, 0.f);
	}
}

void UMeshEntityComponentImpl_Static::CreateRenderState(FRegisterComponentContext* Context)
{
#if WITH_EDITOR
	FObjectCacheEventSink::NotifyStaticMeshChanged_Concurrent(this);
#endif

	Super::CreateRenderState(Context);
}

void UMeshEntityComponentImpl_Static::DestroyRenderState()
{
#if WITH_EDITOR
	FObjectCacheEventSink::NotifyStaticMeshChanged_Concurrent(this);
#endif

	Super::DestroyRenderState();
}

bool UMeshEntityComponentImpl_Static::ShouldCreateRenderState() const
{
	// It is especially important to avoid creating a render state for an invalid or compiling static mesh.
	// The shader compiler might try to replace materials on a component that has a render state but doesn't
	// even have a render proxy which would cause huge game-thread stalls in render state recreation code that
	// doesn't have to be run in the first place.
	if (GetStaticMesh() == nullptr)
	{
		UE_LOGF(LogStaticMesh, Verbose, "ShouldCreateRenderState returned false for %ls (StaticMesh is null)", *GetFullName());
		return false;
	}

	// The render state will be recreated after compilation finishes in case it is skipped here.
	if (GetStaticMesh()->IsCompiling())
	{
		UE_LOGF(LogStaticMesh, Verbose, "ShouldCreateRenderState returned false for %ls (StaticMesh is not ready)", *GetFullName());
		return false;
	}

	return true;
}

UStreamableRenderAsset* UMeshEntityComponentImpl_Static::GetStreamableNaniteAsset() const
{
	UStaticMesh* StaticMesh = GetStaticMesh();

	if (StaticMesh == nullptr || !StaticMesh->HasValidNaniteData() || !StaticMesh->GetStreamableResourceState().bSupportsStreaming)
	{
		return nullptr;
	}

	return StaticMesh;
}

void UMeshEntityComponentImpl_Static::GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const
{
	UStaticMesh* StaticMesh = GetStaticMesh();

	if (!StaticMesh || StaticMesh->IsCompiling() || !(StaticMesh->HasValidRenderData() || StaticMesh->HasValidNaniteData()))
	{
		return;
	}

	const FBoxSphereBounds& Bounds = GetBounds();

	const int32 NumMaterials = StaticMesh->GetStaticMaterials().Num();
	for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
	{
		FPrimitiveMaterialInfo MaterialData;

		MaterialData.Material = FStaticMeshComponentHelper::GetMaterial(*this, MaterialIndex, false);
		MaterialData.UVChannelData = StaticMesh->GetUVChannelData(MaterialIndex);
		MaterialData.PackedRelativeBox = PackedRelativeBox_Identity;

		if (MaterialData.IsValid())
		{
			LevelContext.ProcessMaterial(Bounds, MaterialData, 1.0f, OutStreamingRenderAssets, false);
		}
	}

	if (StaticMesh->RenderResourceSupportsStreaming() && (StaticMesh->GetRenderAssetType() == EStreamableRenderAssetType::StaticMesh))
	{
		const float TexelFactor = IsRegistered() ? Bounds.SphereRadius * 2.f : 0.f;
		OutStreamingRenderAssets.Emplace(StaticMesh, Bounds, TexelFactor, PackedRelativeBox_Identity, true, false);
	}
}

int32 UMeshEntityComponentImpl_Static::GetMaterialSlotIndex(FName InMaterialSlotName) const
{
	if (UStaticMesh* StaticMesh = GetStaticMesh())
	{
		const TArray<FStaticMaterial>& MaterialsArray = StaticMesh->GetStaticMaterials();
		for (int32 MaterialIndex = 0; MaterialIndex < MaterialsArray.Num(); ++MaterialIndex)
		{
			if (InMaterialSlotName == MaterialsArray[MaterialIndex].MaterialSlotName)
			{
				return MaterialIndex;
			}
		}
	}

	return INDEX_NONE;
}

float UMeshEntityComponentImpl_Static::GetStreamingScale() const
{
	return GetTransform().GetMaximumAxisScale();
}

void UMeshEntityComponentImpl_Static::SetParameterFromProperty(const FProperty* InProperty)
{
	if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(InProperty))
	{
		verse::mesh_component* MeshComponent = GetMeshComponent();
		if (verse::material* Material = Cast<verse::material>(ObjectProperty->GetObjectPropertyValue_InContainer(MeshComponent)))
		{
			if (int32 SlotIndex = GetMaterialSlotIndex(Verse::Names::UEPropToVerseFName(ObjectProperty->GetFName())); SlotIndex != INDEX_NONE)
			{
				MeshComponent->SetMaterial(Material, SlotIndex);
			}
		}
	}
}

int32 UMeshEntityComponentImpl_Static::GetNumMaterials() const
{
	if (UStaticMesh* StaticMesh = GetStaticMesh())
	{
		return StaticMesh->GetStaticMaterials().Num();
	}
	return 0;
}

UMaterialInterface* UMeshEntityComponentImpl_Static::GetMaterial(int32 MaterialIndex) const
{
	return GetMaterial(MaterialIndex, false);
}

UMaterialInterface* UMeshEntityComponentImpl_Static::GetNaniteAuditMaterial(int32 MaterialIndex) const
{
	return GetMaterial(MaterialIndex, true);
}

bool UMeshEntityComponentImpl_Static::UseNaniteOverrideMaterials(bool bDoingMaterialAudit) const
{
	return Nanite::FNaniteResourcesHelper::UseNaniteOverrideMaterials(*this, bDoingMaterialAudit);
}

bool UMeshEntityComponentImpl_Static::ShouldCreateNaniteProxy(Nanite::FMaterialAudit* OutNaniteMaterials) const
{
	return Nanite::FNaniteResourcesHelper::ShouldCreateNaniteProxy(SceneProxyDesc, OutNaniteMaterials);
}

UMaterialInterface* UMeshEntityComponentImpl_Static::GetMaterial(int32 MaterialIndex, bool bDoingNaniteMaterialAudit) const
{
	return FStaticMeshComponentHelper::GetMaterial(*this, MaterialIndex, bDoingNaniteMaterialAudit);
}

const Nanite::FResources* UMeshEntityComponentImpl_Static::GetNaniteResources() const
{
	if (GetStaticMesh() && GetStaticMesh()->GetRenderData())
	{
		return GetStaticMesh()->GetRenderData()->GetNaniteResources();
	}
	return nullptr;
}

UBodySetup* UMeshEntityComponentImpl_Static::GetBodySetup() const
{
	if (const UStaticMesh* StaticMesh = GetStaticMesh())
	{
		return StaticMesh->GetBodySetup();
	}

	return nullptr;
}

bool UMeshEntityComponentImpl_Static::GetSocketTransform(FName InSocketName, FTransform& OutTransform, bool bWorldSpace) const
{
	const UStaticMesh* StaticMesh = GetStaticMesh();
	if (!StaticMesh)
	{
		return false;
	}

	const UStaticMeshSocket* Socket = StaticMesh->FindSocket(InSocketName);
	if (!Socket)
	{
		return false;
	}

	const FTransform SocketLocal(Socket->RelativeRotation, Socket->RelativeLocation, Socket->RelativeScale);
	OutTransform = bWorldSpace ? SocketLocal * GetTransform() : SocketLocal;
	return true;
}

bool UMeshEntityComponentImpl_Static::HasSocket(FName InSocketName) const
{
	const UStaticMesh* StaticMesh = GetStaticMesh();
	return StaticMesh != nullptr && StaticMesh->FindSocket(InSocketName) != nullptr;
}

bool UMeshEntityComponentImpl_Static::IsDisallowNanite() const
{
	return SceneProxyDesc.IsDisallowNanite();
}

bool UMeshEntityComponentImpl_Static::IsForceDisableNanite() const
{
	return SceneProxyDesc.IsForceDisableNanite();
}

bool UMeshEntityComponentImpl_Static::IsForceNaniteForMasked() const
{
	return SceneProxyDesc.IsForceNaniteForMasked();
}

int32 UMeshEntityComponentImpl_Static::GetForcedLodModel() const
{
	return SceneProxyDesc.GetForcedLodModel();
}

int32 UMeshEntityComponentImpl_Static::GetWorldPositionOffsetDisableDistance() const
{
	return SceneProxyDesc.GetWorldPositionOffsetDisableDistance();
}

bool UMeshEntityComponentImpl_Static::EvaluateWorldPositionOffsetInRayTracing() const
{
	return SceneProxyDesc.EvaluateWorldPositionOffsetInRayTracing();
}

float UMeshEntityComponentImpl_Static::GetNanitePixelProgrammableDistance() const
{
	return SceneProxyDesc.GetNanitePixelProgrammableDistance();
}

bool UMeshEntityComponentImpl_Static::GetOverrideMinLOD() const
{
	return SceneProxyDesc.bOverrideMinLOD;
}

int32 UMeshEntityComponentImpl_Static::GetMinLOD() const
{
	return SceneProxyDesc.MinLOD;
}

bool UMeshEntityComponentImpl_Static::GetForceNaniteForMasked() const
{
	return SceneProxyDesc.bForceNaniteForMasked;
}

#if WITH_EDITORONLY_DATA
bool UMeshEntityComponentImpl_Static::IsDisplayNaniteFallbackMesh() const
{
	return SceneProxyDesc.IsDisplayNaniteFallbackMesh();
}
#endif

bool UMeshEntityComponentImpl_Static::HasValidNaniteData() const
{
	return Nanite::FNaniteResourcesHelper::HasValidNaniteData(*this);
}

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
void UMeshEntityComponentImpl_Static::CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams)
{
	FStaticMeshComponentHelper::CollectPSOPrecacheData(*this, BasePrecachePSOParams, OutParams);
}
#endif
