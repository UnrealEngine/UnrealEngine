// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once


#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/Optional.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/**
 * Why a target may hold downloaded translations its archives never received, or unset if it cannot. A download records
 * its last change only when it brought new content, and an import records its last success only when it took in
 * everything, so a last success behind the last change leaves content waiting to be imported. So does an import that
 * failed since its last success, as it may have left the archives partly updated.
 */
UE_API TOptional<FString> FindUnimportedDownload(const FString& LocInfoPath);

}

#undef UE_API
