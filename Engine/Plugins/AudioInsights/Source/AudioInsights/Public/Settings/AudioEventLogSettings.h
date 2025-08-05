// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/DelegateCombinations.h"
#include "Engine/DeveloperSettings.h"

#include "AudioEventLogSettings.generated.h"

#define LOCTEXT_NAMESPACE "AudioInsights"

/** FAudioEventLogVisibleColumns
 *
 * Control which columns are visible in the Audio Event Log tab.
 */
USTRUCT()
struct FAudioEventLogVisibleColumns
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = EventLog)
	bool bMessageID = false;

	UPROPERTY(EditAnywhere, config, Category = EventLog)
	bool bTimestamp = true;

	UPROPERTY(EditAnywhere, config, Category = EventLog)
	bool bPlayOrder = true;

	UPROPERTY(EditAnywhere, config, Category = EventLog)
	bool bEvent = true;

	UPROPERTY(EditAnywhere, config, Category = EventLog)
	bool bAsset = true;

	UPROPERTY(EditAnywhere, config, Category = EventLog)
	bool bActor = true;

	UPROPERTY(EditAnywhere, config, Category = EventLog)
	bool bCategory = true;

	bool GetIsVisible(FName ColumnId) const
	{
		const FName PropertyName(TEXT("b") + ColumnId.ToString());
		if (const FProperty* Property = StaticStruct()->FindPropertyByName(PropertyName))
		{
			if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
			{
				return BoolProperty->GetPropertyValue_InContainer(this);
			}
		}

		ensureMsgf(false, TEXT("No VisibleColumns setting for ColumnId: %s"), *ColumnId.ToString());
		return false;
	}

	void SetIsVisible(FName ColumnId, bool bIsVisible)
	{
		const FName PropertyName(TEXT("b") + ColumnId.ToString());
		if (const FProperty* Property = StaticStruct()->FindPropertyByName(PropertyName))
		{
			if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property))
			{
				BoolProperty->SetPropertyValue_InContainer(this, bIsVisible);
			}
		}
	}
};

USTRUCT()
struct FAudioEventLogSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, config, Category = EventLog)
	FAudioEventLogVisibleColumns VisibleColumns;

#if WITH_EDITOR
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnReadEventLogSettings, const FAudioEventLogSettings&);
	static AUDIOINSIGHTS_API FOnReadEventLogSettings OnReadSettings;

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnWriteEventLogSettings, FAudioEventLogSettings&);
	static AUDIOINSIGHTS_API FOnWriteEventLogSettings OnWriteSettings;

	DECLARE_MULTICAST_DELEGATE(FOnRequestReadEventLogSettings);
	static AUDIOINSIGHTS_API FOnRequestReadEventLogSettings OnRequestReadSettings;

	DECLARE_MULTICAST_DELEGATE(FOnRequestWriteEventLogSettings);
	static AUDIOINSIGHTS_API FOnRequestWriteEventLogSettings OnRequestWriteSettings;
#endif // WITH_EDITOR
};

#undef LOCTEXT_NAMESPACE