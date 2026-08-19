// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/InstancedStruct.h"

#include "PixelStreaming2Stats.generated.h"

#define UE_API PIXELSTREAMING2_API

namespace UE::PixelStreaming2
{
    typedef TVariant<TYPE_OF_NULLPTR, double, FString, bool> FStatVariant;

    USTRUCT(BlueprintType) 
    struct UE_API FStatVariantBase 
    { 
        GENERATED_BODY() 
    };

    USTRUCT(BlueprintType) 
    struct UE_API FStatVariantDouble : public FStatVariantBase 
    {
        GENERATED_BODY()
        UPROPERTY(BlueprintReadOnly, Category = "Pixel Streaming") 
        double Value = 0.0;
    };

    USTRUCT(BlueprintType) 
    struct UE_API FStatVariantBool : public FStatVariantBase 
    {
        GENERATED_BODY()
        UPROPERTY(BlueprintReadOnly, Category = "Pixel Streaming") 
        bool bValue = false;
    };

    USTRUCT(BlueprintType) 
    struct UE_API FStatVariantString : public FStatVariantBase 
    {
        GENERATED_BODY()
        UPROPERTY(BlueprintReadOnly, Category = "Pixel Streaming") 
        FString Value = TEXT("");
    };
} // namespace UE::PixelStreaming2

#undef UE_API
