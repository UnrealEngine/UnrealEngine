// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "EditorSysConfigFeature.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "UObject/NameTypes.h"

#include "EditorSysConfigColumns.generated.h"

namespace UE::EditorSysConfigAssistant
{
	inline const FName FeatureDataTableName = TEXT("EditorSysConfigFeatureDataTable");

	/** Domain for the data storage mapping that finds a feature's row by its GetVersion() GUID. */
	inline const FName FeatureRowMappingDomain = TEXT("EditorSysConfigFeatures");
}

/**
 * A system config feature's data, mirrored by UEditorSysConfigAssistantSubsystem::UpdateFeatureTedsData.
 */
USTRUCT(DisplayName = "System Config Feature Data")
struct FEditorSysConfigFeatureDataColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/**
	 * The feature's version GUID. This must be unique per feature and stable across sessions: the
	 * subsystem uses it to persist whether the feature is ignored, and to resolve the feature by version.
	 */
	UPROPERTY()
	FGuid FeatureVersion;

	/** The feature's display name. */
	UPROPERTY()
	FText DisplayName;

	/** The feature's description. May contain rich-text markup such as a hyperlink. */
	UPROPERTY()
	FText DisplayDescription;

	/** The current value of the feature. */
	UPROPERTY()
	FText DisplayValue;

	/** Current status description. Plain text only; no rich-text markup. */
	UPROPERTY()
	FText StatusDescription;

	/** The result of the most recent system check. */
	UPROPERTY()
	EEditorSysConfigStatus Status = EEditorSysConfigStatus::Pending;

	/** How the feature's issue can be remediated. */
	UPROPERTY()
	EEditorSysConfigFeatureRemediationFlags RemediationFlags = EEditorSysConfigFeatureRemediationFlags::NoAutomatedRemediation;

	/**
	 * Whether the Fix action applies to the current status.
	 * Stored separately because a feature may treat a Warning as fixable, so this is not derivable from Status alone.
	 */
	UPROPERTY()
	bool bIsCurrentStatusFixable = false;

	/** Whether the card offers the Ignore and Restore actions for this feature. */
	UPROPERTY()
	bool bSupportsIgnoring = false;

	/** Whether the user has ignored this feature on this machine. */
	UPROPERTY()
	bool bIsIgnored = false;
};
