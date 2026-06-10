// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlaceholderObjectForContentScope.generated.h"

UCLASS()
class UPlaceholderObjectForContentScope : public UObject
{
    GENERATED_BODY()

public:
    static UPlaceholderObjectForContentScope* MakeRooted()
    {
        UPlaceholderObjectForContentScope* Obj = NewObject<UPlaceholderObjectForContentScope>();
        // The garbage collector will reap our object if we don't give it a permanent root.
        Obj->AddToRoot();
        return Obj;
    }
};
