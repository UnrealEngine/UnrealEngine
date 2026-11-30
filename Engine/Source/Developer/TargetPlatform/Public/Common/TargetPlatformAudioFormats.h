// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/ITargetPlatformAudioFormats.h"

#include <atomic>

namespace PlatformInfo { struct FTargetPlatformInfo; }

/** The audio formats of a target platform, created through the registered factory the first time they are asked for. */
class FTargetPlatformAudioFormats
{
public:
	FTargetPlatformAudioFormats() = default;
	TARGETPLATFORM_API ~FTargetPlatformAudioFormats();

	/** Formats without any wave format for as long as no factory is registered. */
	TARGETPLATFORM_API const ITargetPlatformAudioFormats& Get(const PlatformInfo::FTargetPlatformInfo& PlatformInfo) const;

private:
	mutable std::atomic<ITargetPlatformAudioFormats*> Formats = nullptr;
};
