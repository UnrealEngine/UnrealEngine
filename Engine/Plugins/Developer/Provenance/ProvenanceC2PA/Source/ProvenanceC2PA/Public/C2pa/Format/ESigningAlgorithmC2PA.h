// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "UObject/ObjectMacros.h"

#include "ESigningAlgorithmC2PA.generated.h"

/**
 * The algorithms the C2PA library can sign with, mirroring its C2paSigningAlg.
 *
 * Declared separately from the library's enum so that settings keep their meaning in a build without it, and so that
 * a value written to a config file is not tied to the ordering of a third party header.
 */
UENUM()
enum class ESigningAlgorithmC2PA : uint8
{
	Es256,
	Es384,
	Es512,
	Ps256,
	Ps384,
	Ps512,
	Ed25519,

	Count UMETA(Hidden)
};
