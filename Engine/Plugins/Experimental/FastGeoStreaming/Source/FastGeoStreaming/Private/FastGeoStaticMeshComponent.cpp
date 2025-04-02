// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoStaticMeshComponent.h"
#include "FastGeoContainer.h"
#include "FastGeoLog.h"
#include "AI/Navigation/NavCollisionBase.h"
#include "AI/Navigation/NavigationRelevantData.h"
#include "Materials/MaterialRelevance.h"
#include "SceneInterface.h"
#include "MeshComponentHelper.h"
#include "PrimitiveComponentHelper.h"
#include "StaticMeshComponentHelper.h"
#include "Rendering/NaniteResourcesHelper.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "NaniteVertexFactory.h"
#include "StaticMeshSceneProxy.h"

#if WITH_EDITOR
#include "ObjectCacheEventSink.h"
#endif

const FFastGeoElementType FFastGeoStaticMeshComponentBase::Type(&FFastGeoPrimitiveComponent::Type);

FFastGeoStaticMeshComponentBase::FFastGeoStaticMeshComponentBase(int32 InComponentIndex, FFastGeoElementType InType)
	: Super(InComponentIndex, InType)
{
}

void FFastGeoStaticMeshComponentBase::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	// Serialize persistent data from FFastGeoStaticMeshComponentBase
	Ar << OverrideMaterials;

	// Serialize persistent data from FStaticMeshSceneProxyDesc
	FStaticMeshSceneProxyDesc& SceneProxyDesc = GetStaticMeshSceneProxyDesc();
	Ar << SceneProxyDesc.StaticMesh;
	Ar << SceneProxyDesc.OverlayMaterial;
	Ar << SceneProxyDesc.MaterialSlotsOverlayMaterial;
	Ar << SceneProxyDesc.OverlayMaterialMaxDrawDistance;
	Ar << SceneProxyDesc.ForcedLodModel;
	Ar << SceneProxyDesc.MinLOD;
	Ar << SceneProxyDesc.WorldPositionOffsetDisableDistance;
	Ar << SceneProxyDesc.NanitePixelProgrammableDistance;
	Ar << SceneProxyDesc.DistanceFieldSelfShadowBias;
	Ar << SceneProxyDesc.DistanceFieldIndirectShadowMinVisibility;
	Ar << SceneProxyDesc.StaticLightMapResolution;
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bReverseCulling);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bEvaluateWorldPositionOffset);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bOverrideMinLOD);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bCastDistanceFieldIndirectShadow);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bOverrideDistanceFieldSelfShadowBias);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bEvaluateWorldPositionOffsetInRayTracing);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bSortTriangles);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bDisallowNanite);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bForceDisableNanite);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bForceNaniteForMasked);
}

const Nanite::FResources* FFastGeoStaticMeshComponentBase::GetNaniteResources() const
{
	if (GetStaticMesh() && GetStaticMesh()->GetRenderData())
	{
		return GetStaticMesh()->GetRenderData()->NaniteResourcesPtr.Get();
	}
	return nullptr;
}

FLinearColor FFastGeoStaticMeshComponentBase::GetDebugColorImp() const
{
	return GetOwnerComponentCluster()->IsA<FFastGeoHLOD>() ? FColor::Blue : FColor::Cyan;
}

UBodySetup* FFastGeoStaticMeshComponentBase::GetBodySetup() const
{
	return GetStaticMesh() ? GetStaticMesh()->GetBodySetup() : nullptr;
}

bool FFastGeoStaticMeshComponentBase::IsNavigationRelevant() const
{
	return FStaticMeshComponentHelper::IsNavigationRelevant(*this);
}

FBox FFastGeoStaticMeshComponentBase::GetNavigationBounds() const
{
	return FStaticMeshComponentHelper::GetNavigationBounds(*this);
}

void FFastGeoStaticMeshComponentBase::GetNavigationData(FNavigationRelevantData& Data) const
{
	FStaticMeshComponentHelper::GetNavigationData(*this, Data);
}

bool FFastGeoStaticMeshComponentBase::DoCustomNavigableGeometryExport(FNavigableGeometryExport& GeomExport) const
{
	return FStaticMeshComponentHelper::DoCustomNavigableGeometryExport(*this, GeomExport);
}

