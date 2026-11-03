// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

/** Reads what the project settings say about sensitive provenance data. */
namespace UE::AssetProvenance::SensitiveDataSettingsUtils
{
/** @return Whether the project settings ask signing to leave out sensitive data that has nowhere to be stored. */
bool ShouldDropUnstorableSensitiveData();
}
