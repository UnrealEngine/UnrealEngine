// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PluginReferenceDescriptor.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "JsonUtils/JsonObjectArrayUpdater.h"
#include "ProjectDescriptor.h"
#include "RapidJsonPluginLoading.h"
#include "JsonUtils/JsonConversion.h"

#define LOCTEXT_NAMESPACE "PluginDescriptor"

namespace PluginReferenceDescriptor
{
	FString GetPluginRefKey(const FPluginReferenceDescriptor& PluginRef)
	{
		return PluginRef.Name;
	}

	bool TryGetPluginRefJsonObjectKey(const FJsonObject& JsonObject, FString& OutKey)
	{
		return JsonObject.TryGetStringField(TEXT("Name"), OutKey);
	}

	void UpdatePluginRefJsonObject(const FPluginReferenceDescriptor& PluginRef, FJsonObject& JsonObject)
	{
		PluginRef.UpdateJson(JsonObject);
	}
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FPluginReferenceDescriptor::FPluginReferenceDescriptor(FString InName, bool bInEnabled)
	: Name(MoveTemp(InName))
	, bEnabled(bInEnabled)
	, bOptional(false)
	, bActivate(false)
	, bHasExplicitPlatforms(false)
{ }
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#if UE_STRIP_DEPRECATED_PROPERTIES
struct FPluginReferenceDescriptor::FOptionalFields
{
	FString Description;
	FString MarketplaceURL;
	TArray<FString> PlatformAllowList;
	TArray<FString> PlatformDenyList;
	TArray<EBuildConfiguration> TargetConfigurationAllowList;
	TArray<EBuildConfiguration> TargetConfigurationDenyList;
	TArray<EBuildTargetType> TargetAllowList;
	TArray<EBuildTargetType> TargetDenyList;
	TArray<EBuildTargetType> TargetsToExplicitlyLoad;
	TArray<FString> SupportedTargetPlatforms;
};

// Getters return a shared empty value while OptionalFields is null; setters only allocate it for a non-empty value
#define UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(FieldType, FieldName) \
	const FieldType& FPluginReferenceDescriptor::Get##FieldName() const \
	{ \
		static const FieldType Empty; \
		return OptionalFields.IsValid() ? OptionalFields->FieldName : Empty; \
	} \
	void FPluginReferenceDescriptor::Set##FieldName(FieldType In##FieldName) \
	{ \
		if (!OptionalFields.IsValid()) \
		{ \
			if (In##FieldName.IsEmpty()) \
			{ \
				return; \
			} \
			OptionalFields = MakePimpl<FOptionalFields, EPimplPtrMode::DeepCopy>(); \
		} \
		OptionalFields->FieldName = MoveTemp(In##FieldName); \
	}
#else
#define UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(FieldType, FieldName) \
	PRAGMA_DISABLE_DEPRECATION_WARNINGS \
	const FieldType& FPluginReferenceDescriptor::Get##FieldName() const \
	{ \
		return FieldName; \
	} \
	void FPluginReferenceDescriptor::Set##FieldName(FieldType In##FieldName) \
	{ \
		FieldName = MoveTemp(In##FieldName); \
	} \
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // UE_STRIP_DEPRECATED_PROPERTIES

UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(FString, Description)
UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(FString, MarketplaceURL)
UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(TArray<FString>, PlatformAllowList)
UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(TArray<FString>, PlatformDenyList)
UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(TArray<EBuildConfiguration>, TargetConfigurationAllowList)
UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(TArray<EBuildConfiguration>, TargetConfigurationDenyList)
UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(TArray<EBuildTargetType>, TargetAllowList)
UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(TArray<EBuildTargetType>, TargetDenyList)
UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(TArray<EBuildTargetType>, TargetsToExplicitlyLoad)
UE_PLUGIN_REFERENCE_OPTIONAL_FIELD(TArray<FString>, SupportedTargetPlatforms)

#undef UE_PLUGIN_REFERENCE_OPTIONAL_FIELD


bool FPluginReferenceDescriptor::IsEnabledForPlatform( const FString& Platform ) const
{
	// If it's not enabled at all, return false
	if(!bEnabled)
	{
		return false;
	}

	// If there is a list of allowed platform platforms, and this isn't one of them, return false
	const TArray<FString>& LocalPlatformAllowList = GetPlatformAllowList();
	if( (bHasExplicitPlatforms || LocalPlatformAllowList.Num() > 0) && !LocalPlatformAllowList.Contains(Platform))
	{
		return false;
	}

	// If this platform is denied, also return false
	if(GetPlatformDenyList().Contains(Platform))
	{
		return false;
	}

	return true;
}

bool FPluginReferenceDescriptor::IsEnabledForTarget(EBuildTargetType TargetType) const
{
    // If it's not enabled at all, return false
    if (!bEnabled)
    {
        return false;
    }

    // If there is a list of allowed targets, and this isn't one of them, return false
    const TArray<EBuildTargetType>& LocalTargetAllowList = GetTargetAllowList();
    if (LocalTargetAllowList.Num() > 0 && !LocalTargetAllowList.Contains(TargetType))
    {
        return false;
    }

    // If this platform is denied, also return false
    if (GetTargetDenyList().Contains(TargetType))
    {
        return false;
    }

    return true;
}

bool FPluginReferenceDescriptor::IsEnabledForTargetConfiguration(EBuildConfiguration Configuration) const
{
	// If it's not enabled at all, return false
	if (!bEnabled)
	{
		return false;
	}

	// If there is a list of allowed target configurations, and this isn't one of them, return false
	const TArray<EBuildConfiguration>& LocalTargetConfigurationAllowList = GetTargetConfigurationAllowList();
	if (LocalTargetConfigurationAllowList.Num() > 0 && !LocalTargetConfigurationAllowList.Contains(Configuration))
	{
		return false;
	}

	// If this target configuration is denied, also return false
	if (GetTargetConfigurationDenyList().Contains(Configuration))
	{
		return false;
	}

	return true;
}

bool FPluginReferenceDescriptor::IsSupportedTargetPlatform(const FString& Platform) const
{
	const TArray<FString>& LocalSupportedTargetPlatforms = GetSupportedTargetPlatforms();
	if (bHasExplicitPlatforms)
	{
		return LocalSupportedTargetPlatforms.Contains(Platform);
	}
	else
	{
		return LocalSupportedTargetPlatforms.Num() == 0 || LocalSupportedTargetPlatforms.Contains(Platform);
	}
}

TOptional<FText> UE::Projects::Private::Read(UE::Json::FConstObject Object, FPluginReferenceDescriptor& Result)
{
	using namespace UE::Json;

#if WITH_EDITOR
	Result.CachedJson = ConvertRapidJsonToSharedJsonObject(Object);
	Result.AdditionalFieldsToWrite.Reset();
#endif // WITH_EDITOR

	// Get the name
	if (!TryGetStringField(Object, TEXT("Name"), Result.Name))
	{
		return LOCTEXT("PluginReferenceWithoutName", "Plugin references must have a 'Name' field");
	}

	// Get the enabled field
	if (!TryGetBoolField(Object, TEXT("Enabled"), Result.bEnabled))
	{
		return LOCTEXT("PluginReferenceWithoutEnabled", "Plugin references must have an 'Enabled' field");
	}

	// Read the optional field
	TryGetBoolField(Object, TEXT("Optional"), Result.bOptional);

	TryGetBoolField(Object, TEXT("Activate"), Result.bActivate);

	// The optional fields are read into locals seeded with the current values, so a missing field leaves the value unchanged

	// Read the metadata for users that don't have the plugin installed
	FString Description = Result.GetDescription();
	TryGetStringField(Object, TEXT("Description"), Description);
	Result.SetDescription(MoveTemp(Description));
	FString MarketplaceURL = Result.GetMarketplaceURL();
	TryGetStringField(Object, TEXT("MarketplaceURL"), MarketplaceURL);
	Result.SetMarketplaceURL(MoveTemp(MarketplaceURL));

	// Get the platform lists
	TArray<FString> PlatformAllowList = Result.GetPlatformAllowList();
	TryGetStringArrayFieldWithDeprecatedFallback(Object, TEXT("PlatformAllowList"), TEXT("WhitelistPlatforms"), /*out*/ PlatformAllowList);
	Result.SetPlatformAllowList(MoveTemp(PlatformAllowList));
	TArray<FString> PlatformDenyList = Result.GetPlatformDenyList();
	TryGetStringArrayFieldWithDeprecatedFallback(Object, TEXT("PlatformDenyList"), TEXT("BlacklistPlatforms"), /*out*/ PlatformDenyList);
	Result.SetPlatformDenyList(MoveTemp(PlatformDenyList));

	// Get the target configuration lists
	TArray<EBuildConfiguration> TargetConfigurationAllowList = Result.GetTargetConfigurationAllowList();
	TryGetEnumArrayFieldWithDeprecatedFallback(Object, TEXT("TargetConfigurationAllowList"), TEXT("WhitelistTargetConfigurations"), /*out*/ TargetConfigurationAllowList);
	Result.SetTargetConfigurationAllowList(MoveTemp(TargetConfigurationAllowList));
	TArray<EBuildConfiguration> TargetConfigurationDenyList = Result.GetTargetConfigurationDenyList();
	TryGetEnumArrayFieldWithDeprecatedFallback(Object, TEXT("TargetConfigurationDenyList"), TEXT("BlacklistTargetConfigurations"), /*out*/ TargetConfigurationDenyList);
	Result.SetTargetConfigurationDenyList(MoveTemp(TargetConfigurationDenyList));

	// Get the target lists
	TArray<EBuildTargetType> TargetAllowList = Result.GetTargetAllowList();
	TryGetEnumArrayFieldWithDeprecatedFallback(Object, TEXT("TargetAllowList"), TEXT("WhitelistTargets"), /*out*/ TargetAllowList);
	Result.SetTargetAllowList(MoveTemp(TargetAllowList));
	TArray<EBuildTargetType> TargetDenyList = Result.GetTargetDenyList();
	TryGetEnumArrayFieldWithDeprecatedFallback(Object, TEXT("TargetDenyList"), TEXT("BlacklistTargets"), /*out*/ TargetDenyList);
	Result.SetTargetDenyList(MoveTemp(TargetDenyList));

	// Get the target list for explicitly loading targets
	TArray<EBuildTargetType> TargetsToExplicitlyLoad = Result.GetTargetsToExplicitlyLoad();
	TryGetEnumArrayField(Object, TEXT("TargetsToExplicitlyLoad"), /*out*/ TargetsToExplicitlyLoad);
	Result.SetTargetsToExplicitlyLoad(MoveTemp(TargetsToExplicitlyLoad));

	// Get the supported platform list
	TArray<FString> SupportedTargetPlatforms = Result.GetSupportedTargetPlatforms();
	TryGetStringArrayField(Object, TEXT("SupportedTargetPlatforms"), SupportedTargetPlatforms);
	Result.SetSupportedTargetPlatforms(MoveTemp(SupportedTargetPlatforms));
	TryGetBoolField(Object, TEXT("HasExplicitPlatforms"), Result.bHasExplicitPlatforms);

	int32 ReadVersion;
	if (TryGetNumberField(Object, TEXT("Version"), ReadVersion))
	{
		Result.RequestedVersion = ReadVersion;
		if (!Result.bEnabled)
		{
			return LOCTEXT("PluginReferenceDisabledWithVersion", "Plugin references cannot be used to disable explicit versions. Remove the 'Version' field when 'Enabled' is false.");
			}
		}

	return {};
}

bool FPluginReferenceDescriptor::Read(const TSharedRef<FJsonObject>& Object, FText* OutFailReason /*= nullptr*/)
{
	return UE::Projects::Private::ReadFromDefaultJson(*Object, *this, OutFailReason);
}

bool FPluginReferenceDescriptor::Read(const FJsonObject& Object, FText* OutFailReason /*= nullptr*/, TSharedPtr<FJsonObject> ObjectPtr /*= nullptr*/)
{
	return UE::Projects::Private::ReadFromDefaultJson(Object, *this, OutFailReason);
}

bool FPluginReferenceDescriptor::Read(const FJsonObject& Object, FText& OutFailReason, TSharedPtr<FJsonObject> ObjectPtr /*= nullptr*/)
{
	return UE::Projects::Private::ReadFromDefaultJson(Object, *this, &OutFailReason);
}

bool FPluginReferenceDescriptor::ReadArray(const FJsonObject& Object, const TCHAR* Name, TArray<FPluginReferenceDescriptor>& OutPlugins, FText* OutFailReason /*= nullptr*/)
{
	return UE::Projects::Private::ReadArrayFromDefaultJson(Object, Name, OutPlugins, OutFailReason);
}

bool FPluginReferenceDescriptor::ReadArray(const FJsonObject& Object, const TCHAR* Name, TArray<FPluginReferenceDescriptor>& OutPlugins, FText& OutFailReason)
{
	return UE::Projects::Private::ReadArrayFromDefaultJson(Object, Name, OutPlugins, &OutFailReason);
}

void FPluginReferenceDescriptor::Write(TJsonWriter<>& Writer) const
{
	TSharedPtr<FJsonObject> PluginRefJsonObject = MakeShared<FJsonObject>();

#if WITH_EDITOR
	if (CachedJson.IsValid())
	{
		FJsonObject::Duplicate(/*Source=*/ CachedJson, /*Dest=*/ PluginRefJsonObject);
	}
#endif //if WITH_EDITOR

	UpdateJson(*PluginRefJsonObject);

	FJsonSerializer::Serialize(PluginRefJsonObject.ToSharedRef(), Writer);
}

void FPluginReferenceDescriptor::UpdateJson(FJsonObject& JsonObject) const
{
	JsonObject.SetStringField(TEXT("Name"), Name);
	JsonObject.SetBoolField(TEXT("Enabled"), bEnabled);

	if (bActivate)
	{
		JsonObject.SetBoolField(TEXT("Activate"), bActivate);
	}
	else
	{
		JsonObject.RemoveField(TEXT("Activate"));
	}

	if (bEnabled && bOptional)
	{
		JsonObject.SetBoolField(TEXT("Optional"), bOptional);
	}
	else
	{
		JsonObject.RemoveField(TEXT("Optional"));
	}

	const FString& LocalDescription = GetDescription();
	if (LocalDescription.Len() > 0)
	{
		JsonObject.SetStringField(TEXT("Description"), LocalDescription);
	}
	else
	{
		JsonObject.RemoveField(TEXT("Description"));
	}

	const FString& LocalMarketplaceURL = GetMarketplaceURL();
	if (LocalMarketplaceURL.Len() > 0)
	{
		JsonObject.SetStringField(TEXT("MarketplaceURL"), LocalMarketplaceURL);
	}
	else
	{
		JsonObject.RemoveField(TEXT("MarketplaceURL"));
	}

	const TArray<FString>& LocalPlatformAllowList = GetPlatformAllowList();
	if (LocalPlatformAllowList.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> PlatformAllowListValues;
		for (const FString& Platform : LocalPlatformAllowList)
		{
			PlatformAllowListValues.Add(MakeShareable(new FJsonValueString(Platform)));
		}
		JsonObject.SetArrayField(TEXT("PlatformAllowList"), PlatformAllowListValues);
	}
	else
	{
		JsonObject.RemoveField(TEXT("PlatformAllowList"));
	}

	const TArray<FString>& LocalPlatformDenyList = GetPlatformDenyList();
	if (LocalPlatformDenyList.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> PlatformDenyListValues;
		for (const FString& Platform : LocalPlatformDenyList)
		{
			PlatformDenyListValues.Add(MakeShareable(new FJsonValueString(Platform)));
		}
		JsonObject.SetArrayField(TEXT("PlatformDenyList"), PlatformDenyListValues);
	}
	else
	{
		JsonObject.RemoveField(TEXT("PlatformDenyList"));
	}

	const TArray<EBuildConfiguration>& LocalTargetConfigurationAllowList = GetTargetConfigurationAllowList();
	if (LocalTargetConfigurationAllowList.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> TargetConfigurationAllowListValues;
		for (EBuildConfiguration Config : LocalTargetConfigurationAllowList)
		{
			TargetConfigurationAllowListValues.Add(MakeShareable(new FJsonValueString(LexToString(Config))));
		}
		JsonObject.SetArrayField(TEXT("TargetConfigurationAllowList"), TargetConfigurationAllowListValues);
	}
	else
	{
		JsonObject.RemoveField(TEXT("TargetConfigurationAllowList"));
	}

	const TArray<EBuildConfiguration>& LocalTargetConfigurationDenyList = GetTargetConfigurationDenyList();
	if (LocalTargetConfigurationDenyList.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> TargetConfigurationDenyListValues;
		for (EBuildConfiguration Config : LocalTargetConfigurationDenyList)
		{
			TargetConfigurationDenyListValues.Add(MakeShareable(new FJsonValueString(LexToString(Config))));
		}
		JsonObject.SetArrayField(TEXT("TargetConfigurationDenyList"), TargetConfigurationDenyListValues);
	}
	else
	{
		JsonObject.RemoveField(TEXT("TargetConfigurationDenyList"));
	}

	const TArray<EBuildTargetType>& LocalTargetAllowList = GetTargetAllowList();
	if (LocalTargetAllowList.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> TargetAllowListValues;
		for (EBuildTargetType Target : LocalTargetAllowList)
		{
			TargetAllowListValues.Add(MakeShareable(new FJsonValueString(LexToString(Target))));
		}
		JsonObject.SetArrayField(TEXT("TargetAllowList"), TargetAllowListValues);
	}
	else
	{
		JsonObject.RemoveField(TEXT("TargetAllowList"));
	}

	const TArray<EBuildTargetType>& LocalTargetDenyList = GetTargetDenyList();
	if (LocalTargetDenyList.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> TargetDenyListValues;
		for (EBuildTargetType Target : LocalTargetDenyList)
		{
			TargetDenyListValues.Add(MakeShareable(new FJsonValueString(LexToString(Target))));
		}
		JsonObject.SetArrayField(TEXT("TargetDenyList"), TargetDenyListValues);
	}
	else
	{
		JsonObject.RemoveField(TEXT("TargetDenyList"));
	}

	const TArray<EBuildTargetType>& LocalTargetsToExplicitlyLoad = GetTargetsToExplicitlyLoad();
	if (LocalTargetsToExplicitlyLoad.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> TargetsToExplicitlyLoadValues;
		for (EBuildTargetType Target : LocalTargetsToExplicitlyLoad)
		{
			TargetsToExplicitlyLoadValues.Add(MakeShareable(new FJsonValueString(LexToString(Target))));
		}
		JsonObject.SetArrayField(TEXT("TargetsToExplicitlyLoad"), TargetsToExplicitlyLoadValues);
	}
	else
	{
		JsonObject.RemoveField(TEXT("TargetsToExplicitlyLoad"));
	}

	const TArray<FString>& LocalSupportedTargetPlatforms = GetSupportedTargetPlatforms();
	if (LocalSupportedTargetPlatforms.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> SupportedTargetPlatformValues;
		for (const FString& SupportedTargetPlatform : LocalSupportedTargetPlatforms)
		{
			SupportedTargetPlatformValues.Add(MakeShareable(new FJsonValueString(SupportedTargetPlatform)));
		}
		JsonObject.SetArrayField(TEXT("SupportedTargetPlatforms"), SupportedTargetPlatformValues);
	}
	else
	{
		JsonObject.RemoveField(TEXT("SupportedTargetPlatforms"));
	}

	if (bHasExplicitPlatforms)
	{
		JsonObject.SetBoolField(TEXT("HasExplicitPlatforms"), bHasExplicitPlatforms);
	}
	else
	{
		JsonObject.RemoveField(TEXT("HasExplicitPlatforms"));
	}

	if (bEnabled && RequestedVersion.IsSet())
	{
		JsonObject.SetNumberField(TEXT("Version"), RequestedVersion.GetValue());
	}
	else
	{
		JsonObject.RemoveField(TEXT("Version"));
	}

	// Remove deprecated fields
	JsonObject.RemoveField(TEXT("WhitelistPlatforms"));
	JsonObject.RemoveField(TEXT("BlacklistPlatforms"));
	JsonObject.RemoveField(TEXT("WhitelistTargetConfigurations"));
	JsonObject.RemoveField(TEXT("BlacklistTargetConfigurations"));
	JsonObject.RemoveField(TEXT("WhitelistTargets"));
	JsonObject.RemoveField(TEXT("BlacklistTargets"));

#if WITH_EDITOR
	for (const auto& KVP : AdditionalFieldsToWrite)
	{
		JsonObject.SetField(KVP.Key, FJsonValue::Duplicate(KVP.Value));
	}
#endif //if WITH_EDITOR
}

void FPluginReferenceDescriptor::WriteArray(TJsonWriter<>& Writer, const TCHAR* ArrayName, const TArray<FPluginReferenceDescriptor>& Plugins)
{
	if (Plugins.Num() > 0)
	{
		Writer.WriteArrayStart(ArrayName);

		for (const FPluginReferenceDescriptor& PluginRef : Plugins)
		{
			PluginRef.Write(Writer);
		}

		Writer.WriteArrayEnd();
	}
}

void FPluginReferenceDescriptor::UpdateArray(FJsonObject& JsonObject, const TCHAR* ArrayName, const TArray<FPluginReferenceDescriptor>& Plugins)
{
	typedef FJsonObjectArrayUpdater<FPluginReferenceDescriptor, FString> FPluginRefJsonArrayUpdater;

	FPluginRefJsonArrayUpdater::Execute(
		JsonObject, ArrayName, Plugins, 
		FPluginRefJsonArrayUpdater::FGetElementKey::CreateStatic(PluginReferenceDescriptor::GetPluginRefKey),
		FPluginRefJsonArrayUpdater::FTryGetJsonObjectKey::CreateStatic(PluginReferenceDescriptor::TryGetPluginRefJsonObjectKey),
		FPluginRefJsonArrayUpdater::FUpdateJsonObject::CreateStatic(PluginReferenceDescriptor::UpdatePluginRefJsonObject),
		FPluginRefJsonArrayUpdater::FSortArray::CreateLambda([&Plugins](TArray<TSharedPtr<FJsonValue>>& NewJsonValues) {
			// Sort the json array to match the same order as the plugin array. Without the sort, new entries are appended at the end
			for (int32 StartIndex = 0; StartIndex < Plugins.Num(); ++StartIndex)
			{
				const FString PluginRefKey = PluginReferenceDescriptor::GetPluginRefKey(Plugins[StartIndex]);
				for (int32 Index = StartIndex; Index < NewJsonValues.Num(); ++Index)
				{
					const TSharedPtr<FJsonObject>* ExistingJsonValueAsObject;
					if (NewJsonValues[Index]->TryGetObject(ExistingJsonValueAsObject))
					{
						FString ElementKey;
						if (PluginReferenceDescriptor::TryGetPluginRefJsonObjectKey(**ExistingJsonValueAsObject, ElementKey))
						{
							if (ElementKey == PluginRefKey)
							{
								NewJsonValues.Swap(StartIndex, Index);
								break;
							}
						}
					}
				}
			}
		})
	);
}

#if WITH_EDITOR
bool FPluginReferenceDescriptor::GetAdditionalStringField(const FString& Key, FString& OutValue) const
{
	if (const TSharedPtr<FJsonValue>* ValuePtr = AdditionalFieldsToWrite.Find(Key))
	{
		const TSharedPtr<FJsonValue>& Value = *ValuePtr;
		if (Value && Value->Type == EJson::String)
		{
			OutValue = Value->AsString();
			return true;
		}
	}

	if (CachedJson)
	{
		if (TSharedPtr<FJsonValue> Value = CachedJson->TryGetField(Key))
		{
			if (Value->Type == EJson::String)
			{
				OutValue = Value->AsString();
				return true;
			}
		}
	}

	return false;
}
#endif //if WITH_EDITOR

#undef LOCTEXT_NAMESPACE
