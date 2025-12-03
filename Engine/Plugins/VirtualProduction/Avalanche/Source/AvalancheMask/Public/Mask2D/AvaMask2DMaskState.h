// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaMaskTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "AvaMask2DMaskState.generated.h"

class UMaterialFunctionInterface;
class UMaterialInstanceDynamic;

/** Represents the state for a mask to apply to / restore from a material */
USTRUCT()
struct FAvaMask2DMaskState
{
	GENERATED_BODY()

	FAvaMask2DMaskState() = default;

	/** Applies this state to the given material */
	void Apply(UMaterialInstanceDynamic* InMaterial) const;

	/** Stores the given material's mask state */
	void Store(UMaterialInstanceDynamic* InMaterial);

	/** The material parameters to save / restore */
	UPROPERTY()
	FAvaMask2DMaterialParameters MaterialParameters;

#if WITH_EDITORONLY_DATA
	/** The output processor was added to the material if material was from material designer */
	UPROPERTY()
	TObjectPtr<UMaterialFunctionInterface> OutputProcessor;
#endif
};

/** Represents a material and its mask state */
USTRUCT()
struct FAvaMask2DMaterialState
{
	GENERATED_BODY()

	FAvaMask2DMaterialState() = default;

	explicit FAvaMask2DMaterialState(UMaterialInstanceDynamic* InMaterial);

	bool operator==(const UMaterialInstanceDynamic* InMaterial) const;

	/** Applies the mask state to the material */
	void Apply() const;

	/** Stores the material's mask state */
	void Store();

	/** Determines whether this material is dependent of the given material interface */
	bool IsDependentOf(UMaterialInterface* InMaterial) const;

	/** The material whose parameter state to save / restore */
	UPROPERTY()
	TWeakObjectPtr<UMaterialInstanceDynamic> MaterialWeak;

	/** The mask state of the material */
	UPROPERTY()
	FAvaMask2DMaskState MaskState;

	/** All the topmost material containers that this material is used */
	UPROPERTY()
	TArray<TWeakObjectPtr<UObject>> TopmostMaterialContainers;
};