bool FFastGeoStaticMeshComponentBase::ShouldExportAsObstacle(const UNavCollisionBase& InNavCollision) const
{
	return InNavCollision.IsDynamicObstacle();
}

int32 FFastGeoStaticMeshComponentBase::GetNumMaterials() const
{
	return GetStaticMesh() ? GetStaticMesh()->GetStaticMaterials().Num() : 0;
}

FMaterialRelevance FFastGeoStaticMeshComponentBase::GetMaterialRelevance(ERHIFeatureLevel::Type InFeatureLevel) const
{
	return FMeshComponentHelper::GetMaterialRelevance(*this, InFeatureLevel);
}

UMaterialInterface* FFastGeoStaticMeshComponentBase::GetMaterial(int32 MaterialIndex) const
{
	return GetMaterial(MaterialIndex, false);
}

UMaterialInterface* FFastGeoStaticMeshComponentBase::GetNaniteAuditMaterial(int32 MaterialIndex) const
{
	return GetMaterial(MaterialIndex, true);
}

bool FFastGeoStaticMeshComponentBase::UseNaniteOverrideMaterials(bool bDoingMaterialAudit) const
{
	return Nanite::FNaniteResourcesHelper::UseNaniteOverrideMaterials(*this, bDoingMaterialAudit);
}

UMaterialInterface* FFastGeoStaticMeshComponentBase::GetMaterial(int32 MaterialIndex, bool bDoingNaniteMaterialAudit) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoStaticMeshComponentBase::GetMaterial)

	UMaterialInterface* OutMaterial = nullptr;

	// If we have a base materials array, use that
	if (OverrideMaterials.IsValidIndex(MaterialIndex) && OverrideMaterials[MaterialIndex])
	{
		OutMaterial = OverrideMaterials[MaterialIndex];
	}
	// Otherwise get from static mesh
	else if (GetStaticMesh())
	{
		OutMaterial = GetStaticMesh()->GetMaterial(MaterialIndex);
	}

	if (OutMaterial)
	{
		//@note FH: temporary preemptive PostLoad until zenloader load ordering improvements
		// This is still necessary when PrecachePSOs is called in PostLoad (check if we should add a test that we are in the GT).
		OutMaterial->ConditionalPostLoad();

		// If we have a nanite override, use that
		if (UseNaniteOverrideMaterials(bDoingNaniteMaterialAudit))
		{
			UMaterialInterface* NaniteOverride = OutMaterial->GetNaniteOverride();
			OutMaterial = NaniteOverride != nullptr ? NaniteOverride : OutMaterial;
		}
	}

	return OutMaterial;
}

const FCollisionResponseContainer& FFastGeoStaticMeshComponentBase::GetCollisionResponseToChannels() const
{
	return BodyInstance.GetResponseToChannels();
}

bool FFastGeoStaticMeshComponentBase::HasValidNaniteData() const
{
	return Nanite::FNaniteResourcesHelper::HasValidNaniteData(*this);
}

#if WITH_EDITOR
void FFastGeoStaticMeshComponentBase::InitializeSceneProxyDescFromComponent(UActorComponent* Component)
{
	UStaticMeshComponent* StaticMeshComponent = CastChecked<UStaticMeshComponent>(Component);
	FStaticMeshSceneProxyDesc& SceneProxyDesc = GetStaticMeshSceneProxyDesc();
	SceneProxyDesc.InitializeFromStaticMeshComponent(StaticMeshComponent);
}

void FFastGeoStaticMeshComponentBase::InitializeFromComponent(UActorComponent* Component)
{
	Super::InitializeFromComponent(Component);

	UStaticMeshComponent* StaticMeshComponent = CastChecked<UStaticMeshComponent>(Component);
	OverrideMaterials = StaticMeshComponent->OverrideMaterials;
	LocalBounds = GetStaticMesh()->GetBounds();
	WorldBounds = LocalBounds.TransformBy(WorldTransform);
}

UClass* FFastGeoStaticMeshComponentBase::GetEditorProxyClass() const
{
	return UFastGeoStaticMeshComponentEditorProxy::StaticClass();
}

