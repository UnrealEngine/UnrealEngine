// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FastGeoComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/EngineTypes.h"
#include "PrimitiveSceneInfoData.h"
#include "PrimitiveSceneProxy.h"
#include "RenderCommandFence.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/PhysicsBodyInstanceOwnerInterface.h"
#include "Chaos/ChaosUserEntity.h"
#include "Templates/DontCopy.h"

class FRegisterComponentContext;
class FPrimitiveSceneProxy;
class UPrimitiveComponent;
class URuntimeVirtualTexture;
class UFastGeoContainer;
class FFastGeoPrimitiveComponent;
class FFastGeoDestroyRenderStateContext;
struct FPrimitiveSceneDesc;
struct FPrimitiveSceneProxyDesc;
struct FPSOPrecacheParams;
enum class EPSOPrecachePriority : uint8;

class FFastGeoPhysicsBodyInstanceOwner : public FChaosUserDefinedEntity, public IPhysicsBodyInstanceOwner
{
public:
	FFastGeoPhysicsBodyInstanceOwner();
	virtual ~FFastGeoPhysicsBodyInstanceOwner() = default;

	/** Returns the IPhysicsBodyInstanceOwner based on the provided FChaosUserDefinedEntity */
	static IPhysicsBodyInstanceOwner* GetPhysicsBodyInstanceOwner(FChaosUserDefinedEntity* InUserDefinedEntity);

	//~ Begin FChaosUserDefinedEntity interface
	TWeakObjectPtr<UObject> GetOwnerObject() override;
	//~ End FChaosUserDefinedEntity interface

	//~ Begin IPhysicsBodyInstanceOwner interface
	virtual bool IsStaticPhysics() const override;
	virtual UObject* GetSourceObject() const override;
	virtual ECollisionResponse GetCollisionResponseToChannel(ECollisionChannel Channel) const override;
	virtual UPhysicalMaterial* GetPhysicalMaterial() const override;
	virtual void GetComplexPhysicalMaterials(TArray<UPhysicalMaterial*>& OutPhysMaterials, TArray<FPhysicalMaterialMaskParams>* OutPhysMaterialMasks) const override;
	//~ End IPhysicsBodyInstanceOwner interface

private:
	void Uninitialize();
	void Initialize(FFastGeoPrimitiveComponent* InOwner);

	FFastGeoPrimitiveComponent* OwnerComponent;
	TWeakObjectPtr<UFastGeoContainer> OwnerContainer;
	static const FName NAME_FastGeoPhysicsBodyInstanceOwner;

	friend class FFastGeoPrimitiveComponent;
	friend class FFastGeoInstancedStaticMeshComponent;
};

class FASTGEOSTREAMING_API FFastGeoPrimitiveComponent : public FFastGeoComponent, public IPrimitiveComponent
{
public:
	typedef FFastGeoComponent Super;

	/** Static type identifier for this element class */
	static const FFastGeoElementType Type;

	FFastGeoPrimitiveComponent(int32 InComponentIndex = INDEX_NONE, FFastGeoElementType InType = Type);
	virtual ~FFastGeoPrimitiveComponent() = default;
	FFastGeoPrimitiveComponent(const FFastGeoPrimitiveComponent& Other);

	TArray<URuntimeVirtualTexture*> const& GetRuntimeVirtualTextures() const { return RuntimeVirtualTextures; }
	bool IsFirstPersonRelevant() const;

	FPrimitiveComponentId GetPrimitiveSceneId() const { return PrimitiveSceneData.PrimitiveSceneId; }
	virtual UObject const* AdditionalStatObject() const { return nullptr; }
		
	FMatrix GetRenderMatrix() const;

