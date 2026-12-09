// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

/** Result of an IEditorSysConfigFeature's system check, ordered by severity */
UENUM()
enum class EEditorSysConfigStatus : uint8
{
	// No check has run yet
	Unknown,
	// A check is running
	Pending,
	// The check found nothing to report
	Pass,
	// Worth surfacing, but not a fault
	Info,
	// A Warning
	Warning,
	// A Failure
	Fail,
};

/** Hand-written rather than derived from the UENUM, so renaming a value does not change the string reported to analytics. */
inline const TCHAR* LexToString(EEditorSysConfigStatus Status)
{
	switch (Status)
	{
	case EEditorSysConfigStatus::Unknown:	return TEXT("Unknown");
	case EEditorSysConfigStatus::Pending:	return TEXT("Pending");
	case EEditorSysConfigStatus::Pass:		return TEXT("Pass");
	case EEditorSysConfigStatus::Info:		return TEXT("Info");
	case EEditorSysConfigStatus::Warning:	return TEXT("Warning");
	case EEditorSysConfigStatus::Fail:		return TEXT("Fail");
	}

	checkNoEntry();
	return TEXT("Unknown");
}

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
		IModularFeatures& ModularFeatures = IModularFeatures::Get();
		const FName FeatureName = GetModularFeatureName();

		IModularFeatures::FScopedLockModularFeatureList Lock;
		// Walked by index rather than with GetModularFeatureImplementations, which allocates a TArray per call.
		const int32 NumFeatures = ModularFeatures.GetModularFeatureImplementationCount(FeatureName);
		for (int32 FeatureIndex = 0; FeatureIndex < NumFeatures; ++FeatureIndex)
		{
			IEditorSysConfigFeature* Feature = static_cast<IEditorSysConfigFeature*>(ModularFeatures.GetModularFeatureImplementation(FeatureName, FeatureIndex));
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
	 * Returns the feature's version GUID. This must be unique per feature and stable across sessions: it is used to
	 * persist whether the feature is ignored (see IsFeatureIgnored) and to resolve the feature by version.
	 */
	virtual FGuid GetVersion() const = 0;
	/** Returns the flags describing how this feature's issue can be remediated. */
	virtual EEditorSysConfigFeatureRemediationFlags GetRemediationFlags() const = 0;

	/** Returns the result of the most recent system check. */
	virtual EEditorSysConfigStatus GetStatus() const = 0;
	/** Returns the current status description. Plain text only, no rich-text markup. */
	virtual FText GetStatusDescription() const = 0;

	/** Whether the Fix action applies to the current status. */
	virtual bool IsCurrentStatusFixable() const = 0;

	/** Whether the assistant offers the Ignore and Restore actions for this feature. */
	virtual bool SupportsIgnoring() const = 0;

	/**
	 * Whether this feature is currently ignored, so the assistant hides it from the fault notification.
	 * This can be true while SupportsIgnoring() is false, for a feature suppressed by something outside the assistant.
	 */
	virtual bool IsFeatureIgnored() const = 0;
	/**
	 * Ignores this feature and persists the choice.
	 * Implementation must broadcast OnChanged for the UI and the fault notification to refresh.
	 */
	virtual void IgnoreFeature() = 0;
	/**
	 * Clears this feature's ignored state and persists the choice.
	 * Implementation must broadcast OnChanged for the UI and the fault notification to refresh.
	 */
	virtual void RestoreIgnoredFeature() = 0;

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
