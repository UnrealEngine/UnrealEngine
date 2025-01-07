// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "Engine/DeveloperSettings.h"

#include "HoldoutCompositeSettings.generated.h"

#if WITH_EDITOR
DECLARE_MULTICAST_DELEGATE(FOnDefaultCompositeSettingsChanged);
#endif

class UPrimitiveComponent;

namespace UE
{
	namespace HoldoutComposite
	{
		namespace Private
		{
			extern bool GRegisterPrimitivesOnTick;
		}
	}
}

/* Post-processing location of the main holdout composite pass. */
UENUM()
enum class EHoldoutCompositePassLocation
{
	AfterTonemap,
	EndOfPostProcessing
};

/**
 * Settings for the active composite (default values can be overriden by the composite actor).
 */
USTRUCT(BlueprintType)
struct HOLDOUTCOMPOSITE_API FHoldoutCompositeSettings
{
	GENERATED_BODY()

	/** Constructor */
	FHoldoutCompositeSettings();

	/** When enabled, the view global exposure is applied onto the separate render when composited. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite)
	bool bFollowSceneExposure;

	/** When enabled, the separate composited render is also used to update screen-space reflections. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite)
	bool bUpdateSSR;

	/** Enables the development shader debug feature that routes the Base Color output to Emissive for the separate render. Non-shipping PC build only. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite)
	bool bEnableUnlitViewmode;

	/** When enabled, the TSR lens distortion (r.TSR.LensDistortion / Scene View Extension (Experimental) on lens files) is also applied on the separate composited render. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite, DisplayName = "Apply TSR Lens Distortion")
	bool bApplyTSRLensDistortion;

	/** When enabled, FXAA is applied on the separate composited render. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite, DisplayName = "Apply FXAA")
	bool bApplyFXAA;

	/** Composite (scene view extension) pass location, which defaults to "After Tonemap". "End Of Post Processing" may be used to push the composite pass after additional post-process materials (such as the regular lens distortion) and OCIO. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite, AdvancedDisplay)
	EHoldoutCompositePassLocation CompositePassLocation;

	/** Composite (scene view extension) pass priority, which defaults to before OpenColorIO. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite, AdvancedDisplay)
	int32 CompositePassPriority;

	/** Override the composite view user flags with the value specified below. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite, AdvancedDisplay)
	bool bOverridesViewUserFlags;

	/** User flag for the composite render, allowing per-view material overrides. Active if greater or equal to zero. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite, AdvancedDisplay, meta = (EditCondition = "bOverridesViewUserFlags"))
	int32 CompositeViewUserFlags;

	/** If enabled, composite renders in linear colorspace. */
	UPROPERTY(config)
	bool bLinearComposite;
};

/**
 * Settings for the HoldoutComposite module.
 */
UCLASS(config = Engine, meta = (DisplayName = "Holdout Composite"), MinimalAPI)
class UHoldoutCompositePluginSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UHoldoutCompositePluginSettings();

	//~ Begin UDeveloperSettings interface
	virtual FName GetCategoryName() const;
#if WITH_EDITOR
	virtual FText GetSectionText() const override;
	virtual FName GetSectionName() const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
	//~ End UDeveloperSettings interface

	virtual void PostInitProperties() override;

public:

	// Ensure that the primitive class is allowed by checking against plugin settings.
	bool IsAllowedPrimitiveClass(const UPrimitiveComponent* InPrimitiveComponent) const;

	/** Primitive component classes that do not support the holdout composite.*/
	UPROPERTY(config, EditAnywhere, Category = General)
	TArray<FSoftClassPath> DisabledPrimitiveClasses;

	/** Default holdout composite settings.*/
	UPROPERTY(config, EditAnywhere, Category = General, meta = (ShowOnlyInnerProperties))
	FHoldoutCompositeSettings DefaultCompositeSettings;

#if WITH_EDITOR
	/** Delegate event that triggers when the default settings are changed.*/
	FOnDefaultCompositeSettingsChanged OnDefaultCompositeSettingsChanged;
#endif
private:

	/** Cache disable class pointers to prevent load object calls during allowed class checks. */
	void CacheDisabledClasses();
	
	/** Cached list of disallowed class types. */
	TArray<const UClass*> CachedDisabledPrimitiveClasses;
};


