// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundFrontendDocument.h"
#include "Templates/SharedPointer.h"
#include "UObject/PropertyText.h"
#include "MetasoundChannelAgnosticType.h"

#include "MetasoundCatPannerNode.generated.h"

UCLASS()
class UMetasoundCatAzimuthalChannelOptionsHelper : public UObject
{
	GENERATED_BODY()

	UFUNCTION()
	static TArray<FPropertyTextFName> GetAzimuthalChannelOptions();
};

UENUM()
enum class ECatPannerMethod : uint8
{
	// Panning is done using equal-power law
	EqualPower,

	// Panning is done linearly
	Linear
};


USTRUCT()
struct FMetaSoundCatPannerNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	FMetaSoundCatPannerNodeConfiguration() =  default;

	// What the CAT output type is. Only azimuthal discrete channel types supported.
	UPROPERTY(EditAnywhere, Category = General, meta = (GetOptions="MetasoundCatAzimuthalChannelOptionsHelper.GetAzimuthalChannelOptions"))
	FName PanToType = Metasound::FDiscreteChannelAgnosticType::GetDefaultStereoCatFormatName();

	// What panning method to use. Panning method defines the mapping function of gains between pair-wise channels.
	UPROPERTY(EditAnywhere, Category = General)
	ECatPannerMethod PanningMethod = ECatPannerMethod::EqualPower;
	
	/* Get the current interface for the class based upon the node extension */
	virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;

	/* Pass data down to the operator. */
	virtual TSharedPtr<const Metasound::IOperatorData> GetOperatorData() const override;

#if WITH_DEV_AUTOMATION_TESTS
	virtual TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateTestConfigurations(const FMetasoundFrontendClass& InNodeClass) const override;
#endif // WITH_DEV_AUTOMATION_TESTS
};


namespace Metasound
{
	// Normalization utility.	
	METASOUNDSTANDARDNODES_API float NormalizedAzimuthToDegrees(const float InNormalizedAzimuth);
}
