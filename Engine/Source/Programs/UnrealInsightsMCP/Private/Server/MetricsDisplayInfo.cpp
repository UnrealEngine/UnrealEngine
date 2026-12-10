// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetricsDisplayInfo.h"

#include "UnrealInsightsMCP.h"

#include "Internationalization/Text.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/CString.h"
#include "Misc/Parse.h"
#include "UObject/NameTypes.h"

namespace UE::InsightsMCP
{

namespace Private
{

/**
 * Finds Key= outside quoted text, so text inside another field can't pass for it. Quote tracking ignores
 * backslash escapes, so when a lone \" hides the key, falls back to the editor's plain search.
 */
static const TCHAR* FindTextField(const TCHAR* Line, const TCHAR* Key)
{
	const TCHAR* Found = FCString::Strifind(Line, Key, /*bSkipQuotedChars*/ true);
	return Found ? Found : FCString::Strifind(Line, Key);
}

static bool ParseStringField(const TCHAR* Line, const TCHAR* Key, FString& OutValue)
{
	if (!FParse::Value(Line, Key, OutValue))
	{
		return false;
	}
	OutValue.RemoveFromEnd(TEXT(")"));
	OutValue.TrimStartAndEndInline();
	return !OutValue.IsEmpty();
}

/** Reads Key=NSLOCTEXT(...), Key=INVTEXT(...) or Key="Text" as the editor does, keeping the source string. */
static bool ParseTextField(const TCHAR* Line, const TCHAR* Key, FString& OutValue)
{
	const TCHAR* Field = FindTextField(Line, Key);
	if (!Field)
	{
		return false;
	}

	FText Text;
	constexpr bool bRequiresQuotes = true;
	if (!FTextStringHelper::ReadFromBuffer(Field + FCString::Strlen(Key), Text, nullptr, nullptr, bRequiresQuotes))
	{
		return false;
	}

	// This program loads no string tables, so a LOCTABLE reference would only yield the missing-entry placeholder.
	FName TableId;
	FString TableKey;
	if (FTextInspector::GetTableIdAndKey(Text, TableId, TableKey))
	{
		return false;
	}

	OutValue = FTextInspector::GetSourceStringRef(Text);
	return !OutValue.IsEmpty();
}

} // namespace Private

const FMetricsDisplayInfo& FMetricsDisplayInfo::Get()
{
	static const FMetricsDisplayInfo Info = []()
	{
		FMetricsDisplayInfo Loaded;
		Loaded.Load();
		return Loaded;
	}();
	return Info;
}

TMap<FString, FMetricDescriptor> FMetricsDisplayInfo::ParseLines(TConstArrayView<FString> Lines)
{
	TMap<FString, FMetricDescriptor> Result;

	for (const FString& Line : Lines)
	{
		FString Name;
		if (!Private::ParseStringField(*Line, TEXT("Name="), Name))
		{
			continue;
		}

		FMetricDescriptor Parsed;
		Private::ParseTextField(*Line, TEXT("Label="), Parsed.Label);
		Private::ParseTextField(*Line, TEXT("Description="), Parsed.Description);

		FString EnumNames;
		if (Private::ParseStringField(*Line, TEXT("EnumNames="), EnumNames))
		{
			EnumNames.ParseIntoArray(Parsed.EnumNames, TEXT("|"), /*InCullEmpty*/ false);
			for (FString& EnumName : Parsed.EnumNames)
			{
				EnumName.TrimStartAndEndInline();
			}
		}

		FMetricDescriptor& Merged = Result.FindOrAdd(Name);
		if (!Parsed.Label.IsEmpty())
		{
			Merged.Label = MoveTemp(Parsed.Label);
		}
		if (!Parsed.Description.IsEmpty())
		{
			Merged.Description = MoveTemp(Parsed.Description);
		}
		if (!Parsed.EnumNames.IsEmpty())
		{
			Merged.EnumNames = MoveTemp(Parsed.EnumNames);
		}
	}

	for (TMap<FString, FMetricDescriptor>::TIterator It = Result.CreateIterator(); It; ++It)
	{
		const FMetricDescriptor& Info = It.Value();
		if (Info.Label.IsEmpty() && Info.Description.IsEmpty() && Info.EnumNames.IsEmpty())
		{
			It.RemoveCurrent();
		}
	}

	return Result;
}

bool FMetricsDisplayInfo::HasDisplayInfo() const
{
	return !InfoByName.IsEmpty();
}

const FMetricDescriptor* FMetricsDisplayInfo::Find(const FString& Name) const
{
	return InfoByName.Find(Name);
}

const FString* FMetricsDisplayInfo::FindEnumName(const FString& Name, int64 Value) const
{
	const FMetricDescriptor* Info = InfoByName.Find(Name);
	if (!Info || Value < 0 || Value >= Info->EnumNames.Num())
	{
		return nullptr;
	}
	const FString& EnumName = Info->EnumNames[int32(Value)];
	return EnumName.IsEmpty() ? nullptr : &EnumName;
}

void FMetricsDisplayInfo::Load()
{
	FString MetricsIni;
	if (!GConfig || !FConfigContext::ReadIntoGConfig().Load(TEXT("UnrealInsightsMetrics"), MetricsIni))
	{
		UE_LOGF(LogInsightsMCP, Log, "Could not load UnrealInsightsMetrics; metrics are reported without labels, descriptions or enum names.");
		return;
	}

	TArray<FString> Lines;
	GConfig->GetArray(TEXT("Insights.Metrics"), TEXT("Metric"), Lines, MetricsIni);
	InfoByName = ParseLines(Lines);

	UE_LOGF(LogInsightsMCP, Log, "Loaded display info for %d metrics from %ls.", InfoByName.Num(), *MetricsIni);
}

} // namespace UE::InsightsMCP