void FFastGeoStaticMeshComponentBase::ResetSceneProxyDescUnsupportedProperties()
{
	Super::ResetSceneProxyDescUnsupportedProperties();

	// Unsupported properties
	FStaticMeshSceneProxyDesc& SceneProxyDesc = GetStaticMeshSceneProxyDesc();
	SceneProxyDesc.LODData = TArrayView<struct FStaticMeshComponentLODInfo>();
	SceneProxyDesc.LODParentPrimitive = nullptr;
	SceneProxyDesc.MeshPaintTexture = nullptr;
	SceneProxyDesc.MeshPaintTextureCoordinateIndex = 0;
#if STATICMESH_ENABLE_DEBUG_RENDERING
	SceneProxyDesc.bDrawMeshCollisionIfComplex = false;
	SceneProxyDesc.bDrawMeshCollisionIfSimple = false;
#endif
	SceneProxyDesc.bDisplayNaniteFallbackMesh = false;
	SceneProxyDesc.SectionIndexPreview = INDEX_NONE;
	SceneProxyDesc.MaterialIndexPreview = INDEX_NONE;
	SceneProxyDesc.SelectedEditorMaterial = INDEX_NONE;
	SceneProxyDesc.SelectedEditorSection = INDEX_NONE;

	// Properties that will be initialized by InitializeSceneProxyDescDynamicProperties
	SceneProxyDesc.NaniteResources = nullptr;
	SceneProxyDesc.BodySetup = nullptr;
	SceneProxyDesc.MaterialRelevance = FMaterialRelevance();
	SceneProxyDesc.bUseProvidedMaterialRelevance = false;
}
#endif

void FFastGeoStaticMeshComponentBase::ApplyWorldTransform(const FTransform& InTransform)
{
	Super::ApplyWorldTransform(InTransform);

	WorldBounds = LocalBounds.TransformBy(WorldTransform);
}

void FFastGeoStaticMeshComponentBase::InitializeSceneProxyDescDynamicProperties()
{
	Super::InitializeSceneProxyDescDynamicProperties();

	// Initialize non-serialized properties
	FStaticMeshSceneProxyDesc& SceneProxyDesc = GetStaticMeshSceneProxyDesc();
	SceneProxyDesc.OverrideMaterials = OverrideMaterials;
	SceneProxyDesc.NaniteResources = GetNaniteResources();
	SceneProxyDesc.BodySetup = GetBodySetup();
	SceneProxyDesc.SetMaterialRelevance(GetMaterialRelevance(GetScene()->GetFeatureLevel()));
	SceneProxyDesc.SetCollisionResponseToChannels(GetCollisionResponseToChannels());

	// Add LODData support
	// Add LODParentPrimitive support
	// Add MeshPaintTexture/MeshPaintTextureCoordinateIndex support
}

FPrimitiveSceneProxy* FFastGeoStaticMeshComponentBase::CreateSceneProxy(ESceneProxyCreationError* OutError)
{
	check(GetWorld());
	FSceneInterface* Scene = GetScene();
	UStaticMesh* StaticMesh = GetStaticMesh();
	check(Scene);
	check(StaticMesh);
	check(StaticMesh->GetRenderData());
	check(StaticMesh->GetRenderData()->IsInitialized());
	check(!StaticMesh->IsCompiling()); // Todo: Wait with creation of proxy till stopped compiling.

	if (OutError)
	{
		*OutError = ESceneProxyCreationError::None;
	}

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	const EPSOPrecachePriority PSOPrecachePriority = GetStaticMeshComponentBoostPSOPrecachePriority();
	if (CheckPSOPrecachingAndBoostPriority(PSOPrecachePriority) && (GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::DelayUntilPSOPrecached))
	{
		UE_LOG(LogFastGeoStreaming, Verbose, TEXT("Skipping CreateSceneProxy for FastGeoStaticMeshComponent of %s (component PSOs are still compiling)"), *GetOwnerComponentCluster()->GetName());
		if (OutError)
		{
			*OutError = ESceneProxyCreationError::WaitingPSOs;
		}
		return nullptr;
	}
#endif

	InitializeSceneProxyDescDynamicProperties();

	const FStaticMeshSceneProxyDesc& SceneProxyDesc = GetStaticMeshSceneProxyDesc();
	check(SceneProxyDesc.Scene);
	check(SceneProxyDesc.Scene == Scene);
	check(SceneProxyDesc.World == Scene->GetWorld());
	check(SceneProxyDesc.FeatureLevel == Scene->GetFeatureLevel());
	check(SceneProxyDesc.ComponentId == GetPrimitiveSceneId());

	Nanite::FMaterialAudit MaterialAudit;
	if (SceneProxyDesc.ShouldCreateNaniteProxy(&MaterialAudit))
	{
		PrimitiveSceneData.SceneProxy = ::new Nanite::FSceneProxy(MaterialAudit, SceneProxyDesc);
	}
	else
	{
		PrimitiveSceneData.SceneProxy = ::new FStaticMeshSceneProxy(SceneProxyDesc, false);
	}
	return PrimitiveSceneData.SceneProxy;
}

