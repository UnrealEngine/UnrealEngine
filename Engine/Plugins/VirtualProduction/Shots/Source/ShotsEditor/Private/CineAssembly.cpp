// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssembly.h"

#include "CineAssemblyNamingTokens.h"
#include "NamingTokensEngineSubsystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/AssetRegistryTagsContext.h"

#define LOCTEXT_NAMESPACE "CineAssembly"

const FName UCineAssembly::AssetRegistryTag_AssemblyType = "AssemblyType";

UCineAssembly::UCineAssembly()
{
	MetadataJsonObject = MakeShared<FJsonObject>();
}

const UCineAssemblySchema* UCineAssembly::GetSchema() const
{
	return BaseSchema.Get();
}

void UCineAssembly::SetSchema(UCineAssemblySchema* InSchema)
{
	// Remove all metadata associated with the old schema before changing it
	if (BaseSchema)
	{
		for (const FAssemblyMetadataDesc& MetadataDesc : BaseSchema->AssemblyMetadata)
		{
			MetadataJsonObject->RemoveField(MetadataDesc.Key);
		}
	}

	BaseSchema = InSchema;

	// Add all metadata associated with the new schema (initialized to the default values for each field)
	if (BaseSchema)
	{
		for (const FAssemblyMetadataDesc& MetadataDesc : BaseSchema->AssemblyMetadata)
		{
			if (MetadataDesc.DefaultValue.IsType<FString>())
			{
				const FString& DefaultValue = MetadataDesc.DefaultValue.Get<FString>();
				MetadataJsonObject->SetStringField(MetadataDesc.Key, DefaultValue);
			}
			else if (MetadataDesc.DefaultValue.IsType<bool>())
			{
				const bool& DefaultValue = MetadataDesc.DefaultValue.Get<bool>();
				MetadataJsonObject->SetBoolField(MetadataDesc.Key, DefaultValue);
			}
			else if (MetadataDesc.DefaultValue.IsType<double>())
			{
				const double& DefaultValue = MetadataDesc.DefaultValue.Get<double>();
				MetadataJsonObject->SetNumberField(MetadataDesc.Key, DefaultValue);
			}
		}
	}
}

void UCineAssembly::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

	const FString AssemblyType = BaseSchema ? BaseSchema->SchemaName : TEXT("");
	Context.AddTag(FAssetRegistryTag(AssetRegistryTag_AssemblyType, AssemblyType, FAssetRegistryTag::ETagType::TT_Alphabetical, FAssetRegistryTag::TD_None));

	// Add tags associated with the assembly metadata
	for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : MetadataJsonObject->Values)
	{
		FString ValueString;
		if (MetadataJsonObject->TryGetStringField(Pair.Key, ValueString))
		{
			Context.AddTag(FAssetRegistryTag(*Pair.Key, ValueString, FAssetRegistryTag::ETagType::TT_Alphabetical, FAssetRegistryTag::TD_None));
		}
	}
}

void UCineAssembly::GetAssetRegistryTagMetadata(TMap<FName, FAssetRegistryTagMetadata>& OutMetadata) const
{
	Super::GetAssetRegistryTagMetadata(OutMetadata);

	OutMetadata.Add(AssetRegistryTag_AssemblyType, FAssetRegistryTagMetadata()
		.SetDisplayName(LOCTEXT("AssemblyType_Label", "AssemblyType"))
		.SetTooltip(LOCTEXT("AssemblyType_Tooltip", "The assembly type of this instance"))
	);
}

void UCineAssembly::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UCineAssembly, InstanceMetadata))
	{
		UpdateInstanceMetadata();
	}
}

void UCineAssembly::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	FString JsonString;

	if (Ar.IsSaving())
 	{
 		TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&JsonString);
 		FJsonSerializer::Serialize(MetadataJsonObject.ToSharedRef(), JsonWriter);
 	}

	Ar << JsonString;

	if (Ar.IsLoading())
	{
		TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(JsonString);
		FJsonSerializer::Deserialize(JsonReader, MetadataJsonObject);

		// After the JsonObject has been loaded, add a naming token for each of its keys
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : MetadataJsonObject->Values)
		{
			AddMetadataNamingToken(Pair.Key);
		}
	}
}

FString UCineAssembly::GetFullMetadataString() const
{
	FString JsonString;

	TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&JsonString);
	FJsonSerializer::Serialize(MetadataJsonObject.ToSharedRef(), JsonWriter);

	return JsonString;
}

void UCineAssembly::AddMetadataAsString(FString InKey, FString InValue)
{
	Modify();
	MetadataJsonObject->SetStringField(InKey, InValue);
	AddMetadataNamingToken(InKey);
}

void UCineAssembly::AddMetadataAsBool(FString InKey, bool InValue)
{
	Modify();
	MetadataJsonObject->SetBoolField(InKey, InValue);
	AddMetadataNamingToken(InKey);
}

void UCineAssembly::AddMetadataAsNumber(FString InKey, double InValue)
{
	Modify();
	MetadataJsonObject->SetNumberField(InKey, InValue);
	AddMetadataNamingToken(InKey);
}

bool UCineAssembly::GetMetadataAsString(FString InKey, FString& OutValue) const
{
	if (!MetadataJsonObject->TryGetStringField(InKey, OutValue))
	{
		OutValue = TEXT("");
		return false;
	}
	return true;
}

bool UCineAssembly::GetMetadataAsBool(FString InKey, bool& OutValue) const
{
	if (!MetadataJsonObject->TryGetBoolField(InKey, OutValue))
	{
		OutValue = false;
		return false;
	}
	return true;
}

bool UCineAssembly::GetMetadataAsNumber(FString InKey, double& OutValue) const
{
	if (!MetadataJsonObject->TryGetNumberField(InKey, OutValue))
	{
		OutValue = 0;
		return false;
	}
	return true;
}

void UCineAssembly::UpdateInstanceMetadata()
{
	// Copy our metadata key list so that we can remove keys as we encounter them in the map non-destructively
	TArray<FName> InstanceMetadataKeysCopy = InstanceMetadataKeys;
	for (const TPair<FName, FString>& Pair : InstanceMetadata)
	{
		if (!Pair.Key.IsNone())
		{
			if (InstanceMetadataKeys.Contains(Pair.Key))
			{
				// This is an existing metadata key that we are already tracking
				InstanceMetadataKeysCopy.Remove(Pair.Key);
			}
			else
			{
				// This is a new metadata key that we were not previously tracking
				InstanceMetadataKeys.Add(Pair.Key);
			}

			AddMetadataAsString(Pair.Key.ToString(), Pair.Value);
		}
	}

	// If there are any keys remaining in our copy of the metadata key list, then those keys must have been removed from the instance metadata map
	for (const FName& Key : InstanceMetadataKeysCopy)
	{
		MetadataJsonObject->RemoveField(Key.ToString());
	}
}

void UCineAssembly::AddMetadataNamingToken(const FString& InKey)
{
	UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
	UCineAssemblyNamingTokens* CineAssemblyNamingTokens = Cast<UCineAssemblyNamingTokens>(NamingTokensSubsystem->GetNamingTokens(UCineAssemblyNamingTokens::TokenNamespace));

	CineAssemblyNamingTokens->AddMetadataToken(InKey);
}

#undef LOCTEXT_NAMESPACE
