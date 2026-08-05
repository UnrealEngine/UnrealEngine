// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreMinimal.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundOperatorData.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#include "MetasoundCatWaveCollectionPlayerNode.generated.h"

/**
 * Output-format selection mode for the Wave Player Collection.
 */
UENUM()
enum class ECatWaveCollectionPlayerFormatChooser : uint8
{
	/** Derive the output format from the contents of the attached SoundWaveContainer (largest channel count among entries, clamped to the supported format set). */
	Auto,

	/** Inherit the format from the enclosing UMetaSoundSource. Default. */
	SourceAuto,

	/** Pin a specific format via CustomFormat. Must be one of the supported formats (Mono / Stereo / Quad / 5.1 / 7.1). */
	Custom
};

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

	/** Output-format derivation mode. See ECatWaveCollectionPlayerFormatChooser. */
	UPROPERTY(EditAnywhere, Category = General)
	ECatWaveCollectionPlayerFormatChooser Format = ECatWaveCollectionPlayerFormatChooser::SourceAuto;

	/** Used when Format == Custom. Must be one of the supported formats. */
	UPROPERTY(EditAnywhere, Category = General, meta = (EditCondition = "Format == ECatWaveCollectionPlayerFormatChooser::Custom", EditConditionHides))
	FName CustomFormat = TEXT("Cat:Stereo2Dot0");

	UPROPERTY(EditAnywhere, Category = General)
	ECatWaveCollectionPlayerPlaybackType PlaybackType = ECatWaveCollectionPlayerPlaybackType::Index;

	UPROPERTY(EditAnywhere, Category = General)
	ECatWaveCollectionPlayerPlaybackMode PlaybackMode = ECatWaveCollectionPlayerPlaybackMode::Standard;

	METASOUNDEXPERIMENTALENGINERUNTIME_API virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override;
	METASOUNDEXPERIMENTALENGINERUNTIME_API virtual TSharedPtr<const Metasound::IOperatorData> GetOperatorData() const override;
};
