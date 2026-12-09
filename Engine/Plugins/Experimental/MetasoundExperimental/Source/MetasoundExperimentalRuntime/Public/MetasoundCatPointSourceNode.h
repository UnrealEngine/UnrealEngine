// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundFrontendDocument.h"
#include "Templates/SharedPointer.h"
#include "UObject/PropertyText.h"
#include "MetasoundChannelAgnosticType.h"

#include "MetasoundCatPointSourceNode.generated.h"

UCLASS()
class UMetasoundCatPointSourceOptionsHelper : public UObject
{
	GENERATED_BODY()

	UFUNCTION()
	static TArray<FPropertyTextFName> GetPointSourceFormatOptions();
};

UENUM()
enum class ECatPointSourceMethod : uint8
{
	// Encode into AmbiX; discrete outputs then mode-matching decode from it, so height speakers are used.
	Ambisonic,

	// Pair-wise VBAP between ground-level speakers, ignoring elevation. Ambisonic outputs still encode.
	Vbap2D
};

USTRUCT()
struct FMetaSoundCatPointSourceNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	FMetaSoundCatPointSourceNodeConfiguration() = default;

	// Any discrete or ambisonic CAT format.
	UPROPERTY(EditAnywhere, Category = General, meta = (GetOptions = "MetasoundCatPointSourceOptionsHelper.GetPointSourceFormatOptions"))
	FName ToType = Metasound::FDiscreteChannelAgnosticType::GetDefaultStereoCatFormatName();

	UPROPERTY(EditAnywhere, Category = General)
	ECatPointSourceMethod Method = ECatPointSourceMethod::Ambisonic;

	// Soundfield order a discrete output is decoded from with the Ambisonic method. Higher is sharper, up to what the
	// layout can resolve.
	UPROPERTY(EditAnywhere, Category = General, meta = (ClampMin = 1, ClampMax = 32))
	int32 AmbisonicOrder = 3;

	virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

	virtual TSharedPtr<const Metasound::IOperatorData> GetOperatorData() const override;

#if WITH_DEV_AUTOMATION_TESTS
	virtual TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const override;
#endif // WITH_DEV_AUTOMATION_TESTS
};
