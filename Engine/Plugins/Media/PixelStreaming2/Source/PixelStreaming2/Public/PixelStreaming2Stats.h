// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/InstancedStruct.h"

#include "PixelStreaming2Stats.generated.h"

namespace UE::PixelStreaming2
{
    typedef TVariant<TYPE_OF_NULLPTR, double, FString, bool> FStatVariant;

    USTRUCT(BlueprintType) 
    struct FStatVariantBase 
    { 
        GENERATED_BODY() 
    };

    USTRUCT(BlueprintType) 
    struct FStatVariantDouble : public FStatVariantBase 
    {
        GENERATED_BODY()
        UPROPERTY(BlueprintReadOnly, Category = "Pixel Streaming") 
        double Value = 0.0;
    };

    USTRUCT(BlueprintType) 
    struct FStatVariantBool : public FStatVariantBase 
    {
        GENERATED_BODY()
        UPROPERTY(BlueprintReadOnly, Category = "Pixel Streaming") 
        bool bValue = false;
    };

    USTRUCT(BlueprintType) 
    struct FStatVariantString : public FStatVariantBase 
    {
        GENERATED_BODY()
        UPROPERTY(BlueprintReadOnly, Category = "Pixel Streaming") 
        FString Value = TEXT("");
    };
} // namespace UE::PixelStreaming2

