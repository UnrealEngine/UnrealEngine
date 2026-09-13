// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "CompositeEditorLibrary.generated.h"

class AActor;
class ACompositeActor;
class ACompositeDepthMeshActor;
class ACompositeMeshActor;
class ACompositeSkySphereActor;
class UCompositeLayerPlate;
class UCompositeLayerBase;
class UCompositePassBase;
class UMaterialInterface;

/** Editable pass lists exposed by Composite layers. */
UENUM(BlueprintType)
enum class ECompositeEditorPassGroup : uint8
{
	Layer,
	Media,
};

/**
 * Editor scripting helpers for authoring Composite setups.
 */
UCLASS()
class UCompositeEditorLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Create a Composite actor through its editor actor factory, including its default layer stack. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API ACompositeActor* CreateDefaultCompositeActor();

	/**
	 * Register an actor as a plate composite mesh and apply the same material defaults used by the Composite panel.
	 *
	 * Material assignment respects the editor's Automatically Apply Material setting and configured material type.
	 * Existing registrations are left in place and refreshed.
	 *
	 * @return True when the actor is registered with the plate.
	 */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API bool AddCompositeMeshWithEditorDefaults(UCompositeLayerPlate* Plate, AActor* Actor);

	/** Apply the configured editor material default without changing plate membership. Useful for refreshing an existing registration. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API bool ApplyCompositeMeshMaterialWithEditorDefaults(UCompositeLayerPlate* Plate, AActor* Actor);

	/** Create a camera-aligned Composite Mesh actor and register it with the plate using editor defaults. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API ACompositeMeshActor* CreateAndAddCompositeMeshActor(UCompositeLayerPlate* Plate);

	/** Create a Composite Depth Mesh actor and register it with the plate. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API ACompositeDepthMeshActor* CreateAndAddCompositeDepthMeshActor(UCompositeLayerPlate* Plate);

	/** Create a Composite Sky Sphere initialized with the plate's source texture. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API ACompositeSkySphereActor* CreateSkySphereForPlate(UCompositeLayerPlate* Plate);

	/** Add an instanced layer with transactional ownership and a unique display name. An index of -1 appends it. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API UCompositeLayerBase* AddLayer(
		ACompositeActor* CompositeActor,
		TSubclassOf<UCompositeLayerBase> LayerClass,
		int32 Index = -1);

	/** Move a layer to a top-to-bottom stack index. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API bool MoveLayer(ACompositeActor* CompositeActor, UCompositeLayerBase* Layer, int32 NewIndex);

	/** Remove a layer and run its normal cleanup behavior. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API bool RemoveLayer(ACompositeActor* CompositeActor, UCompositeLayerBase* Layer);

	/** Add a compatible instanced pass to a layer pass group. An index of -1 appends it. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API UCompositePassBase* AddPass(
		UCompositeLayerBase* Layer,
		TSubclassOf<UCompositePassBase> PassClass,
		ECompositeEditorPassGroup Group = ECompositeEditorPassGroup::Layer,
		int32 Index = -1);

	/** Move a pass, optionally between a Plate's Layer and Media pass groups. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API bool MovePass(
		UCompositeLayerBase* Layer,
		UCompositePassBase* Pass,
		ECompositeEditorPassGroup NewGroup,
		int32 NewIndex);

	/** Remove a pass from its owning layer or Plate pass group. */
	UFUNCTION(BlueprintCallable, Category = "Composite|Editor")
	static COMPOSITEEDITOR_API bool RemovePass(UCompositeLayerBase* Layer, UCompositePassBase* Pass);

private:
	static UMaterialInterface* ResolveDefaultCompositeMeshMaterial();
};
