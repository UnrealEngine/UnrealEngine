// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SlateIM.h"

#include "Containers/StringView.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CString.h"

#include <limits>

namespace SlateIM::Private
{
	// GConfig is created late in engine init and GGameUserSettingsIni is only set once the config system has loaded it
	bool CanUseSettings()
	{
		return GConfig != nullptr && !GGameUserSettingsIni.IsEmpty();
	}

	FString GetSettingsSection(const FStringView& Section)
	{
		FString SectionName(TEXT("SlateIM."));
		SectionName.Append(Section);
		return SectionName;
	}

	// Batches the writes of several SaveSetting calls, e.g. a tool saving all its options at once, into a single file write
	static constexpr float kFlushDelaySeconds = 1.0f;
	static FTSTicker::FDelegateHandle PendingFlushHandle;

	void FlushSettingsFile()
	{
		if (CanUseSettings())
		{
			GConfig->Flush(false, GGameUserSettingsIni);
		}
	}

	void RequestFlush()
	{
		if (PendingFlushHandle.IsValid())
		{
			return;
		}

		PendingFlushHandle = FTSTicker::GetCoreTicker().AddTicker(TEXT("SlateIMFlushSettings"), kFlushDelaySeconds, [](float)
		{
			PendingFlushHandle.Reset();
			FlushSettingsFile();
			return false;
		});
	}

	void SaveSettingString(const FStringView& Section, const FStringView& Key, const TCHAR* Value)
	{
		if (!CanUseSettings())
		{
			return;
		}

		const FString SectionName = GetSettingsSection(Section);
		const FString KeyName(Key);

		FString SavedValue;
		if (GConfig->GetString(*SectionName, *KeyName, SavedValue, GGameUserSettingsIni) && SavedValue.Equals(Value, ESearchCase::CaseSensitive))
		{
			return;
		}

		GConfig->SetString(*SectionName, *KeyName, Value, GGameUserSettingsIni);
		RequestFlush();
	}
}

namespace SlateIM
{
	bool LoadSetting(const FStringView& Section, const FStringView& Key, bool& InOutValue)
	{
		return Private::CanUseSettings() && GConfig->GetBool(*Private::GetSettingsSection(Section), *FString(Key), InOutValue, GGameUserSettingsIni);
	}

	bool LoadSetting(const FStringView& Section, const FStringView& Key, int32& InOutValue)
	{
		return Private::CanUseSettings() && GConfig->GetInt(*Private::GetSettingsSection(Section), *FString(Key), InOutValue, GGameUserSettingsIni);
	}

	bool LoadSetting(const FStringView& Section, const FStringView& Key, float& InOutValue)
	{
		return Private::CanUseSettings() && GConfig->GetFloat(*Private::GetSettingsSection(Section), *FString(Key), InOutValue, GGameUserSettingsIni);
	}

	bool LoadSetting(const FStringView& Section, const FStringView& Key, FString& InOutValue)
	{
		return Private::CanUseSettings() && GConfig->GetString(*Private::GetSettingsSection(Section), *FString(Key), InOutValue, GGameUserSettingsIni);
	}

	void SaveSetting(const FStringView& Section, const FStringView& Key, bool Value)
	{
		// Same text as FConfigFile::SetBool
		Private::SaveSettingString(Section, Key, Value ? TEXT("True") : TEXT("False"));
	}

	void SaveSetting(const FStringView& Section, const FStringView& Key, int32 Value)
	{
		Private::SaveSettingString(Section, Key, *LexToString(Value));
	}

	void SaveSetting(const FStringView& Section, const FStringView& Key, float Value)
	{
		// Same format as FConfigFile::SetFloat, so the value round-trips without precision loss
		TCHAR Text[MAX_SPRINTF];
		FCString::Sprintf(Text, TEXT("%.*g"), std::numeric_limits<float>::max_digits10, Value);
		Private::SaveSettingString(Section, Key, Text);
	}

	void SaveSetting(const FStringView& Section, const FStringView& Key, const FStringView& Value)
	{
		Private::SaveSettingString(Section, Key, *FString(Value));
	}

	void FlushSettings()
	{
		if (!Private::PendingFlushHandle.IsValid())
		{
			return;
		}

		FTSTicker::RemoveTicker(Private::PendingFlushHandle);
		Private::PendingFlushHandle.Reset();
		Private::FlushSettingsFile();
	}
}