	// Used by FStaticMeshComponentHelper/FInstancedStaticMeshComponentHelper
	FTransform GetComponentTransform() const { return GetTransform(); }

#if WITH_EDITOR
	virtual void NotifyRenderStateChanged();
#endif
	bool IsDrawnInGame() const;
	bool CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority NewPSOPrecachePriority = EPSOPrecachePriority::High);
	bool IsPSOPrecaching() const;
	void SetCollisionEnabled(bool bInCollisionEnabled);
	void SetCustomPrimitiveData(TConstArrayView<float> InCustomPrimitiveData);
	void UpdateVisibility();
	EComponentMobility::Type GetMobility() const;

	//~ Begin IPrimitiveComponent interface
	virtual bool IsRenderStateDirty() const override;
	virtual bool IsRenderStateCreated() const override;
	virtual bool ShouldCreateRenderState() const override;
	virtual bool IsRegistered() const override;
	virtual bool IsUnreachable() const override;
	virtual bool IsStaticMobility() const override;
	virtual bool IsMipStreamingForced() const override;
	virtual UWorld* GetWorld() const override;
	virtual FSceneInterface* GetScene() const override;
	virtual FPrimitiveSceneProxy* GetSceneProxy() const override;
	virtual void MarkRenderStateDirty() override;
	virtual void DestroyRenderState() override;
	virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	virtual FString GetName() const override;
	virtual FString GetFullName() const override;
	virtual FTransform GetTransform() const override;
	virtual const FBoxSphereBounds& GetBounds() const override;
	float GetLastRenderTimeOnScreen() const override;
	virtual void GetPrimitiveStats(FPrimitiveStats& PrimitiveStats) const override;
	virtual UObject* GetUObject() override;
	virtual const UObject* GetUObject() const override;
	virtual void PrecachePSOs() override;
	virtual UObject* GetOwner() const override;
	virtual FString GetOwnerName() const override;
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FRenderAssetOwnerStreamingState& GetStreamingState() const override;
	virtual ULevel* GetComponentLevel() const override;
	virtual IPrimitiveComponent* GetLODParentPrimitive() const override;
	virtual float GetMinDrawDistance() const override;
	virtual float GetStreamingScale() const override;
	virtual void OnRenderAssetFirstLodChange(const UStreamableRenderAsset* RenderAsset, int32 FirstLodIndex) override;
	virtual UStreamableRenderAsset* GetStreamableNaniteAsset() const override;
	virtual void GetStreamableRenderAssetInfo(TArray<FStreamingRenderAssetPrimitiveInfo>& StreamableRenderAssets) const override;
	virtual void GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const override;
#if WITH_EDITOR
	virtual HHitProxy* CreateMeshHitProxy(int32 SectionIndex, int32 MaterialIndex) override;
#endif // WITH_EDITOR
	virtual HHitProxy* CreatePrimitiveHitProxies(TArray<TRefCountPtr<HHitProxy> >& OutHitProxies) override;
	//~ End IPrimitiveComponent interface

	//~ Begin FFastGeoComponent interface
	virtual void Serialize(FArchive& Ar) override;
	virtual void InitializeDynamicProperties() override;
	virtual void OnAsyncCreatePhysicsState() override;
	virtual void OnAsyncDestroyPhysicsStateBegin_GameThread() override;
	virtual void OnAsyncDestroyPhysicsStateEnd_GameThread() override;
	virtual void OnAsyncDestroyPhysicsState() override;
	virtual bool IsCollisionEnabled() const override;
	virtual void ApplyWorldTransform(const FTransform& InTransform) override;
	virtual void DestroyRenderState(FFastGeoDestroyRenderStateContext* Context) override;
	virtual void MarkPrecachePSOsRequired() override;
#if WITH_EDITOR
	virtual void InitializeFromComponent(UActorComponent* Component) override;
#endif
	//~End FFastGeoComponent interface

	//~ Begin Materials
	virtual UMaterialInterface* GetMaterial(int32 ElementIndex) const = 0;
	virtual int32 GetNumMaterials() const = 0;
	UE_DEPRECATED(5.7, "Please use GetUsedMaterialPropertyDesc with EShaderPlatform argument and not ERHIFeatureLevel::Type")
	FPrimitiveMaterialPropertyDescriptor GetUsedMaterialPropertyDesc(ERHIFeatureLevel::Type FeatureLevel) const;
	FPrimitiveMaterialPropertyDescriptor GetUsedMaterialPropertyDesc(EShaderPlatform InShaderPlatform) const;
	//~ End Materials

	//~ Begin Navigation
	virtual bool IsNavigationRelevant() const;
	virtual bool ShouldSkipNavigationDirtyAreaOnAddOrRemove() { return false; }
	virtual FBox GetNavigationBounds() const;
	virtual void GetNavigationData(FNavigationRelevantData& OutData) const;
	virtual EHasCustomNavigableGeometry::Type HasCustomNavigableGeometry() const;
	virtual bool DoCustomNavigableGeometryExport(FNavigableGeometryExport& GeomExport) const { return true; }
	//~ End Navigation

	
