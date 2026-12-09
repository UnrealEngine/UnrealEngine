// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Misc/Optional.h"

#include "CompositeSceneCapture2DComponent.generated.h"

#define UE_API COMPOSITE_API

UCLASS(MinimalAPI, ClassGroup = Composite, EditInlineNew, meta = (BlueprintSpawnableComponent))
class UCompositeSceneCapture2DComponent : public USceneCaptureComponent2D
{
	GENERATED_UCLASS_BODY()

public:

	//~ Begin UObject Interface
	UE_API virtual void PostLoad() override;
	UE_API virtual void BeginDestroy() override;

#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif //WITH_EDITOR
	//~ End UObject Interface

	//~ Begin UActorComponent Interface
	UE_API virtual void OnRegister() override;
	//~ End UActorComponent Interface

	//~ Begin USceneCaptureComponent Interface
	UE_API virtual const AActor* GetViewOwner() const override;
	//~ End USceneCaptureComponent Interface

	/** Override the actor returned by GetViewOwner(). Pass an unset TOptional to revert to the owning composite actor's camera. */
	UE_API void SetViewOwnerOverride(TOptional<const AActor*> InViewOwnerOverride);

	/** Get the active view owner override, if any. */
	const TOptional<TWeakObjectPtr<const AActor>>& GetViewOwnerOverride() const { return ViewOwnerOverride; }

private:
	/** Optional runtime override for GetViewOwner() (e.g. a custom CameraActor or nullptr for manual captures). */
	TOptional<TWeakObjectPtr<const AActor>> ViewOwnerOverride;
};

#undef UE_API

