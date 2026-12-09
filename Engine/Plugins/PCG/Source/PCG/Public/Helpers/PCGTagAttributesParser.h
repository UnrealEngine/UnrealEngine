// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"
#include "Metadata/PCGMetadataCommon.h"
#include "Metadata/PCGMetadataDomain.h"

#include "Kismet/BlueprintFunctionLibrary.h"

#include "PCGTagAttributesParser.generated.h"

class AActor;

/**
 * Turns tags of the form `Tag:Value` into metadata attributes and values on a metadata domain.
 * Supported values: String/Numeric/Boolean. An unsupported value, or a bare `Tag`, is the equivalent of `Tag:True`.
 * Tag names are sanitized to be valid attribute names.
 *
 * The parser is stateful: attributes present on the domain when it is initialized are reserved and are never created nor
 * written from tags, and the attributes it creates are remembered so later calls (other actors, other entries) write into them.
 * Share one instance across all calls targeting the same domain.
 */
USTRUCT(BlueprintType)
struct FPCGTagAttributesParser
{
	GENERATED_BODY()

	/** Resets the parser and reserves the attributes currently on the domain. Called on the first creation if not done explicitly. */
	PCG_API void Initialize(const FPCGMetadataDomain* InMetadataDomain);

	bool IsInitialized() const { return bInitialized; }

	/** True if any attribute created by this parser had invalid characters replaced in its name. */
	bool HasSanitizedAnyName() const { return bAnySanitized; }

	/**
	 * Creates the attributes for the given tags that don't exist yet and remembers them for SetTagAttributes.
	 * @param InMetadataDomain Domain to create the attributes on
	 * @param InTags Range of FString or FName tags
	 * @param OptionalOriginActor Actor the tags come from, for more informative sanitization warnings
	 */
	template <typename Container>
	void CreateTagAttributes(FPCGMetadataDomain* InMetadataDomain, const Container& InTags, const AActor* OptionalOriginActor = nullptr)
	{
		if (!InMetadataDomain)
		{
			return;
		}

		if (!bInitialized)
		{
			Initialize(InMetadataDomain);
		}

		for (const auto& Tag : InTags)
		{
			CreateTagAttribute(InMetadataDomain, ToTagString(Tag), OptionalOriginActor);
		}
	}

	/**
	 * Writes the tag values on the given entry, for the tags whose attribute was created by this parser.
	 * @param InMetadataDomain Domain holding the attributes
	 * @param InTags Range of FString or FName tags
	 * @param InOutKey Entry to write to. Initialized on the first write if invalid.
	 */
	template <typename Container>
	void SetTagAttributes(FPCGMetadataDomain* InMetadataDomain, const Container& InTags, PCGMetadataEntryKey& InOutKey) const
	{
		if (!InMetadataDomain)
		{
			return;
		}

		for (const auto& Tag : InTags)
		{
			SetTagAttribute(InMetadataDomain, ToTagString(Tag), InOutKey);
		}
	}

	/** CreateTagAttributes followed by SetTagAttributes. */
	template <typename Container>
	void CreateAndSetTagAttributes(FPCGMetadataDomain* InMetadataDomain, const Container& InTags, PCGMetadataEntryKey& InOutKey, const AActor* OptionalOriginActor = nullptr)
	{
		CreateTagAttributes(InMetadataDomain, InTags, OptionalOriginActor);
		SetTagAttributes(InMetadataDomain, InTags, InOutKey);
	}
	
	// For deprecation purposes
	UE_DEPRECATED(6.0, "Only for deprecation")
	PCG_API void SetupFromDeprecation(const TMap<FName, FPCGMetadataAttributeBase*>& InTagToAttributeMap, const TSet<FName>& InSanitizedAttributeNames);
	
	UE_DEPRECATED(6.0, "Only for deprecation")
	PCG_API void ApplyToDeprecation(FPCGMetadataDomain* InMetadataDomain, TMap<FName, FPCGMetadataAttributeBase*>& OutTagToAttributeMap, TSet<FName>& OutSanitizedAttributeNames) const;

private:
	static const FString& ToTagString(const FString& InTag) { return InTag; }
	static FString ToTagString(FName InTag) { return InTag.ToString(); }

	PCG_API void CreateTagAttribute(FPCGMetadataDomain* InMetadataDomain, const FString& InTag, const AActor* OptionalOriginActor);
	PCG_API void SetTagAttribute(FPCGMetadataDomain* InMetadataDomain, const FString& InTag, PCGMetadataEntryKey& InOutKey) const;

	/** Attributes that existed on the domain at initialization. Never created nor written from tags. */
	TSet<FName> ReservedAttributeNames;

	/** Original tag name to sanitized attribute name, for the attributes created by this parser. */
	TMap<FName, FName> TagToAttributeName;

	/** Sanitized attribute names created by this parser. Several original names can map to the same sanitized name. */
	TSet<FName> SanitizedAttributeNames;

	bool bAnySanitized = false;
	bool bInitialized = false;
};

/** Blueprint access to FPCGTagAttributesParser: make a parser from a domain once, then create and set attributes for each entry. */
UCLASS()
class UPCGTagAttributesParserLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Creates a parser for the given domain. Attributes already on the domain are reserved and are never written from tags. */
	UFUNCTION(BlueprintCallable, Category = "PCG|Metadata|Tags")
	static PCG_API FPCGTagAttributesParser MakeTagAttributesParserOnDomain(FPCGMetadataDomainHandle InMetadataDomain);
	
	/** Creates a parser for the given metadata. Attributes already on the domain are reserved and are never written from tags. */
	UFUNCTION(BlueprintCallable, Category = "PCG|Metadata|Tags")
	static PCG_API FPCGTagAttributesParser MakeTagAttributesParser(UPCGMetadata* InMetadata);

	/** Creates the missing attributes for the input strings, then writes their values on the entry. */
	UFUNCTION(BlueprintCallable, Category = "PCG|Metadata|Tags", meta = (ScriptMethod))
	static PCG_API void CreateAndSetAttributesFromStringsOnDomain(UPARAM(ref) FPCGTagAttributesParser& InParser, FPCGMetadataDomainHandle InMetadataDomain, UPARAM(ref) int64& InKey, const TArray<FString>& InStrings);

	/** Creates the missing attributes for the actor tags, then writes their values on the entry. */
	UFUNCTION(BlueprintCallable, Category = "PCG|Metadata|Tags", meta = (ScriptMethod))
	static PCG_API void CreateAndSetAttributesFromActorTagsOnDomain(UPARAM(ref) FPCGTagAttributesParser& InParser, FPCGMetadataDomainHandle InMetadataDomain, UPARAM(ref) int64& InKey, const AActor* InActor);
	
	/** Creates the missing attributes for the input strings, then writes their values on the entry. */
	UFUNCTION(BlueprintCallable, Category = "PCG|Metadata|Tags", meta = (ScriptMethod))
	static PCG_API void CreateAndSetAttributesFromStrings(UPARAM(ref) FPCGTagAttributesParser& InParser, UPCGMetadata* InMetadata, UPARAM(ref) int64& InKey, const TArray<FString>& InStrings);

	/** Creates the missing attributes for the actor tags, then writes their values on the entry. */
	UFUNCTION(BlueprintCallable, Category = "PCG|Metadata|Tags", meta = (ScriptMethod))
	static PCG_API void CreateAndSetAttributesFromActorTags(UPARAM(ref) FPCGTagAttributesParser& InParser, UPCGMetadata* InMetadata, UPARAM(ref) int64& InKey, const AActor* InActor);
};
