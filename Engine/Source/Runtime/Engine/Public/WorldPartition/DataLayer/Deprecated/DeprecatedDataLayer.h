// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/Object.h"
#include "Math/Color.h"
#include "WorldPartition/DataLayer/DataLayerInstance.h"

#include "DeprecatedDataLayer.generated.h"

// These deprecated reflected types and members must not be removed for the duration of UE5, even after 2 versions post-deprecation, to prevent data losses and allow loading and upgrading old assets.

UENUM(BlueprintType)
enum class UE_DEPRECATED(all, "Use EDataLayerRuntimeState instead.") EDataLayerState : uint8
{
	Unloaded,
	Loaded,
	Activated
};

static_assert(EDataLayerRuntimeState::Unloaded < EDataLayerRuntimeState::Loaded && EDataLayerRuntimeState::Loaded < EDataLayerRuntimeState::Activated, "Streaming Query code is dependent on this being true");

// Soon to be deprecated
USTRUCT(BlueprintType)
struct FActorDataLayer
{
	GENERATED_USTRUCT_BODY()

	FActorDataLayer()
	: Name(NAME_None)
	{}

	FActorDataLayer(const FName& InName)
	: Name(InName)
	{}

	inline bool operator==(const FActorDataLayer& Other) const { return Name == Other.Name; }
	inline bool operator<(const FActorDataLayer& Other) const { return Name.FastLess(Other.Name); }

	inline operator FName() const { return Name; }

	/** The name of this layer */
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "FActorDataLayer is deprecated."))
	FName Name;

	friend uint32 GetTypeHash(const FActorDataLayer& Value)
	{
		return GetTypeHash(Value.Name);
	}
};

static_assert(DATALAYER_TO_INSTANCE_RUNTIME_CONVERSION_ENABLED, "UDEPRECATED_DataLayer class is deprecated and needs to be deleted.");
class UE_DEPRECATED(all, "Use UDataLayerInstance & UDataLayerAsset to create DataLayers") UDEPRECATED_DataLayer;

UCLASS(Config = Engine, PerObjectConfig, Within = WorldDataLayers, BlueprintType, Deprecated, MinimalAPI)
class UDEPRECATED_DataLayer : public UObject
{
	GENERATED_BODY()

	friend class UDeprecatedDataLayerInstance;

	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	bool Equals(const FActorDataLayer& ActorDataLayer) const { return false; }

	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	FName GetDataLayerLabel() const { return FName{}; }

	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	bool IsInitiallyVisible() const { return false; }

	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	bool IsVisible() const { return false; }

	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	bool IsEffectiveVisible() const { return false; }

	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	FColor GetDebugColor() const { return FColor{}; }

	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	bool IsRuntime() const { return false; }
	
	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	EDataLayerRuntimeState GetInitialRuntimeState() const { return EDataLayerRuntimeState::Unloaded; }

	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	bool IsDynamicallyLoaded() const { return false; }

	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	bool IsInitiallyActive() const { return IsRuntime() && GetInitialRuntimeState() == EDataLayerRuntimeState::Activated; }

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UFUNCTION(BlueprintCallable, meta = (DeprecatedFunction, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	EDataLayerState GetInitialState() const { return EDataLayerState::Unloaded; }
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

private:
#if WITH_EDITORONLY_DATA
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	uint32 bIsInitiallyActive_DEPRECATED : 1;

	UPROPERTY(Transient, meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	uint32 bIsVisible : 1;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	uint32 bIsInitiallyVisible : 1;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	uint32 bIsInitiallyLoadedInEditor : 1;

	UPROPERTY(Transient, meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	uint32 bIsLoadedInEditor : 1;

	UPROPERTY(Transient, meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	uint32 bIsLoadedInEditorChangedByUserOperation : 1;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	uint32 bIsLocked : 1;
#endif

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	FName DataLayerLabel;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	uint32 bIsRuntime : 1;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	EDataLayerRuntimeState InitialRuntimeState;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	FColor DebugColor;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	TObjectPtr<UDEPRECATED_DataLayer> Parent_DEPRECATED;

	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use UDataLayerInstance & UDataLayerAsset to create DataLayers"))
	TArray<TObjectPtr<UDEPRECATED_DataLayer>> Children_DEPRECATED;
};