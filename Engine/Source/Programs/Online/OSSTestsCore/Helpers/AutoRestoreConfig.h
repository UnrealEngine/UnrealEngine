// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Templates/UnrealTemplate.h"

/** Whether a config override tells consumers about the change */
enum class EGConfigBroadcast : uint8
{
	/** Write GConfig only. For consumers that read config directly, or that are created after the value is set. */
	None,
	/** Broadcast TSOnConfigSectionsChanged for the section after each set and after the restore, as a hotfix does, so live consumers re-read it. */
	OnSetAndReset
};

/**
 * Sets a value in GConfig and restores its original value (or removes the key if it had none) on destruction or explicit Reset.
 * With EGConfigBroadcast::OnSetAndReset it broadcasts TSOnConfigSectionsChanged after each set and after the restore.
 */
template<typename T>
class TAutoRestoreGConfig
{
public:
	UE_NONCOPYABLE(TAutoRestoreGConfig);

	TAutoRestoreGConfig(const TCHAR* InSectionName, const TCHAR* InKeyName, const FString& InFileName, EGConfigBroadcast InBroadcast = EGConfigBroadcast::None)
		: SectionName(InSectionName), KeyName(InKeyName), FileName(InFileName), Broadcast(InBroadcast)
	{
	}

	/** Constructor with the value to set */
	TAutoRestoreGConfig(const TCHAR* InSectionName, const TCHAR* InKeyName, const FString& InFileName, const T& InValue,
		EGConfigBroadcast InBroadcast = EGConfigBroadcast::None)
		: TAutoRestoreGConfig(InSectionName, InKeyName, InFileName, InBroadcast)
	{
		SetValue(InValue);
	}

	~TAutoRestoreGConfig()
	{
		Reset();
	}

	void Reset()
	{
		if (bRetrievedInitialValue)
		{
			if (InitialValue.IsSet())
			{
				WriteValue(InitialValue.GetValue());
				InitialValue.Reset();
			}
			else
			{
				FConfigFile* ConfigFile = GConfig->FindConfigFile(FileName);
				CHECK(ConfigFile);
				if (ConfigFile)
				{
					ConfigFile->RemoveKeyFromSection(SectionName, KeyName);
				}
			}
			bRetrievedInitialValue = false;
			BroadcastIfEnabled();
		}
	}

	bool IsSet() const
	{
		return bRetrievedInitialValue;
	}

	/** Writes NewValue; the first call records the value to restore. */
	void SetValue(const T& NewValue)
	{
		if (!bRetrievedInitialValue)
		{
			T PrevValue = {};
			if (GConfig->GetValue(SectionName, KeyName, PrevValue, FileName))
			{
				InitialValue.Emplace(PrevValue);
			}
			bRetrievedInitialValue = true;
		}
		WriteValue(NewValue);
		BroadcastIfEnabled();
	}

private:
	void WriteValue(const T& NewValue)
	{
		if constexpr (std::is_same_v<T, FString>)
		{
			GConfig->SetString(SectionName, KeyName, *NewValue, FileName);
		}
		else if constexpr (std::is_same_v<T, bool>)
		{
			GConfig->SetBool(SectionName, KeyName, NewValue, FileName);
		}
		else if constexpr (std::is_same_v<T, int32>)
		{
			GConfig->SetInt(SectionName, KeyName, NewValue, FileName);
		}
		else if constexpr (std::is_same_v<T, float>)
		{
			GConfig->SetFloat(SectionName, KeyName, NewValue, FileName);
		}
		else if constexpr (std::is_same_v<T, double>)
		{
			GConfig->SetDouble(SectionName, KeyName, NewValue, FileName);
		}
		else if constexpr (std::is_same_v<T, TArray<FString>>)
		{
			GConfig->SetArray(SectionName, KeyName, NewValue, FileName);
		}
		else
		{
			static_assert(sizeof(T) == 0, "TAutoRestoreGConfig: unsupported type");
		}
	}

	void BroadcastIfEnabled() const
	{
		if (Broadcast == EGConfigBroadcast::OnSetAndReset)
		{
			FCoreDelegates::TSOnConfigSectionsChanged().Broadcast(FileName, TSet<FString>{ FString(SectionName) });
		}
	}

	TOptional<T> InitialValue;
	bool bRetrievedInitialValue = false;
	const TCHAR* SectionName;
	const TCHAR* KeyName;
	const FString FileName;
	const EGConfigBroadcast Broadcast;
};
