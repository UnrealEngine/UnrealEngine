// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AI/Navigation/NavigationTypes.h"
#include "AI/Navigation/NavAgentSelector.h"
#include "NavigationSystemConfig.generated.h"

class UNavigationSystemBase;
class UWorld;


/** Per-world override for a navigation generation flag. UseProjectSetting keeps the project/CDO default;
 *  ForceEnabled / ForceDisabled set the flag for this world only. */
UENUM()
enum class ENavConfigOverride : uint8
{
	UseProjectSetting,
	ForceEnabled,
	ForceDisabled,
};

UCLASS(config = Engine, defaultconfig, EditInlineNew, DisplayName = "Generic Navigation System Config", collapseCategories, MinimalAPI
	, meta = (PythonType))
class UNavigationSystemConfig : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category=Navigation, meta = (MetaClass = "/Script/Engine.NavigationSystemBase", NoResetToDefault))
	FSoftClassPath NavigationSystemClass;

	/** NavigationSystem's properties in Project Settings define all possible supported agents,
	 *	but a specific navigation system can choose to support only a subset of agents.*/
	UPROPERTY(EditAnywhere, Category = Navigation)
	FNavAgentSelector SupportedAgentsMask;

	/** If not None indicates which of navigation datas and supported agents are 
	 * going to be used as the default ones. If navigation agent of this type does 
	 * not exist or is not enabled then the first available nav data will be used 
	 * as the default one */
	UPROPERTY(EditAnywhere, Category = Navigation)
	FName DefaultAgentName;

	/** Experimental: puts this world in adaptive navigation mode. While set, the four override rows below read as ForceEnabled through
	 *  their getters and are read-only, and a TilePoolNavBoundsSizeUU of 0 means AdaptiveTilePoolNavBoundsSizeUU. */
	UPROPERTY(EditAnywhere, Category = Navigation)
	bool bEnableAdaptiveNavigation = false;

	/** Per-world override for UNavigationSystemV1::bGenerateNavigationOnlyAroundNavigationInvokers, letting a single
	 *  map opt into invoker-only generation without changing the project-wide setting. */
	UPROPERTY(EditAnywhere, Category = Navigation)
	ENavConfigOverride InvokerGenerationModeOverride = ENavConfigOverride::UseProjectSetting;

	/** Per-world override for UNavigationSystemV1::bPreserveTilesOutsideInvokerRadius (hybrid invoker mode). */
	UPROPERTY(EditAnywhere, Category = Navigation)
	ENavConfigOverride PreserveTilesOutsideInvokerRadiusOverride = ENavConfigOverride::UseProjectSetting;

	/** Per-world override for ARecastNavMesh::bEnableProgressiveBuild on this world's navmesh data (background coverage). */
	UPROPERTY(EditAnywhere, Category = Navigation)
	ENavConfigOverride ProgressiveBuildOverride = ENavConfigOverride::UseProjectSetting;

	/** Per-world override for ANavigationData::RuntimeGeneration on this world's navigation data. ForceEnabled sets Dynamic, ForceDisabled
	 *  sets Static (a DynamicModifiersOnly navmesh becomes Static too), UseProjectSetting keeps each navigation data's own value. */
	UPROPERTY(EditAnywhere, Category = Navigation)
	ENavConfigOverride DynamicRuntimeGenerationOverride = ENavConfigOverride::UseProjectSetting;

	/** Experimental: width of the square nav bounds, in uu, that this world's navmesh tile pools are sized to hold; the pool has room for
	 *  every tile of that square, or of the nav bounds actually present when those cover less. 0 keeps bFixedTilePoolSize and TilePoolSize,
	 *  or means AdaptiveTilePoolNavBoundsSizeUU while bEnableAdaptiveNavigation is set. Read it through GetTilePoolNavBoundsSizeUU(). */
	UPROPERTY(EditAnywhere, Category = Navigation, meta = (ClampMin = "0.0", UIMin = "0.0"))
	float TilePoolNavBoundsSizeUU = 0.f;

	/** The nav bounds square, 2 km by 2 km, an adaptive world's tile pools hold when TilePoolNavBoundsSizeUU is left at 0. */
	static constexpr float AdaptiveTilePoolNavBoundsSizeUU = 200000.f;

	/** The override this world applies: the saved row, or ForceEnabled while bEnableAdaptiveNavigation is set. */
	ENavConfigOverride GetInvokerGenerationModeOverride() const { return ResolveAdaptiveOverride(InvokerGenerationModeOverride); }
	ENavConfigOverride GetPreserveTilesOutsideInvokerRadiusOverride() const
	{
		return ResolveAdaptiveOverride(PreserveTilesOutsideInvokerRadiusOverride);
	}
	ENavConfigOverride GetProgressiveBuildOverride() const { return ResolveAdaptiveOverride(ProgressiveBuildOverride); }
	ENavConfigOverride GetDynamicRuntimeGenerationOverride() const { return ResolveAdaptiveOverride(DynamicRuntimeGenerationOverride); }

	/** Returns the nav bounds square the tile pools are sized for: TilePoolNavBoundsSizeUU, or AdaptiveTilePoolNavBoundsSizeUU when that is 0
	 *  while bEnableAdaptiveNavigation is set. 0 means the pools keep bFixedTilePoolSize and TilePoolSize. */
	float GetTilePoolNavBoundsSizeUU() const
	{
		return bEnableAdaptiveNavigation && TilePoolNavBoundsSizeUU <= 0.f ? AdaptiveTilePoolNavBoundsSizeUU : TilePoolNavBoundsSizeUU;
	}

protected:
	/** If true it means the navigation system settings are overridden from another source (like a NavConfigOverrideActor) */
	UPROPERTY(VisibleAnywhere, Category = Navigation)
	uint32 bIsOverriden : 1; 
	
public:
	ENGINE_API UNavigationSystemConfig(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	ENGINE_API virtual UNavigationSystemBase* CreateAndConfigureNavigationSystem(UWorld& World) const;

#if WITH_EDITOR
	ENGINE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	ENGINE_API virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif // WITH_EDITOR

	void SetIsOverriden(const bool bInNewValue) { bIsOverriden = bInNewValue; }

	static ENGINE_API TSubclassOf<UNavigationSystemConfig> GetDefaultConfigClass();

	static bool ResolveOverride(bool bCurrentValue, ENavConfigOverride Override)
	{
		return Override == ENavConfigOverride::UseProjectSetting ? bCurrentValue : Override == ENavConfigOverride::ForceEnabled;
	}

private:
	ENavConfigOverride ResolveAdaptiveOverride(ENavConfigOverride Saved) const
	{
		return bEnableAdaptiveNavigation ? ENavConfigOverride::ForceEnabled : Saved;
	}
};

UCLASS(MinimalAPI, HideCategories=Navigation)
class UNullNavSysConfig : public UNavigationSystemConfig
{
	GENERATED_BODY()
public:
	UNullNavSysConfig(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());
};
