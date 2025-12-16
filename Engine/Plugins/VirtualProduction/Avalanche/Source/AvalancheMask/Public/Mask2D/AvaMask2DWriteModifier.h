// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaMask2DBaseModifier.h"
#include "AvaPropertyChangeDispatcher.h"
#include "GeometryMaskTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtr.h"

#include "AvaMask2DWriteModifier.generated.h"

#define UE_API AVALANCHEMASK_API

class AActor;
class IAvaActorHandle;
class IAvaComponentHandle;
class IAvaMaskMaterialCollectionHandle;
class IAvaMaskMaterialHandle;
class IGeometryMaskReadInterface;
class IGeometryMaskWriteInterface;
class UActorComponent;
class UAvaMaskMaterialInstanceSubsystem;
class UAvaObjectHandleSubsystem;
class UCanvasRenderTarget2D;
class UGeometryMaskCanvas;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPrimitiveComponent;
class UTexture;
struct FAvaShapeParametricMaterial;
struct FMaterialParameterInfo;

/** Uses scene actors to create a mask texture and applies it to attached actors */
UCLASS(BlueprintType)
class  UAvaMask2DWriteModifier : public UAvaMask2DBaseModifier
{
	GENERATED_BODY()

	friend class UAvaMask2DReadModifierShared;
	
public:
	EGeometryMaskCompositeOperation GetWriteOperation() const
	{
		return WriteOperation;
	}
	UE_API void SetWriteOperation(const EGeometryMaskCompositeOperation InWriteOperation);

protected:
	//~ Begin UObject
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif
	//~ End UObject

	//~ Begin UActorModifierCoreBase
	UE_API virtual void OnModifierCDOSetup(FActorModifierCoreMetadata& InMetadata) override;
	UE_API virtual void Apply() override;
	//~ End UActorModifierCoreBase

	//~ Begin UAvaMask2DBaseModifier
	UE_API virtual void OnRenderStateUpdated(AActor* InActor, UActorComponent* InComponent) override;
	UE_API virtual void SetupMaskComponent(UActorComponent* InComponent) override;
	//~ End UAvaMask2DBaseModifier

	UE_API void OnWriteOperationChanged();
	UE_API void SetupMaskWriteComponent(IGeometryMaskWriteInterface* InMaskWriter);

	UE_API bool ApplyWrite(TNotNull<AActor*> InActor, TNotNull<UGeometryMaskCanvas*> InCanvas);

	UE_DEPRECATED(5.8, "Actor data has been deprecated. Use the overload that takes in a canvas instead")
	UE_API bool ApplyWrite(AActor* InActor, FAvaMask2DActorData& InActorData);

	/** How to write to the chosen mask channel */
	UPROPERTY(EditInstanceOnly, BlueprintReadWrite, Getter, Setter, Category = "Mask2D", meta = (ValidEnumValues = "Add, Subtract", AllowPrivateAccess = "true"))
	EGeometryMaskCompositeOperation WriteOperation = EGeometryMaskCompositeOperation::Add;

#if WITH_EDITOR
	/** Used for PECP */
	UE_API static const TAvaPropertyChangeDispatcher<UAvaMask2DWriteModifier> PropertyChangeDispatcher;
#endif
};

#undef UE_API
