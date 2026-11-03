// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Data/Options/ESignManifestFlags.h"

namespace UE::AssetProvenance
{
struct FSignAndEmbedToOptions
{
	ESignManifestFlags Flags = ESignManifestFlags::AddConvertedAction;
};
}
