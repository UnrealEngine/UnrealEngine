// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{


/** The rules deciding what a target's .po file is called at Smartling. Public and separately testable because
 * these names are file identity at the vendor: nothing in a response says a name was wrong, the request just
 * succeeds against the wrong file. */

/** The target's PO file name with its platform suffix and remote prefix applied. The prefix exists because two
 * plugins may each declare a target of the same name, whose files would otherwise collide at the vendor. */
UE_API FString MakeSmartlingFilename(const FString& BaseFilename, const FString& Platform, const FString& RemoteFilenamePrefix);

/** The Smartling filename with the branch suffix applied, which is what actually identifies the file. An empty
 * branch yields the unsuffixed name, so every branch shares one file - allowed, rarely intended, warned about. */
UE_API FString MakeSmartlingFileUri(const FString& SmartlingFilename, const FString& LocalizationBranchName);

/** Smartling's locale code for an Unreal culture code, where the two differ. */
UE_API FString ConvertCultureToSmartlingLocale(const FString& Culture);

}

#undef UE_API