protected:
	virtual FPrimitiveSceneProxyDesc& GetSceneProxyDesc() = 0;
	virtual const FPrimitiveSceneProxyDesc& GetSceneProxyDesc() const = 0;
#if WITH_EDITOR
	virtual void InitializeSceneProxyDescFromComponent(UActorComponent* Component) = 0;
	virtual void ResetSceneProxyDescUnsupportedProperties();
#endif
	virtual void InitializeSceneProxyDescDynamicProperties();
	virtual FPrimitiveSceneProxy* CreateSceneProxy(ESceneProxyCreationError* OutError) = 0;
	FPrimitiveSceneDesc BuildSceneDesc();

	//~ Begin Physics
	virtual bool IsStaticPhysics() const;
	virtual UObject* GetSourceObject() const;
	virtual UPhysicalMaterial* GetPhysicalMaterial() const { return nullptr; }
	virtual void GetComplexPhysicalMaterials(TArray<UPhysicalMaterial*>& OutPhysMaterials, TArray<FPhysicalMaterialMaskParams>* OutPhysMaterialMasks) const {}
	virtual ECollisionResponse GetCollisionResponseToChannel(ECollisionChannel Channel) const;
	//~ End Navigation

protected:
	// Persistent data
	FTransform LocalTransform;
	FTransform WorldTransform;
	FBoxSphereBounds LocalBounds;
	FBoxSphereBounds WorldBounds;
	uint8 bIsVisible : 1 = true;
	uint8 bStaticWhenNotMoveable : 1 = true;
	uint8 bFillCollisionUnderneathForNavmesh : 1 = false;
	uint8 bRasterizeAsFilledConvexVolume : 1 = false;
	uint8 bCanEverAffectNavigation : 1 = false;
	FCustomPrimitiveData CustomPrimitiveData;
	TEnumAsByte<enum EDetailMode> DetailMode = EDetailMode::DM_Low;
	TEnumAsByte<EHasCustomNavigableGeometry::Type> bHasCustomNavigableGeometry = EHasCustomNavigableGeometry::No;
	FBodyInstance BodyInstance;
	TArray<URuntimeVirtualTexture*> RuntimeVirtualTextures;

	// Runtime Data (transient)
	FFastGeoPhysicsBodyInstanceOwner BodyInstanceOwner;
	FPrimitiveSceneInfoData PrimitiveSceneData{};
	/** Payload used to release BodyInstance resources in asynchronous mode (see OnAsyncDestroyPhysicsState). */
	TOptional<FBodyInstance::FAsyncTermBodyPayload> AsyncTermBodyPayload;

private:
	bool ShouldRenderProxyFallbackToDefaultMaterial() const;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
public:
	virtual void OnPrecacheFinished(int32 JobSetThatJustCompleted) override;

protected:
	void RequestRecreateRenderStateWhenPSOPrecacheFinished(const FGraphEventArray& PSOPrecacheCompileEvents);
	void SetupPrecachePSOParams(FPSOPrecacheParams& Params);
	virtual void CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams) {}

	// Cached array of material PSO requests which can be used to boost the priority
	TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
	// Atomic int used to track the last PSO precache events
	std::atomic<int> LatestPSOPrecacheJobSetCompleted = 0;
	int32 LatestPSOPrecacheJobSet = 0;
	// Helper flag to check if PSOs have been precached already
	std::atomic<bool> bPSOPrecacheCalled = false;
	std::atomic<bool> bPSOPrecacheRequired = false;
	// PSOs requested priority
	std::atomic<EPSOPrecachePriority> PSOPrecacheRequestPriority = EPSOPrecachePriority::Medium;
	static_assert((int)EPSOPrecachePriority::Highest < 1 << 2);
#endif

	TUniquePtr<FRWLock> Lock;

	friend class FFastGeoComponentCluster;
	friend class FPrimitiveComponentHelper;
	friend class FFastGeoPhysicsBodyInstanceOwner;
	friend class UFastGeoContainer;
};
