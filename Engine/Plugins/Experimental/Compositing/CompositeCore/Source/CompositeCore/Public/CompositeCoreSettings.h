// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "Engine/DeveloperSettings.h"

#include "CompositeCoreSettings.generated.h"

class UPrimitiveComponent;

namespace UE
{
	namespace CompositeCore
	{
		COMPOSITECORE_API bool IsRegisterPrimitivesOnTickEnabled();
	}
}

/**
 * Settings for the CompositeCore module.
 */
UCLASS(MinimalAPI, config = Engine, meta = (DisplayName = "Composite Core"), MinimalAPI)
class UCompositeCorePluginSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UCompositeCorePluginSettings();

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
	/** When enabled, the scene main render pre-exposure is applied onto separate composited render(s) (see CompositeCore.FollowSceneExposure cvar). */
	UPROPERTY(config, EditAnywhere, Category = General, meta=(ConsoleVariable="CompositeCore.FollowSceneExposure"))
	bool bCompositeFollowsSceneExposure;

	// Ensure that the primitive class is allowed by checking against plugin settings.
	COMPOSITECORE_API bool IsAllowedPrimitiveClass(const UPrimitiveComponent* InPrimitiveComponent) const;

	/** Primitive component classes that do not support the composite pipeline.*/
	UPROPERTY(config, EditAnywhere, Category = CompositeCore)
	TArray<FSoftClassPath> DisabledPrimitiveClasses;

	/** Composite (scene view extension) post-processing priority, which defaults to before OpenColorIO. */
	UPROPERTY(config, EditAnywhere, Category = CompositeCore, AdvancedDisplay)
	int32 SceneViewExtensionPriority;

private:

	/** Cache disable class pointers to prevent load object calls during allowed class checks. */
	void CacheDisabledClasses();
	
	/** Cached list of disallowed class types. */
	TArray<const UClass*> CachedDisabledPrimitiveClasses;
};


