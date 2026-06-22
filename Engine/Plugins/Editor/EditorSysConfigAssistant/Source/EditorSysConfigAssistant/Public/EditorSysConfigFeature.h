// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Features/IModularFeature.h"
#include "Internationalization/Text.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"


enum class EEditorSysConfigFeatureRemediationFlags : uint32
{
	NoAutomatedRemediation		= 0,
	HasAutomatedRemediation		= 1 << 0,
	RequiresElevation			= 1 << 1,
	RequiresApplicationRestart	= 1 << 2,
#if PLATFORM_WINDOWS
	// Windows specific support for system restart
	RequiresSystemRestart		= 1 << 3,
#endif
	// When set, ApplySysConfigChanges still runs the feature's action but the issue is NOT
	// auto-removed from the list and StartSystemCheck is NOT re-run. Use for features whose
	// remediation we cannot verify from the editor (e.g. opening a Settings page the user must
	// interact with). The Ignore button is the only way to dismiss such issues.
	RequiresManualResolution	= 1 << 4,
};
ENUM_CLASS_FLAGS(EEditorSysConfigFeatureRemediationFlags);

class IEditorSysConfigFeature : public IModularFeature
{
public:
	virtual ~IEditorSysConfigFeature() = default;

	static FName GetModularFeatureName()
	{
		static FName FeatureName = FName(TEXT("EditorSysConfigFeature"));
		return FeatureName;
	}

	virtual FText GetDisplayName() const = 0;
	virtual FText GetDisplayDescription() const = 0;
	virtual FGuid GetVersion() const = 0;
	virtual EEditorSysConfigFeatureRemediationFlags GetRemediationFlags() const = 0;
	
	/** Called from the game thread, encouraged to perform work asynchronously */
	virtual void StartSystemCheck() = 0;

	/** Called from the game thread, must complete synchronously */
	virtual void ApplySysConfigChanges(TArray<FString>& OutElevatedCommands) = 0;
};
