// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/Widgets/Utils/SRelativeTime.h"

#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Timespan.h"
#include "ProvenanceStyle.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ProvenanceLineage"

namespace UE::AssetProvenanceUI::SRelativeTimeDetail
{
/** Older times show as a date instead. */
constexpr int32 DaysShownRelative = 7;

static FText FormatRelative(const FDateTime& InTimeUtc, const FDateTime& InNowUtc)
{
	const FTimespan Age = InNowUtc - InTimeUtc;
	if (Age < FTimespan::FromMinutes(1.0))
	{
		return LOCTEXT("JustNow", "just now");
	}

	if (Age < FTimespan::FromHours(1.0))
	{
		return FText::Format(LOCTEXT("MinutesAgo", "{0}m ago"), FText::AsNumber(FMath::FloorToInt32(Age.GetTotalMinutes())));
	}

	if (Age < FTimespan::FromDays(1.0))
	{
		return FText::Format(LOCTEXT("HoursAgo", "{0}h ago"), FText::AsNumber(FMath::FloorToInt32(Age.GetTotalHours())));
	}

	if (Age < FTimespan::FromDays(DaysShownRelative))
	{
		return FText::Format(LOCTEXT("DaysAgo", "{0}d ago"), FText::AsNumber(FMath::FloorToInt32(Age.GetTotalDays())));
	}

	return FText::AsDate(InTimeUtc, EDateTimeStyle::Medium);
}
}

namespace UE::AssetProvenanceUI
{
void SRelativeTime::Construct(const FArguments& InArgs)
{
	TimeUtc = InArgs._TimeUtc;
	const FText Tooltip = TimeUtc.IsSet() ? FText::AsDateTime(*TimeUtc) : LOCTEXT("NoTimeTooltip", "No time was recorded.");

	ChildSlot
	[
		SNew(STextBlock)
		.Text(this, &SRelativeTime::GetRelativeText)
		.ToolTipText(Tooltip)
		.ColorAndOpacity(FProvenanceStyle::Get().GetSlateColor("SubduedText.Color"))
	];
}

FText SRelativeTime::GetRelativeText() const
{
	return TimeUtc.IsSet() ? SRelativeTimeDetail::FormatRelative(*TimeUtc, FDateTime::UtcNow()) : LOCTEXT("NoTime", "n/a");
}
}

#undef LOCTEXT_NAMESPACE
