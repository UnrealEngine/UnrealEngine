// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "LocalizationStepPhase.h"
#include "LocalizationSteps.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** Resolves a config's CommandletClass name to something the job can run. This module's own steps are always
 * available; anything else needs a host resolver, which is what keeps a headless run from silently skipping
 * work it cannot do. */
class FStepRegistry
{
public:
	/** Creates the named step, or null when nothing can supply it in this process. */
	static UE_API TUniquePtr<IStep> Create(FName CommandletClassName);

	/** Whether Create would return a step for this name. */
	static UE_API bool CanCreate(FName CommandletClassName);

	/** Installs the host's resolver, consulted for any name this module does not implement. The editor installs one
	 * that looks the name up as a UClass and drives it as a commandlet. Returns the resolver it replaces, for the
	 * caller to put back when it is done. */
	static UE_API TFunction<TUniquePtr<IStep>(FName)> SetHostResolver(TFunction<TUniquePtr<IStep>(FName)> InResolver);
};

}

#undef UE_API