FPrimitiveMaterialPropertyDescriptor FFastGeoStaticMeshComponentBase::GetUsedMaterialPropertyDesc(ERHIFeatureLevel::Type FeatureLevel) const
{
	return FPrimitiveComponentHelper::GetUsedMaterialPropertyDesc(*this, FeatureLevel);
}

void FFastGeoStaticMeshComponentBase::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	FStaticMeshComponentHelper::GetUsedMaterials(*this, OutMaterials, bGetDebugMaterials);
}

void FFastGeoStaticMeshComponentBase::GetDefaultMaterialSlotsOverlayMaterial(TArray<TObjectPtr<UMaterialInterface>>& OutMaterialSlotOverlayMaterials) const
{
	//We add null entry for every section of every LOD, this is a requirement for the MeshComponent this class derived from
	OutMaterialSlotOverlayMaterials.Reset();
	if (GetStaticMesh())
	{
		const TArray<FStaticMaterial>& StaticMaterials = GetStaticMesh()->GetStaticMaterials();
		for (const FStaticMaterial& StaticMaterial : StaticMaterials)
		{
			OutMaterialSlotOverlayMaterials.Add(StaticMaterial.OverlayMaterialInterface);
		}
	}
}

void FFastGeoStaticMeshComponentBase::GetMaterialSlotsOverlayMaterial(TArray<TObjectPtr<UMaterialInterface>>& OutMaterialSlotOverlayMaterials) const
{
	//Add all the component override
	const FStaticMeshSceneProxyDesc& SceneProxyDesc = GetStaticMeshSceneProxyDesc();
	OutMaterialSlotOverlayMaterials = SceneProxyDesc.MaterialSlotsOverlayMaterial;

	//Get the asset material slot overlay material
	TArray<TObjectPtr<UMaterialInterface>> AssetMaterialSlotOverlayMaterials;
	GetDefaultMaterialSlotsOverlayMaterial(AssetMaterialSlotOverlayMaterials);

	//For each slot not override by the component set the asset slot value
	for (int32 SlotIndex = 0; SlotIndex < AssetMaterialSlotOverlayMaterials.Num(); ++SlotIndex)
	{
		if (!OutMaterialSlotOverlayMaterials.IsValidIndex(SlotIndex))
		{
			OutMaterialSlotOverlayMaterials.AddZeroed();
		}
		//If the component did not already override this slot index put the asset value
		if (!OutMaterialSlotOverlayMaterials[SlotIndex])
		{
			OutMaterialSlotOverlayMaterials[SlotIndex] = AssetMaterialSlotOverlayMaterials[SlotIndex];
		}
	}
}

UStaticMesh* FFastGeoStaticMeshComponentBase::GetStaticMesh() const
{
	return GetStaticMeshSceneProxyDesc().StaticMesh;
}

UMaterialInterface* FFastGeoStaticMeshComponentBase::GetOverlayMaterial() const
{
	return GetStaticMeshSceneProxyDesc().OverlayMaterial;
}

bool FFastGeoStaticMeshComponentBase::IsReverseCulling() const
{
	return GetStaticMeshSceneProxyDesc().IsReverseCulling();
}

bool FFastGeoStaticMeshComponentBase::IsDisallowNanite() const
{
	return GetStaticMeshSceneProxyDesc().IsDisallowNanite();
}

bool FFastGeoStaticMeshComponentBase::IsForceDisableNanite() const
{
	return GetStaticMeshSceneProxyDesc().IsForceDisableNanite();
}

