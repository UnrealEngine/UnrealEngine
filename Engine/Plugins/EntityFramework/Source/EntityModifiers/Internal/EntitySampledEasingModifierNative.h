// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterfaceInstance.h"
#include "Iris/Serialization/NetSerializer.h"
#include "VerseVM/VVMNativeFunction.h"
#include "EntitySampledEasingModifierNative.generated.h"

#define UE_API ENTITYMODIFIERS_API

namespace verse
{
class entity;
class modifier;
}

USTRUCT()
struct FEntitySampledEasingModifierNativeNetSerializerConfig : public FNetSerializerConfig
{
	GENERATED_BODY()
};

// Enum of native custom or built-in types
UENUM()
enum class EEntitySampledEasingModifierNativeType : uint16
{
	// No easing
	None,

	// Custom type
	Custom,
	
	// Built-in Linear
	Linear,
	
	// Built-in Ease-Cubic
	EaseCubic,
	
	// Built-in Ease-In-Cubic
	EaseInCubic,
	
	// Built-in Ease-Out-Cubic
	EaseOutCubic,
	
	// Built-in Ease-In-Out-Cubic
	EaseInOutCubic,
};

// Pre-sampled and lightly compressed modifier easing curve. Implements Verse sampled_easing_modifier_native.
// Currently deliberately occupies 64 bytes (2-byte type + 2-byte offset + 2-byte range + 29 2-byte samples) to fit nicely in a cache line
USTRUCT()
struct FEntitySampledEasingModifierNative
{
	GENERATED_BODY()

	// Populate the sampled function.
	// Calls InFunction(InValue) with InValue => [0, 1] inclusive range, for each sample
	UE_API static FEntitySampledEasingModifierNative MakeFromFunction(TVerseFunction<double(double)> InFunction);

	// Populate from pre-defined easing functions
	UE_API static const FEntitySampledEasingModifierNative& MakeLinear();
	UE_API static const FEntitySampledEasingModifierNative& MakeEaseCubic();
	UE_API static const FEntitySampledEasingModifierNative& MakeEaseInCubic();
	UE_API static const FEntitySampledEasingModifierNative& MakeEaseOutCubic();
	UE_API static const FEntitySampledEasingModifierNative& MakeEaseInOutCubic();

	// Evaluate the sampled function
	UE_API float Evaluate(float InValue) const;

	// Helper for internal modifiers
	static FEntitySampledEasingModifierNative MakeFromFunctionInternal(TFunctionRef<float(float)> InFunction, EEntitySampledEasingModifierNativeType InType);

	// What kind of modifier this is. Built-in modifiers have fast paths for calculations & replication
	UPROPERTY()
	EEntitySampledEasingModifierNativeType Type = EEntitySampledEasingModifierNativeType::None;

	// 4.12 fixed-point offset value for all samples
	UPROPERTY()
	uint16 QuantizedOffset = 0;

	// 4.12 fixed-point scalar value for all samples
	UPROPERTY()
	uint16 QuantizedRange = 0;

	// Samples scaled by range defined above
	UPROPERTY()
	uint16 Samples[29] = {0};
};

namespace UE::Net
{
	UE_NET_DECLARE_SERIALIZER(FEntitySampledEasingModifierNativeNetSerializer, UE_API);
}

#undef UE_API