// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Settings/ContextSettingsC2PA.h"
#include "Settings/SigningSettingsC2PA.h"
#include "Settings/TrustSettingsC2PA.h"

namespace UE::ProvenanceC2PA
{
/** A copy of the C2PA settings objects, safe to read on any thread. @see FSettingsSynchronizerC2PA */
struct FSettingsSnapshotC2PA
{
	/** @see UProvenanceSettingsPerUserC2PA::GetSigningSettings */
	FSigningSettingsC2PA Signing;

	/** @see UProvenanceSettingsPerUserC2PA::GetTrustSettings */
	FTrustSettings Trust;

	/** @see UProvenanceSettingsGlobalC2PA::GetContextSettings */
	FContextSettings Context;
};
}
