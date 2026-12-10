// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

namespace UE::InsightsMCP
{

/** Display text for one metric, from the [Insights.Metrics] section of UnrealInsightsMetrics.ini. */
struct FMetricDescriptor
{
	FString Label;
	FString Description;
	/** Names of an Enum metric's values, indexed by value. An empty entry is a value without a name. */
	TArray<FString> EnumNames;
};

/**
 * The display text the editor's metrics views read from UnrealInsightsMetrics.ini, loaded on first use. A missing,
 * unreadable or unfamiliar ini gives no display text. Only engine config is read (this program is its own project),
 * so entries a game project adds in its DefaultUnrealInsightsMetrics.ini are not seen here.
 *
 * Mirrors UE::Insights::Metrics::FMetricsDisplayConfig (TraceInsights MetricsTable.cpp), which this program can't
 * link, except that empty EnumNames entries are kept so later names stay at their values, enum names are trimmed,
 * string-table texts count as missing, and text field keys are first looked up outside quoted text.
 */
class FMetricsDisplayInfo
{
public:
	static const FMetricsDisplayInfo& Get();

	bool HasDisplayInfo() const;

	const FMetricDescriptor* Find(const FString& Name) const;

	const FString* FindEnumName(const FString& Name, int64 Value) const;

private:
	/**
	 * Parses the Metric= lines of [Insights.Metrics]. Lines without a Name are skipped, fields that are missing or
	 * don't parse are left empty, and entries for the same name merge with later non-empty fields winning.
	 */
	[[nodiscard]] static TMap<FString, FMetricDescriptor> ParseLines(TConstArrayView<FString> Lines);

	void Load();

	TMap<FString, FMetricDescriptor> InfoByName;
};

} // namespace UE::InsightsMCP
