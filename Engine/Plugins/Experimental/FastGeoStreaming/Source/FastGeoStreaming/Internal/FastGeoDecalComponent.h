// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "FastGeoComponent.h"
#include "Decals/DecalBatching.h"
#include "Decals/DecalDesc.h"
#include "Engine/TimerHandle.h"
#include "SceneProxies/DecalSceneProxy.h"

class FASTGEOSTREAMING_API FFastGeoDecalComponent : public FFastGeoComponent, public FDecalPrimitiveOwnerComponent
{
public:
	typedef FFastGeoComponent Super;

	/** Static type identifier for this element class */
	static const FFastGeoElementType Type;

	FFastGeoDecalComponent(int32 InComponentIndex = INDEX_NONE, FFastGeoElementType InType = Type);
	FFastGeoDecalComponent(const FFastGeoDecalComponent& Other);
	virtual ~FFastGeoDecalComponent() = default;

	/** True when the decal can share a primitive: no lifespan (fade out or destroy after fade) and no owner-see. */
	bool CanBatch() const;

	/**
	 * Whether decals run their lifetime fade in InWorld: game and PIE worlds, not editor worlds. Decides the runtime
	 * bShouldFade, the serialized one is computed when the cell is built in the editor and is always false.
	 */
	static bool ShouldFadeInWorld(const UWorld* InWorld);

	/** Number of decals drawn by the primitive of this component. */
	int32 GetNumBatchedDecals() const { return 1 + BatchedDecals.Num(); }

#if WITH_EDITOR
	/**
	 * Adds the decals of InOther as more instances on this component when they can be batched.
	 * Returns false otherwise, and always when FastGeo.Decal.Batching is 0.
	 */
	bool TryMerge(FFastGeoDecalComponent const& InOther);

	void NotifyRenderStateChanged();
#endif

	//~ Begin IPrimitiveComponent interface
	virtual bool IsRenderStateCreated() const override;
	virtual bool IsRenderStateDirty() const override;
	virtual bool ShouldCreateRenderState() const override;
	virtual bool IsRegistered() const override;
	virtual bool IsUnreachable() const override;
	virtual UWorld* GetWorld() const override;
	virtual FSceneInterface* GetScene() const override;
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override;
	virtual void MarkRenderStateDirty() override;
	virtual void DestroyRenderState() override;
	virtual FString GetName() const override;
	virtual FString GetFullName() const override;
	virtual FTransform GetTransform() const override;
	virtual const FBoxSphereBounds& GetBounds() const override;
	virtual UObject* GetUObject() override;
	virtual const UObject* GetUObject() const override;
	virtual void PrecachePSOs() override;
	virtual UObject* GetOwner() const override;
	virtual FString GetOwnerName() const override;
	virtual FRenderAssetOwnerStreamingState& GetStreamingState() const override;
	//~ End IPrimitiveComponent interface

	//~ Begin FDecalPrimitiveOwnerComponent interface
	virtual FDecalPrimitive const* GetDecalPrimitive() const override { return DecalPrimitive; }
	//~ End FDecalPrimitiveOwnerComponent interface

	//~ Begin FFastGeoComponent interface
	virtual void ForEachMaterial(TFunctionRef<void(UMaterialInterface*, bool bIsNaniteOverride)> Func) const override;
	virtual void Serialize(FArchive& Ar) override;
	virtual void ApplyWorldTransform(const FTransform& InTransform) override;
	virtual bool ShouldComponentAddToRenderScene() const override;
	virtual void CreateRenderState(FRegisterComponentContext* Context) override;
	virtual void DestroyRenderState(FFastGeoDestroyRenderStateContext* Context) override;
	virtual void UpdateVisibility() override;
#if WITH_EDITOR
	virtual void InitializeFromComponent(UActorComponent* Component) override;
#endif
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	virtual bool ShouldPrecachePSOs() const override;
	virtual void PrecachePSOs_Concurrent() override;
	virtual FPSOPrecacheComponentData& GetPSOPrecacheComponentData() override { return PSOPrecacheComponentData; }
	virtual const FPSOPrecacheComponentData& GetPSOPrecacheComponentData() const override { return PSOPrecacheComponentData; }
#endif
	//~ End FFastGeoComponent interface

protected:
	FBoxSphereBounds CalcBounds() const;
	FTransform GetTransformIncludingDecalSize() const;
	FDecalPrimitive* CreateDecalPrimitive(ESceneProxyCreationError& OutError);
	void InitializeSceneProxyDescDynamicProperties();
	void UpdateVisibilityInternal();
	void SetLifeSpan(const float InLifeSpan);
	void OnLifeSpanExpired();

private:
	/** One decal of the primitive of the component, the values that may differ between the decals sharing it. */
	struct FBatchedDecal
	{
		/** Decal to world including the decal size, before and after the world transform of the container. */
		FTransform LocalTransform;
		FTransform WorldTransform;
		FLinearColor Color = FLinearColor::White;
		float FadeScreenSize = 0.0f;
		float FadeDuration = 0.0f;
		float FadeStartDelay = 0.0f;
		float FadeInDuration = 0.0f;
		float FadeInStartDelay = 0.0f;

		friend FArchive& operator<<(FArchive& Ar, FBatchedDecal& InOutDecal)
		{
			Ar << InOutDecal.LocalTransform;
			Ar << InOutDecal.WorldTransform;
			Ar << InOutDecal.Color;
			Ar << InOutDecal.FadeScreenSize;
			Ar << InOutDecal.FadeDuration;
			Ar << InOutDecal.FadeStartDelay;
			Ar << InOutDecal.FadeInDuration;
			Ar << InOutDecal.FadeInStartDelay;
			return Ar;
		}
	};

	/** The decal of this component itself, in the form of the decals merged into it. */
	FBatchedDecal MakeBatchedDecal() const;

	// Persistent data
	FVector DecalSize;
	FDecalDesc DecalDesc{};
	uint8 bIsVisible : 1 = true;
	uint8 bDestroyOwnerAfterFade : 1 = false;
	/** The decals merged into this component when the cell was built (TryMerge), drawn after the decal of the component itself. */
	TArray<FBatchedDecal> BatchedDecals;

	// Transient runtime state
	uint8 bFadeCompleted : 1 = false;
	FDecalPrimitive* DecalPrimitive = nullptr;
	FTimerHandle TimerHandle_DestroyDecalComponent;
	float LifetimeFadeSpawnTime = -1.0f;

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	/** All PSO related data for the component */
	FPSOPrecacheComponentData PSOPrecacheComponentData;
#endif
};
