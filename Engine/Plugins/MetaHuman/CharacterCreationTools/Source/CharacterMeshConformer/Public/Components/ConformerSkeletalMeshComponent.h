// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SkeletalMeshComponent.h"

#include "ConformerSkeletalMeshComponent.generated.h"

#define UE_API CHARACTERMESHCONFORMER_API

/**
 * A skeletal mesh component that automatically conforms its mesh to match
 * the skeletal mesh of its parent component.
 *
 * Set ConformerClass and ReferenceMesh, attach to a skeletal mesh component,
 * and the conformer will bind automatically when the skeletal mesh is assigned.
 * Call UpdateConformer() whenever the parent mesh changes shape.
 */
UCLASS()
class UConformerSkeletalMeshComponent : public USkeletalMeshComponent
{
	GENERATED_BODY()

public:
	UE_API UConformerSkeletalMeshComponent();

	// ~Begin USkeletalMeshComponent interface
	UE_API virtual void SetSkeletalMesh(class USkeletalMesh* NewMesh, bool bReinitPose = true) override;
	// ~End USkeletalMeshComponent interface

	/** Recompute the conformed vertex positions from the parent's current mesh. */
	UE_API void UpdateConformer(bool bInRebuildRenderData);

	/** @return true if the conformer has been created and bound successfully. */
	UE_API bool IsConformerBound() const;

	/** Draws the conformer's diagnostics in this component's space; see UMeshConformer::DrawDebug. */
	UE_API void DrawConformerDebug(class FPrimitiveDrawInterface* PDI) const;

public:

	/** The conformer class to instantiate when the skeletal mesh is assigned. */
	UPROPERTY(EditAnywhere, Category = "Conformer")
	TSubclassOf<class UMeshConformer> ConformerClass;

	/** The reference/archetype mesh used to compute the binding. */
	UPROPERTY(EditAnywhere, Category = "Conformer")
	TObjectPtr<class USkeletalMesh> ReferenceMesh;

private:

	/** Creates and binds the conformer instance from ConformerClass, ReferenceMesh and the current skeletal mesh. */
	void InitConformer();

private:

	UPROPERTY(Transient)
	TObjectPtr<class UMeshConformer> Conformer;
};

#undef UE_API