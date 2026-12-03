// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Provenance/Settings/EUnstorableSensitiveDataHandling.h"

/** Interprets what the project settings say about sensitive provenance data. */
namespace UE::AssetProvenance::SensitiveDataSettingsUtils
{
/** @return Whether InHandling asks signing to leave out sensitive data that has nowhere to be stored. */
bool ShouldDropUnstorableSensitiveData(EUnstorableSensitiveDataHandling InHandling);
}
