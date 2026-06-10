// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "Delegates/DelegateCombinations.h"
#include "Delegates/Delegate.h"

struct FFortSolarisDelegates
{
    DECLARE_MULTICAST_DELEGATE(FOnKnownLoadBuiltinPluginsCompleted);
    DECLARE_DELEGATE_RetVal(bool, FAreBuiltinPluginsLoading);

    static SOLARISBRIDGE_API bool AreBuiltinPluginsLoading();
    static SOLARISBRIDGE_API FOnKnownLoadBuiltinPluginsCompleted OnKnownLoadBuiltinPluginsCompleted;

private:
    friend class UFortGameFeaturePluginManager;
    static SOLARISBRIDGE_API FAreBuiltinPluginsLoading AreBuiltinPluginsLoadingHelper;
};
