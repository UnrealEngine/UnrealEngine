// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "Engine/DeveloperSettings.h"

#include "HoldoutCompositeSettings.generated.h"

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
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite)
	TArray<FSoftClassPath> DisabledPrimitiveClasses;

	/** Enables the development shader debug feature that routes the Base Color output to Emissive for the separate render. Non-shipping PC build only. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite)
	bool bEnableUnlitViewmode;

	/** Composite (scene view extension) post-processing priority, which defaults to before OpenColorIO. */
	UPROPERTY(config, EditAnywhere, Category = HoldoutComposite, AdvancedDisplay)
	int32 SceneViewExtensionPriority;

private:

	/** Cache disable class pointers to prevent load object calls during allowed class checks. */
	void CacheDisabledClasses();
	
	/** Cached list of disallowed class types. */
	TArray<const UClass*> CachedDisabledPrimitiveClasses;
};


