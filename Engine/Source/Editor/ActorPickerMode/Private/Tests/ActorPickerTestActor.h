// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Framework/TypedElementData.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "GameFramework/Actor.h"
#include "UObject/Object.h"
#include "UObject/WeakObjectPtr.h"
#include "ActorPickerTestActor.generated.h"

UCLASS(Transient, NotPlaceable)
class AActorPickerTestActor : public AActor
{
	GENERATED_BODY()

public:
	AActorPickerTestActor();
	virtual bool IsSelectionParentOfAttachedActors() const override { return bSelectionParent; }
	bool bSelectionParent = false;
};

/** Data of a test element type that stands for an object but has no selection interface, so a selection set maps it to nothing. */
struct FActorPickerTestElementData
{
	UE_DECLARE_TYPED_ELEMENT_DATA_RTTI(FActorPickerTestElementData);

	TWeakObjectPtr<UObject> Object;
};

UCLASS()
class UActorPickerTestObjectInterface : public UObject, public ITypedElementObjectInterface
{
	GENERATED_BODY()

public:
	virtual UObject* GetObject(const FTypedElementHandle& InElementHandle) override;
};
