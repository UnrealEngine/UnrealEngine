// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "Misc/Guid.h"

/** Delegate type for applying the remediation of the feature with this version GUID. */
DECLARE_DELEGATE_OneParam(FOnApplySysConfigChange, FGuid)

/** Delegate type for ignoring the feature with this version GUID on this machine. */
DECLARE_DELEGATE_OneParam(FOnIgnoreSysConfigFeature, FGuid)

/** Delegate type for restoring the feature with this version GUID, clearing its ignore. */
DECLARE_DELEGATE_OneParam(FOnRestoreSysConfigFeature, FGuid)

/** Delegate type for re-running the check of the feature with this version GUID. */
DECLARE_DELEGATE_OneParam(FOnRefreshSysConfigFeature, FGuid)
