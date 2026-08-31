// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "GameFramework/Actor.h"
#include "ISMPoolActor.generated.h"

class UISMPoolComponent;

UCLASS(ConversionRoot, ComponentWrapperClass, MinimalAPI)
class AISMPoolActor : public AActor
{
	GENERATED_UCLASS_BODY()

private:
	UPROPERTY(Category = ISMPoolActor, VisibleAnywhere, BlueprintReadOnly, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<class UISMPoolComponent> ISMPoolComp;

public:
	/** Returns ISMPoolComp subobject **/
	UISMPoolComponent* GetISMPoolComp() const { return ISMPoolComp; }

#if WITH_EDITOR
	/** Used to cleanup existing non transient component data. Resave affected assets to strip it from the package. **/
	virtual void PostLoad() override;
#endif

protected:
	virtual void BeginPlay() override;
};



