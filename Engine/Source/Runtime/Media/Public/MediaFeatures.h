// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "UObject/ObjectMacros.h"

#include "MediaFeatures.generated.h"


/**
 * Enumerates available media player features.
 */
UENUM(meta = (PythonType))
enum class EMediaFeature : uint8
{
	/** Audio output via Engine. */
	AudioSamples,

	/** Audio tracks. */
	AudioTracks,

	/** Caption tracks. */
	CaptionTracks,

	/** Metadata tracks (implies output via Engine). */
	MetadataTracks,

	/** Captions, subtitle and text output via Engine. */
	OverlaySamples,

	/** Subtitle tracks. */
	SubtitleTracks,

	/** Generic text tracks. */
	TextTracks,

	/** 360 degree video controls. */
	Video360,

	/** Video output via Engine. */
	VideoSamples,

	/** Stereoscopic video controls. */
	VideoStereo,

	/** Video tracks. */
	VideoTracks
};
