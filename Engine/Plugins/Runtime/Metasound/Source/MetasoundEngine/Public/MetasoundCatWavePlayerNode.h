// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "MetasoundChannelAgnosticAutoTypes.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundOperatorData.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "MetasoundChannelAgnosticType.h"

#include "MetasoundCatWavePlayerNode.generated.h"

USTRUCT()
struct FMetasoundCatWavePlayerNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	METASOUNDENGINE_API FMetasoundCatWavePlayerNodeConfiguration();

	/** Output-format derivation mode. Auto derives from the bound wave's channel count. */
	UPROPERTY(EditAnywhere, Category = General)
	EMetasoundChannelAgnosticNodeFormatChooser Format = EMetasoundChannelAgnosticNodeFormatChooser::Source;

	/** Used when Format == Custom. */
	UPROPERTY(EditAnywhere, Category = General,
		meta = (GetOptions="MetasoundCatCastingOptionsHelper.GetCastingOptions_AudioMixerOnly",
			EditCondition = "Format == EMetasoundChannelAgnosticNodeFormatChooser::Custom", EditConditionHides))
	FName CustomFormat = Metasound::FDiscreteChannelAgnosticType::GetDefaultStereoCatFormatName();

	METASOUNDENGINE_API virtual TSharedPtr<const Metasound::IOperatorData> GetOperatorData() const override;
};
