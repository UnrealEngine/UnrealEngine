// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Components/StaticMeshComponent.h"
#include "CompositeMediaProfileConsumer.h"

#include "CompositeDepthMeshComponent.generated.h"

#define UE_API COMPOSITE_API

UCLASS(MinimalAPI, ClassGroup = Composite, editinlinenew, HideCategories = (Transform, Tags, Cooking, Physics, LOD, AssetUserData, Navigation), PrioritizeCategories = ("Composite"), meta = (BlueprintSpawnableComponent))
class UCompositeDepthMeshComponent : public UStaticMeshComponent, public ICompositeMediaProfileConsumer
{
	GENERATED_UCLASS_BODY()

public:

	//~ Begin ICompositeMediaProfileConsumer interface
	UE_API virtual void GetActiveMediaProfileTextures(TArray<UTexture*>& OutTextures) const override;
	//~ End ICompositeMediaProfileConsumer interface

	//~ Begin UObject interface
	UE_API virtual void PostLoad() override;
	UE_API virtual void BeginDestroy() override;
	//~ End UObject interface

	//~ Begin UActorComponent interface
	UE_API virtual void OnComponentCreated() override;
	UE_API virtual void OnRegister() override;
	UE_API virtual void OnUnregister() override;
	//~ End UActorComponent interface

#if WITH_EDITOR
	/**
	 * Does the assigned mesh's layout match GridResolution? Inferred from the asset name, where generation
	 * records the resolution. False for a generated grid built for another resolution, legacy uniform ones
	 * included, and for no mesh at all. A mesh from anywhere else reports true: it is an intentional override
	 * whose layout this component has no say over.
	 */
	UE_API bool IsGridMeshUpToDate() const;

	/**
	 * Build the grid mesh for the current GridResolution and assign it. Nothing is generated at the default
	 * resolution, which the plugin ships, or when a previously generated asset is found. Editing
	 * GridResolution leaves the mesh stale until this runs: generation is too expensive to redo per keystroke.
	 *
	 * @return False, leaving the assigned mesh alone, when GridResolution is over the grid vertex budget or the
	 *         asset could not be created. The reason is logged to LogComposite.
	 */
	UE_API bool GenerateGridMesh();

	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostTransacted(const FTransactionObjectEvent& InTransactionEvent) override;
#endif

	/**
	 * Planar grid mesh cell counts. Lower resolutions trade reconstruction detail for performance.
	 *
	 * Raise this to the depth texture resolution when the material samples depth with nearest filtering.
	 * Vertices sit on cell centers, which coincide with texel centers only where the depth texture resolution
	 * divided by this resolution is odd; the default is half the plate, an even factor of two, whose vertices
	 * land back on texel boundaries where a nearest fetch resolves arbitrarily.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Composite", meta = (ClampMin = "1", UIMin = "1", ClampMax = "4096", UIMax = "4096"))
	FIntVector2 GridResolution;

	/* Depth texture sent to material. */
	UPROPERTY(EditAnywhere, Category = "Composite", meta = (AllowedClasses = "/Script/Engine.Texture2D, /Script/Engine.Texture2DDynamic, /Script/Engine.TextureRenderTarget2D, /Script/MediaAssets.MediaTexture"))
	TObjectPtr<UTexture> DepthTexture;

	/* Scale factor sent to material, to convert depth units into Unreal units. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Composite")
	float ScaleFactor = 1.0f;

protected:
	UE_API virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

private:
	/* Convert material to MID and update its parameters. */
	void UpdateMaterial();
};

#undef UE_API
