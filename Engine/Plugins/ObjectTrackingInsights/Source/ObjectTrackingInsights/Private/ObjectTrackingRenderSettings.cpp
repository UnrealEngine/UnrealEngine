// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ObjectTrackingRenderSettings.h"

#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "ObjectTrackingInsightsLog.h"
#include "UObject/Class.h"

namespace UE::ObjectTrackingInsights::RenderSettings
{
	namespace Private
	{
		constexpr const TCHAR* SettingsName = TEXT("UnrealInsightsSettings");
		constexpr const TCHAR* Section = TEXT("Insights.ObjectTracking.CategoryRenderSettings");

		// One array entry per category, holding the whole FObjectTrackingSavedCategoryRenderSettings as struct text.
		constexpr const TCHAR* KeyCategorySettings = TEXT("CategorySettings");

		// The struct importer accepts any enumerator name, including the UHT-generated _MAX (always the last entry).
		template <typename EnumType>
		void SanitizeEnum(EnumType& InOutValue, EnumType InDefault)
		{
			if (static_cast<int64>(InOutValue) >= StaticEnum<EnumType>()->NumEnums() - 1)
			{
				InOutValue = InDefault;
			}
		}
	}

	void Load(TMap<FString, FObjectTrackingCategoryRenderSettings>& OutSettings)
	{
		using namespace Private;

		OutSettings.Empty();

		FString SettingsIni;
		if (!FConfigContext::ReadIntoGConfig().Load(SettingsName, SettingsIni))
		{
			return;
		}

		TArray<FString> Entries;
		GConfig->GetArray(Section, KeyCategorySettings, Entries, SettingsIni);

		const FObjectTrackingCategoryRenderSettings Defaults;
		UScriptStruct* SavedStruct = FObjectTrackingSavedCategoryRenderSettings::StaticStruct();
		for (const FString& Entry : Entries)
		{
			// Fields missing from the entry keep their default values.
			FObjectTrackingSavedCategoryRenderSettings Saved;
			if (!SavedStruct->ImportText(*Entry, &Saved, nullptr, PPF_None, GLog, SavedStruct->GetName()) || Saved.Category.IsEmpty())
			{
				UE_LOGF(LogObjectTrackingInsights, Warning, "Ignoring malformed category render settings entry: %ls", *Entry);
				continue;
			}

			SanitizeEnum(Saved.Settings.ColorMode, Defaults.ColorMode);
			SanitizeEnum(Saved.Settings.MarkerShape, Defaults.MarkerShape);
			OutSettings.Add(Saved.Category, Saved.Settings);
		}
	}

	bool Save(const TMap<FString, FObjectTrackingCategoryRenderSettings>& InSettings)
	{
		using namespace Private;

		FString SettingsIni;
		if (!FConfigContext::ReadIntoGConfig().Load(SettingsName, SettingsIni))
		{
			return false;
		}

		UScriptStruct* SavedStruct = FObjectTrackingSavedCategoryRenderSettings::StaticStruct();

		TArray<FString> Entries;
		Entries.Reserve(InSettings.Num());
		for (const TPair<FString, FObjectTrackingCategoryRenderSettings>& Pair : InSettings)
		{
			FObjectTrackingSavedCategoryRenderSettings Saved;
			Saved.Category = Pair.Key;
			Saved.Settings = Pair.Value;

			// Export every field (no defaults delta) so saved values don't change if code defaults change later.
			FString& Entry = Entries.AddDefaulted_GetRef();
			SavedStruct->ExportText(Entry, &Saved, nullptr, nullptr, PPF_None, nullptr);
		}

		// SetArray replaces the whole key (an empty array removes it), so a shrinking/emptied set never leaves stale
		// entries behind. Not using EmptySection, which immediately flushes the file to disk.
		GConfig->SetArray(Section, KeyCategorySettings, Entries, SettingsIni);

		return GConfig->Flush(false, SettingsIni);
	}
}
