// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "MetasoundChannelAgnosticAutoTypes.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundOperatorData.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "MetasoundChannelAgnosticType.h"

#include "MetasoundCatWaveCollectionPlayerNode.generated.h"

/** How the container is stepped through. */
UENUM()
enum class ECatWaveCollectionPlayerPlaybackType : uint8
{
	/** Each Play trigger plays the entry at the supplied Index input. */
	Index,
	/** Each Play trigger advances through the container in sequence. */
	Sequence
};

/** How playback chooses entries (index-driven vs weighted-random). */
UENUM()
enum class ECatWaveCollectionPlayerPlaybackMode : uint8
{
	/** Deterministic ordering: Index or Sequence input controls selection. */
	Standard,
	/** Weighted random: entry weights drive selection. */
	Random
};

/**
 * Configuration struct for the Wave Player Collection.
 * Drives both OverrideDefaultInterface (so the node UI reshapes to match the mode) and
 * GetOperatorData (so the operator knows its static configuration without round-tripping
 * through the vertex interface).
 */
USTRUCT()
struct FMetasoundCatWaveCollectionPlayerNodeConfiguration : public FMetaSoundFrontendNodeConfiguration
{
	GENERATED_BODY()

	METASOUNDEXPERIMENTALENGINERUNTIME_API FMetasoundCatWaveCollectionPlayerNodeConfiguration();

	/** Maximum number of simultaneous voices. Minimum enforced to 1. */
	UPROPERTY(EditAnywhere, Category = General, meta = (ClampMin = "1", UIMin = "1"))
	int32 MaxVoices = 2;

	/** Output-format derivation mode. Auto derives from the bound container's entries. */
	UPROPERTY(EditAnywhere, Category = General)
	EMetasoundChannelAgnosticNodeFormatChooser Format = EMetasoundChannelAgnosticNodeFormatChooser::Source;

	/** Used when Format == Custom. Must be one of the supported formats. */
	UPROPERTY(EditAnywhere, Category = General,
		meta = (GetOptions="MetasoundCatCastingOptionsHelper.GetCastingOptions_AudioMixerOnly",
			EditCondition = "Format == EMetasoundChannelAgnosticNodeFormatChooser::Custom", EditConditionHides))
	FName CustomFormat = Metasound::FDiscreteChannelAgnosticType::GetDefaultStereoCatFormatName();

	UPROPERTY(EditAnywhere, Category = General)
	ECatWaveCollectionPlayerPlaybackType PlaybackType = ECatWaveCollectionPlayerPlaybackType::Index;

	UPROPERTY(EditAnywhere, Category = General)
	ECatWaveCollectionPlayerPlaybackMode PlaybackMode = ECatWaveCollectionPlayerPlaybackMode::Standard;

	METASOUNDEXPERIMENTALENGINERUNTIME_API virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;
	METASOUNDEXPERIMENTALENGINERUNTIME_API virtual TSharedPtr<const Metasound::IOperatorData> GetOperatorData() const override;
};
