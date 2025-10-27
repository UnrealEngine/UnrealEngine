// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MassEntityElementTypes.h"
#include "Engine/StaticMesh.h"

#include "MassEngineMeshFragments.generated.h"

#define UE_API MASSENGINE_API

/**
 * Fragment holding a pointer to the static mesh associated to the entity
 */
USTRUCT()
struct FMassStaticMeshFragment : public FMassConstSharedFragment
{
	GENERATED_BODY()

	FMassStaticMeshFragment() = default;
	UE_API explicit FMassStaticMeshFragment(TNotNull<const UStaticMesh*> InMesh);

	UPROPERTY(Transient, VisibleAnywhere, Category=Debug)
	TWeakObjectPtr<const UStaticMesh> Mesh;

	UPROPERTY(Transient, VisibleAnywhere, Category = Debug)
	TArray<TWeakObjectPtr<UMaterialInterface>> OverrideMaterials;
};

#undef UE_API