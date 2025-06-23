// Copyright Epic Games, Inc. All Rights Reserved.

#include "Routers/GlobalConfigurationConfigRouter.h"

#include "GlobalConfigurationDataInternal.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"

namespace GlobalConfigurationConfigRouter_Private
{
	const TCHAR* Section = TEXT("GlobalConfigurationData");
}

FGlobalConfigurationConfigRouter::FGlobalConfigurationConfigRouter()
: IGlobalConfigurationRouter(TEXT("Config"), INT32_MIN)
{
	OnConfigSectionsChanged({}, {});
	FCoreDelegates::TSOnConfigSectionsChanged().AddRaw(this, &FGlobalConfigurationConfigRouter::OnConfigSectionsChanged);
}

FGlobalConfigurationConfigRouter::~FGlobalConfigurationConfigRouter()
{
	FCoreDelegates::TSOnConfigSectionsChanged().RemoveAll(this);
}

TSharedPtr<FJsonValue> FGlobalConfigurationConfigRouter::TryGetDataFromRouter(const FString& EntryName) const
{
	if (const TSharedRef<FJsonValue>* Value = StoredData.Find(EntryName))
	{
		return *Value;
	}
	return {};
}

void FGlobalConfigurationConfigRouter::GetAllDataFromRouter(TMap<FString, TSharedRef<FJsonValue>>& DataOut) const
{
	DataOut = StoredData;
}

void FGlobalConfigurationConfigRouter::OnConfigSectionsChanged(const FString& IniFilename, const TSet<FString>& SectionNames)
{
	if (SectionNames.IsEmpty() || (IniFilename == GEngineIni && SectionNames.Contains(GlobalConfigurationConfigRouter_Private::Section)))
	{
		StoredData.Empty();

		FKeyValueSink Visitor = FKeyValueSink::CreateLambda([this](const TCHAR* Key, const TCHAR* ValueString)
			{
				if (TSharedPtr<FJsonValue> Value = TryParseString(ValueString))
				{
					StoredData.Add(Key, Value.ToSharedRef());
				}
			});

		GConfig->ForEachEntry(Visitor, GlobalConfigurationConfigRouter_Private::Section, GEngineIni);
	}
}