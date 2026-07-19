// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "Features/IModularFeatures.h"
#include "Internationalization/Text.h"
#include "Misc/AssertionMacros.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"

#include "EditorSysConfigFeature.generated.h"

UENUM(meta = (Bitflags))
enum class EEditorSysConfigFeatureRemediationFlags : uint32
{
	NoAutomatedRemediation		= 0,
	HasAutomatedRemediation		= 1 << 0,
	RequiresElevation			= 1 << 1,
	RequiresApplicationRestart	= 1 << 2,
	// Windows specific support for system restart
	RequiresSystemRestart		= 1 << 3,
	// When set, applying the fix runs the feature's action but does not re-run the check afterward, because
	// the editor cannot verify the remediation (e.g. a Settings page the user must interact with). The
	// feature keeps its current status until the next check or until the user ignores it.
	RequiresManualResolution	= 1 << 4,
};
ENUM_CLASS_FLAGS(EEditorSysConfigFeatureRemediationFlags);

/** Result of an IEditorSysConfigFeature's system check. */
UENUM()
enum class EEditorSysConfigStatus : uint8
{
	Unknown,
	Pending,
	Pass,
	Warning,
	Fail,
};

/** Broadcast by a feature when its data has changed. */
DECLARE_MULTICAST_DELEGATE(FOnEditorSysConfigFeatureChanged);

class IEditorSysConfigFeature : public IModularFeature
{
public:
	virtual ~IEditorSysConfigFeature() = default;

	static FName GetModularFeatureName()
	{
		static FName FeatureName = FName(TEXT("EditorSysConfigFeature"));
		return FeatureName;
	}

	/** Returns the registered feature with this version, or null if none is registered. */
	static IEditorSysConfigFeature* FindRegisteredByVersion(const FGuid& Version)
	{
		check(IsInGameThread());
		IModularFeatures::FScopedLockModularFeatureList Lock;
		const TArray<IEditorSysConfigFeature*> Features = IModularFeatures::Get().GetModularFeatureImplementations<IEditorSysConfigFeature>(GetModularFeatureName());
		for (IEditorSysConfigFeature* Feature : Features)
		{
			if (Feature->GetVersion() == Version)
			{
				return Feature;
			}
		}
		return nullptr;
	}

	/** Returns the feature's display name. */
	virtual FText GetDisplayName() const = 0;
	/** Returns the feature's description. May contain rich-text markup such as a hyperlink. */
	virtual FText GetDisplayDescription() const = 0;
	/** Returns the current value of the feature. */
	virtual FText GetDisplayValue() const = 0;
	/**
	 * Returns the feature's version GUID. This must be unique per feature and stable across sessions: the
	 * subsystem uses it to persist whether the feature is ignored, and to resolve the feature by version.
	 */
	virtual FGuid GetVersion() const = 0;
	/** Returns the flags describing how this feature's issue can be remediated. */
	virtual EEditorSysConfigFeatureRemediationFlags GetRemediationFlags() const = 0;

	/** Returns the result of the most recent system check. */
	virtual EEditorSysConfigStatus GetStatus() const = 0;
	/** Returns the current status description. Plain text only, no rich-text markup. */
	virtual FText GetStatusDescription() const = 0;

	/** Whether the Fix action applies to the current status. Defaults to failures only. Override to also fix a Warning. */
	virtual bool IsCurrentStatusFixable() const
	{
		return GetStatus() == EEditorSysConfigStatus::Fail;
	}

	/**
	 * Starts the feature's check unless one is already running, which bForceRecheck overrides. The check runs asynchronously,
	 * so the feature reports EEditorSysConfigStatus::Pending until its result is ready. Call on the game thread.
	 */
	void StartSystemCheck(bool bForceRecheck = false)
	{
		if (!bForceRecheck && GetStatus() == EEditorSysConfigStatus::Pending)
		{
			return;
		}
		PerformSystemCheck();
	}

	/**
	 * Applies the feature's remediation. Called on the game thread and must complete synchronously. Commands that
	 * need elevation are appended to OutElevatedCommands, which the subsystem runs in one elevated process.
	 */
	virtual void ApplySysConfigChanges(TArray<FString>& OutElevatedCommands) = 0;

	/** Returns the delegate broadcast when this feature's data changes. */
	virtual FOnEditorSysConfigFeatureChanged& OnChanged() = 0;

protected:
	/**
	 * Runs the feature's check and updates the cached status. Runs on the game thread, so an implementation can set
	 * the status and broadcast synchronously before starting any asynchronous work.
	 */
	virtual void PerformSystemCheck() = 0;
};
