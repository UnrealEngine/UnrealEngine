// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

namespace UE::AssetProvenance
{
/** What signing with the project settings did with the working manifest's sensitive data. */
enum class ESensitiveDataSignOutcome : uint8
{
	/** The working manifest held none. */
	NoneFound,

	/** Stored with the configured service and referenced from the manifest. */
	Stored,

	/** Left out of the manifest, as the project settings allow when no service is configured. */
	Dropped,

	Count
};
}
