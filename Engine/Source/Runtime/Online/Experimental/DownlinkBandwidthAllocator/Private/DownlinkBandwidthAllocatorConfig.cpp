// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DownlinkBandwidthAllocatorConfig.h"
#include "DownlinkBandwidthAllocatorSubsystem.h"
#include "Engine/Engine.h"
#include "Misc/OutputDevice.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DownlinkBandwidthAllocatorConfig)

namespace DLBWConfigPreset
{
	template<typename T>
	bool ImportFieldValue(const FString& Text, TOptional<T>& OutValue)
	{
		T Value{};
		if (!LexTryParseString(Value, *Text))
		{
			return false;
		}
		OutValue = Value;
		return true;
	}

	bool ImportPriorityValue(const FString& Text, TOptional<UE::BandwidthAllocatorInterface::EBandwidthPriority>& OutValue)
	{
		for (UE::BandwidthAllocatorInterface::EBandwidthPriority Priority : { UE::BandwidthAllocatorInterface::HighPriority, UE::BandwidthAllocatorInterface::MediumPriority, UE::BandwidthAllocatorInterface::LowPriority, UE::BandwidthAllocatorInterface::WhenAvailable })
		{
			if (Text.Equals(LexToString(Priority), ESearchCase::IgnoreCase))
			{
				OutValue = Priority;
				return true;
			}
		}
		return false;
	}

	// Key is the part after "Service.", in the form <ServiceName>.<Field>. Returns false if the field is unknown or Value does not parse.
	bool ImportServiceField(FBandwidthAllocatorConfigPreset& Preset, const FString& Key, const FString& Value)
	{
		FString ServiceName;
		FString Field;
		if (!Key.Split(TEXT("."), &ServiceName, &Field, ESearchCase::CaseSensitive, ESearchDir::FromEnd) || ServiceName.IsEmpty())
		{
			return false;
		}

		FBandwidthAllocatorServiceOverride* Override = Preset.ServiceOverrides.FindByPredicate(
			[&ServiceName](const FBandwidthAllocatorServiceOverride& Candidate)
			{
				return Candidate.ServiceName.Equals(ServiceName, ESearchCase::CaseSensitive);
			});
		if (Override == nullptr)
		{
			Override = &Preset.ServiceOverrides.AddDefaulted_GetRef();
			Override->ServiceName = ServiceName;
		}

		if (Field == TEXT("BandwidthThrottleLimitInKbps"))
		{
			return ImportFieldValue(Value, Override->BandwidthThrottleLimitInKbps);
		}
		if (Field == TEXT("GuaranteedBandwidthInKbps"))
		{
			return ImportFieldValue(Value, Override->GuaranteedBandwidthInKbps);
		}
		if (Field == TEXT("InGameplayPriority"))
		{
			return ImportPriorityValue(Value, Override->InGameplayPriority);
		}
		if (Field == TEXT("IdleGameplayPriority"))
		{
			return ImportPriorityValue(Value, Override->IdleGameplayPriority);
		}
		return false;
	}

	// Returns false if Key is not a preset field or Value does not parse as the field's type
	bool ImportField(FBandwidthAllocatorConfigPreset& Preset, const FString& Key, const FString& Value)
	{
		const FString ServicePrefix = TEXT("Service.");
		if (Key.StartsWith(ServicePrefix))
		{
			return ImportServiceField(Preset, Key.RightChop(ServicePrefix.Len()), Value);
		}

		if (Key == TEXT("Name"))
		{
			Preset.Name = FName(*Value);
			return true;
		}
		if (Key == TEXT("CapOverrideKbps"))
		{
			return ImportFieldValue(Value, Preset.CapOverrideKbps);
		}
		if (Key == TEXT("DisableGameplayReserveBudget"))
		{
			return ImportFieldValue(Value, Preset.DisableGameplayReserveBudget);
		}

#define UE_DLBW_IMPORT_CONFIG_FIELD(Type, FieldName) \
		if (Key == TEXT(#FieldName)) \
		{ \
			return ImportFieldValue(Value, Preset.Overrides.FieldName); \
		}
		UE_DLBW_CONFIG_FIELDS(UE_DLBW_IMPORT_CONFIG_FIELD)
#undef UE_DLBW_IMPORT_CONFIG_FIELD

		return false;
	}
}

bool FBandwidthAllocatorConfigPreset::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	if (*Buffer != TCHAR('('))
	{
		return false;
	}

	const TCHAR* Close = FCString::Strchr(Buffer, TCHAR(')'));
	if (Close == nullptr)
	{
		return false;
	}

	const FString Line = FString::ConstructFromPtrSize(Buffer, UE_PTRDIFF_TO_INT32(Close - Buffer + 1));
	const FString Body = Line.Mid(1, Line.Len() - 2);
	Buffer = Close + 1;

	*this = FBandwidthAllocatorConfigPreset{};

	TArray<FString> Entries;
	Body.ParseIntoArray(Entries, TEXT(","));
	for (const FString& Entry : Entries)
	{
		FString Key;
		FString Value;
		if (!Entry.Split(TEXT("="), &Key, &Value) || !DLBWConfigPreset::ImportField(*this, Key.TrimStartAndEnd(), Value.TrimStartAndEnd()))
		{
			UE_LOGF(LogDownlinkBandwidthAllocator, Warning, "FBandwidthAllocatorConfigPreset: Ignoring '%ls' in ConfigPresets entry %ls", *Entry, *Line);
		}
	}

	if (Name.IsNone())
	{
		UE_LOGF(LogDownlinkBandwidthAllocator, Warning, "FBandwidthAllocatorConfigPreset: ConfigPresets entry has no Name, so net.DLBW.ConfigPreset cannot select it: %ls", *Line);
	}

	return true;
}

void UDownlinkBandwidthAllocatorConfig::PostReloadConfig(class FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);

	UDownlinkBandwidthAllocatorSubsystem::MarkConfigPresetsChanged();

	if (UDownlinkBandwidthAllocatorSubsystem* Allocator = GEngine ? GEngine->GetEngineSubsystem<UDownlinkBandwidthAllocatorSubsystem>() : nullptr)
	{
		Allocator->ApplyAllocatorConfig();
	}
}
