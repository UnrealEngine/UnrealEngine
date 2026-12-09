// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PCGTagAttributesParser.h"

#include "PCGModule.h"
#include "Helpers/PCGBlueprintHelpers.h"
#include "Helpers/PCGTagHelpers.h"

#include "GameFramework/Actor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGTagAttributesParser)

#define LOCTEXT_NAMESPACE "PCGTagAttributesParser"

void FPCGTagAttributesParser::Initialize(const FPCGMetadataDomain* InMetadataDomain)
{
	ReservedAttributeNames.Reset();
	TagToAttributeName.Reset();
	SanitizedAttributeNames.Reset();
	bAnySanitized = false;

	if (InMetadataDomain)
	{
		TArray<FName> AttributeNames;
		TArray<EPCGMetadataTypes> AttributeTypes;
		InMetadataDomain->GetAttributes(AttributeNames, AttributeTypes);
		ReservedAttributeNames.Append(AttributeNames);
	}

	bInitialized = true;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
void FPCGTagAttributesParser::SetupFromDeprecation(const TMap<FName, FPCGMetadataAttributeBase*>& InTagToAttributeMap, const TSet<FName>& InSanitizedAttributeNames)
{
	for (const auto& [TagName, Attribute] : InTagToAttributeMap)
	{
		if (!Attribute)
		{
			continue;
		}
		
		TagToAttributeName.Add(TagName, Attribute->Name);
		ReservedAttributeNames.Remove(Attribute->Name);
	}

	SanitizedAttributeNames = InSanitizedAttributeNames;
}

void FPCGTagAttributesParser::ApplyToDeprecation(FPCGMetadataDomain* InMetadataDomain, TMap<FName, FPCGMetadataAttributeBase*>& OutTagToAttributeMap, TSet<FName>& OutSanitizedAttributeNames) const
{
	for (const auto& [TagName, AttributeName] : TagToAttributeName)
	{
		OutTagToAttributeMap.Add(TagName, InMetadataDomain->GetMutableAttribute(AttributeName));
	}
	
	OutSanitizedAttributeNames = SanitizedAttributeNames;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

void FPCGTagAttributesParser::CreateTagAttribute(FPCGMetadataDomain* InMetadataDomain, const FString& InTag, const AActor* OptionalOriginActor)
{
	const PCG::Private::FParseTagResult TagData(InTag);
	if (!TagData.IsValid())
	{
		return;
	}

	const FName OriginalAttributeName(TagData.GetOriginalAttribute());
	const FName SanitizedAttributeName(TagData.Attribute);

	if (ReservedAttributeNames.Contains(SanitizedAttributeName) || SanitizedAttributeNames.Contains(SanitizedAttributeName) || TagToAttributeName.Contains(OriginalAttributeName))
	{
		return;
	}

	if (!PCG::Private::CreateAttributeFromTag(TagData, InMetadataDomain))
	{
		return;
	}

	if (TagData.HasBeenSanitized())
	{
		bAnySanitized = true;

		if (OptionalOriginActor)
		{
			UE_LOGF(LogPCG, Warning, "Sanitized tag string on actor '%ls' to remove invalid characters: '%ls' -> '%ls'", *OptionalOriginActor->GetName(), *TagData.GetOriginalAttribute(), *TagData.Attribute);
		}
		else
		{
			UE_LOGF(LogPCG, Warning, "Sanitized tag string to remove invalid characters: '%ls' -> '%ls'", *TagData.GetOriginalAttribute(), *TagData.Attribute);
		}
	}

	TagToAttributeName.Add(OriginalAttributeName, SanitizedAttributeName);
	SanitizedAttributeNames.Add(SanitizedAttributeName);
}

void FPCGTagAttributesParser::SetTagAttribute(FPCGMetadataDomain* InMetadataDomain, const FString& InTag, PCGMetadataEntryKey& InOutKey) const
{
	const PCG::Private::FParseTagResult TagData(InTag);
	if (!TagData.IsValid() || !TagToAttributeName.Contains(FName(TagData.GetOriginalAttribute())))
	{
		return;
	}

	InMetadataDomain->InitializeOnSet(InOutKey);
	PCG::Private::SetAttributeFromTag(TagData, InMetadataDomain, InOutKey);
}

namespace PCGTagAttributesParser
{
	FPCGMetadataDomain* GetMutableDomainOrThrow(const FPCGMetadataDomainHandle& InMetadataDomain)
	{
		FPCGMetadataDomainHandle Handle = InMetadataDomain;
		FPCGMetadataDomain* Domain = Handle.GetMutableDomain();
		if (!Domain)
		{
			UPCGBlueprintHelpers::ThrowBlueprintException(LOCTEXT("InvalidOrConstDomain", "[PCG] Metadata domain is invalid or const."));
		}

		return Domain;
	}
	
	UPCGMetadata* ValidateMetadataOrThrow(UPCGMetadata* InMetadata)
	{
		if (!InMetadata)
		{
			UPCGBlueprintHelpers::ThrowBlueprintException(LOCTEXT("InvalidMetadata", "[PCG] Metadata is invalid."));
		}

		return InMetadata;
	}

	const AActor* GetActorOrThrow(const AActor* InActor)
	{
		if (!InActor)
		{
			UPCGBlueprintHelpers::ThrowBlueprintException(LOCTEXT("InvalidActor", "[PCG] Actor is invalid."));
		}

		return InActor;
	}
}

FPCGTagAttributesParser UPCGTagAttributesParserLibrary::MakeTagAttributesParserOnDomain(FPCGMetadataDomainHandle InMetadataDomain)
{
	FPCGTagAttributesParser Parser;
	if (const FPCGMetadataDomain* Domain = PCGTagAttributesParser::GetMutableDomainOrThrow(InMetadataDomain))
	{
		Parser.Initialize(Domain);
	}

	return Parser;
}

FPCGTagAttributesParser UPCGTagAttributesParserLibrary::MakeTagAttributesParser(UPCGMetadata* InMetadata)
{
	FPCGTagAttributesParser Parser;
	if (PCGTagAttributesParser::ValidateMetadataOrThrow(InMetadata))
	{
		Parser.Initialize(InMetadata->GetDefaultMetadataDomain());
	}

	return Parser;
}

void UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromStringsOnDomain(FPCGTagAttributesParser& InParser, FPCGMetadataDomainHandle InMetadataDomain, int64& InKey, const TArray<FString>& InStrings)
{
	if (FPCGMetadataDomain* Domain = PCGTagAttributesParser::GetMutableDomainOrThrow(InMetadataDomain))
	{
		InParser.CreateAndSetTagAttributes(Domain, InStrings, InKey);
	}
}

void UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTagsOnDomain(FPCGTagAttributesParser& InParser, FPCGMetadataDomainHandle InMetadataDomain, int64& InKey, const AActor* InActor)
{
	FPCGMetadataDomain* Domain = PCGTagAttributesParser::GetMutableDomainOrThrow(InMetadataDomain);
	const AActor* Actor = PCGTagAttributesParser::GetActorOrThrow(InActor);
	if (Domain && Actor)
	{
		InParser.CreateAndSetTagAttributes(Domain, PCG::GetActorTags(Actor), InKey, Actor);
	}
}

void UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromStrings(FPCGTagAttributesParser& InParser, UPCGMetadata* InMetadata, int64& InKey, const TArray<FString>& InStrings)
{
	if (PCGTagAttributesParser::ValidateMetadataOrThrow(InMetadata))
	{
		InParser.CreateAndSetTagAttributes(InMetadata->GetDefaultMetadataDomain(), InStrings, InKey);
	}
}

void UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTags(FPCGTagAttributesParser& InParser, UPCGMetadata* InMetadata, int64& InKey, const AActor* InActor)
{
	const AActor* Actor = PCGTagAttributesParser::GetActorOrThrow(InActor);
	if (PCGTagAttributesParser::ValidateMetadataOrThrow(InMetadata) && Actor)
	{
		InParser.CreateAndSetTagAttributes(InMetadata->GetDefaultMetadataDomain(), PCG::GetActorTags(Actor), InKey, Actor);
	}
}

#undef LOCTEXT_NAMESPACE