bool FFastGeoStaticMeshComponentBase::IsForceNaniteForMasked() const
{
	return GetStaticMeshSceneProxyDesc().IsForceNaniteForMasked();
}

int32 FFastGeoStaticMeshComponentBase::GetForcedLodModel() const
{
	return GetStaticMeshSceneProxyDesc().GetForcedLodModel();
}

#if WITH_EDITORONLY_DATA
bool FFastGeoStaticMeshComponentBase::IsDisplayNaniteFallbackMesh() const
{
	return GetStaticMeshSceneProxyDesc().IsDisplayNaniteFallbackMesh();
}
#endif

//~ Begin IPhysicsBodyInstanceOwner interface
UPhysicalMaterial* FFastGeoStaticMeshComponentBase::GetPhysicalMaterial() const
{
	if (UMaterialInterface* Material = GetMaterial(0))
	{
		return Material->GetPhysicalMaterial();
	}
	return nullptr;
}

void FFastGeoStaticMeshComponentBase::GetComplexPhysicalMaterials(TArray<UPhysicalMaterial*>& OutPhysMaterials, TArray<FPhysicalMaterialMaskParams>* OutPhysMaterialMasks) const
{
	if (BodyInstance.GetPhysMaterialOverride() != nullptr)
	{
		OutPhysMaterials.SetNum(1);
		OutPhysMaterials[0] = BodyInstance.GetPhysMaterialOverride();
		check(!OutPhysMaterials[0] || OutPhysMaterials[0]->IsValidLowLevel());
	}
	else
	{
		// See if the Material has a PhysicalMaterial
		const int32 NumMaterials = GetNumMaterials();
		OutPhysMaterials.SetNum(NumMaterials);

		if (OutPhysMaterialMasks)
		{
			OutPhysMaterialMasks->SetNum(NumMaterials);
		}

		for (int32 MatIdx = 0; MatIdx < NumMaterials; MatIdx++)
		{
			UPhysicalMaterial* PhysMat = GEngine->DefaultPhysMaterial;
			UMaterialInterface* Material = GetMaterial(MatIdx);
			if (Material)
			{
				PhysMat = Material->GetPhysicalMaterial();
			}

			OutPhysMaterials[MatIdx] = PhysMat;

			if (OutPhysMaterialMasks)
			{
				UPhysicalMaterialMask* PhysMatMask = nullptr;
				UMaterialInterface* PhysMatMap = nullptr;

				if (Material)
				{
					PhysMatMask = Material->GetPhysicalMaterialMask();
					if (PhysMatMask)
					{
						PhysMatMap = Material;
					}
				}

				(*OutPhysMaterialMasks)[MatIdx].PhysicalMaterialMask = PhysMatMask;
				(*OutPhysMaterialMasks)[MatIdx].PhysicalMaterialMap = PhysMatMap;
			}
		}
	}
}
//~ End IPhysicsBodyInstanceOwner interface


#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
void FFastGeoStaticMeshComponentBase::CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams)
{
	FStaticMeshComponentHelper::CollectPSOPrecacheData(*this, BasePrecachePSOParams, OutParams);
}
#endif

#if WITH_EDITOR

void UFastGeoStaticMeshComponentEditorProxy::NotifyRenderStateChanged()
{
	Super::NotifyRenderStateChanged();

	FObjectCacheEventSink::NotifyStaticMeshChanged_Concurrent(this);
}

//~ Begin IStaticMeshComponent interface
void UFastGeoStaticMeshComponentEditorProxy::OnMeshRebuild(bool bRenderDataChanged)
{
}

void UFastGeoStaticMeshComponentEditorProxy::PreStaticMeshCompilation()
{
}

void UFastGeoStaticMeshComponentEditorProxy::PostStaticMeshCompilation()
{
}

UStaticMesh* UFastGeoStaticMeshComponentEditorProxy::GetStaticMesh() const
{
	return GetComponent<ComponentType>().GetStaticMesh();
}
//~ End IStaticMeshComponent interface

#endif

const FFastGeoElementType FFastGeoStaticMeshComponent::Type(&FFastGeoStaticMeshComponentBase::Type);

FFastGeoStaticMeshComponent::FFastGeoStaticMeshComponent(int32 InComponentIndex, FFastGeoElementType InType)
	: Super(InComponentIndex, InType)
{
}