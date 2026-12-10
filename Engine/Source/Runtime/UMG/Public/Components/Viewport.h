// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Templates/SubclassOf.h"
#include "GameFramework/Actor.h"
#include "ShowFlags.h"
#include "Widgets/SWidget.h"
#include "Components/ContentWidget.h"

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "Camera/CameraTypes.h"
#include "Components/UMGViewportClient.h"
#include "SceneManagement.h"
#include "SceneTypes.h"
#include "SceneViewStateReference.h"
#include "UnrealClient.h"
#include "ViewportClient.h"

class FCanvas;
class FPreviewScene;
#endif

#include "Viewport.generated.h"

class SAutoRefreshViewport;

/**
 * 
 */
UCLASS(Experimental, MinimalAPI)
class UViewport : public UContentWidget
{
	GENERATED_UCLASS_BODY()

	UE_DEPRECATED(5.2, "Direct access to BackgroundColor is deprecated. Please use the getter or setter.")
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Getter, Setter, Category = Appearance)
	FLinearColor BackgroundColor;

	/**
	 * True = WorldType in the new viewport will be set to "EditorPreview". This is advised when spawning a UMG viewport for Editor Tooling
	 * as the default World is WorldType=GamePreview and can cause unneeded subsystems to respond to the creation of the new UWorld.
	 */
	UPROPERTY(EditAnywhere, Category = "World")
	bool bIsEditorPreview = false;

	UFUNCTION(BlueprintCallable, Category="Viewport")
	UMG_API UWorld* GetViewportWorld() const;

	UFUNCTION(BlueprintCallable, Category="Camera")
	UMG_API FVector GetViewLocation() const;

	UFUNCTION(BlueprintCallable, Category="Camera")
	UMG_API void SetViewLocation(FVector Location);

	UFUNCTION(BlueprintCallable, Category="Camera")
	UMG_API FRotator GetViewRotation() const;

	UFUNCTION(BlueprintCallable, Category="Camera")
	UMG_API void SetViewRotation(FRotator Rotation);

	UFUNCTION(BlueprintCallable, Category="Viewport")
	UMG_API AActor* Spawn(TSubclassOf<AActor> ActorClass);

	UMG_API void SetBackgroundColor(const FLinearColor& InColor);

	UMG_API const FLinearColor& GetBackgroundColor() const;

	UFUNCTION(BlueprintCallable, Category = "Viewport")
	UMG_API void SetEnableAdvancedFeatures(bool InEnableAdvancedFeatures);

	UFUNCTION(BlueprintCallable, Category = "Viewport")
	UMG_API void SetLightIntensity(float LightIntensity);

	UFUNCTION(BlueprintCallable, Category = "Viewport")
	UMG_API void SetSkyIntensity(float LightIntensity);

	UFUNCTION(BlueprintCallable, Category = "Viewport")
	UMG_API void SetShowFlag(FString InShowFlagName, bool InValue);

	UFUNCTION(BlueprintCallable, Category = "Viewport")
	UMG_API FMatrix GetViewProjectionMatrix() const;
	

	// UWidget interface
	UMG_API virtual void SynchronizeProperties() override;
	// End of UWidget interface

	UMG_API virtual void ReleaseSlateResources(bool bReleaseChildren) override;

#if WITH_EDITOR
	UMG_API virtual const FText GetPaletteCategory() override;
#endif

protected:

	// UPanelWidget
	UMG_API virtual void OnSlotAdded(UPanelSlot* Slot) override;
	UMG_API virtual void OnSlotRemoved(UPanelSlot* Slot) override;
	// End UPanelWidget

protected:
	TSharedPtr<class SAutoRefreshViewport> ViewportWidget;

protected:
	// UWidget interface
	UMG_API virtual TSharedRef<SWidget> RebuildWidget() override;
	// End of UWidget interface

	/** Show flags for the engine for this viewport */
	FEngineShowFlags ShowFlags;
};
