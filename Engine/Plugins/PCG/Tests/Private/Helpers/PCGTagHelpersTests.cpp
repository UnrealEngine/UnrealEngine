// Copyright Epic Games, Inc. All Rights Reserved.

// =============================================================================
// PCG Tag Helpers Tests
//
// Tests for the tag parsing helpers in PCG::Private (Helpers/PCGTagHelpers.h),
// the stateful FPCGTagAttributesParser and its Blueprint library
// (Helpers/PCGTagAttributesParser.h), and the tag handling of
// FPCGActorMeshParsingContext which delegates to the parser.
//
// The parser reserves the attributes present on the domain when it is
// initialized and remembers the ones it creates, so the cases below pin down
// both halves: reserved attributes are never written, created attributes keep
// receiving values across actors and entries.
//
// Test summary:
//
// PCG::Private:
//  - Parse:                          Attribute/value split, numeric/boolean/string detection, invalid tags, sanitization, FName == FString.
//  - CreateAttributeFromTag:         UPCGMetadata and FPCGMetadataDomain overloads create the same typed attribute on the default domain.
//
// FPCGTagAttributesParser:
//  - Create:                         Typed attributes are created for FString and FName containers; the parser self-initializes.
//  - CreateSkips:                    Reserved names, duplicates, sanitized-name collisions, invalid tags and null domain are skipped.
//  - CreateSanitizeLog:              Exactly one LogPCG warning per sanitized attribute, with and without an origin actor.
//  - CreateSharedState:              A later call on the same parser skips creation but still writes into its own attributes.
//  - Set:                            Values are written for created tags only, keys are initialized on first write, valid keys are kept.
//  - CreateAndSet:                   End-to-end for FString and FName; attributes existing before initialization are never written.
//  - Initialize:                     Explicit initialization reserves what exists at that point and resets earlier state.
//
// UPCGTagAttributesParserLibrary:
//  - Make:                           Metadata or mutable handle gives an initialized parser; null metadata, const or empty handles throw and give an uninitialized one.
//  - Strings:                        CreateAndSet on metadata across two entries, on a non-default domain handle; invalid inputs throw and change nothing.
//  - ActorTags:                      CreateAndSet from actor tags on metadata and on a domain handle, shared parser across two actors; invalid inputs throw.
//
// FPCGActorMeshParsingContext:
//  - CreateTagAttributes:            Reserved attribute skip, ActorTags override, shared parser across actors, null parser no-op, deprecated containers path.
//  - ParseActorComponents:           A non-mesh primitive produces one point whose metadata entry receives the tag values, with the parser or the deprecated containers.
// =============================================================================

#include "PCGTestsCommon.h"

#include "PCGParamData.h"
#include "Data/PCGBasePointData.h"
#include "Data/Registry/PCGDataFunctionRegistryHelpers.h"
#include "Data/Registry/PCGGetDataFunctionRegistry.h"
#include "Elements/PCGActorSelector.h"
#include "Helpers/PCGTagAttributesParser.h"
#include "Helpers/PCGTagHelpers.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataAttributeTpl.h"
#include "Metadata/PCGMetadataDomain.h"

#include "Tag.h"
#include "VerseTagMarkupComponent.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"
#include "Components/BoxComponent.h"
#include "GameFramework/Actor.h"
#include "UObject/Class.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

#include <catch2/catch_test_macros.hpp>

#include "TestHarness.h"

namespace PCGTagHelpersTests
{
	TArray<FString> GetPCGWarnings(const PCGTests::FPCGTestsLogOutputDevice& InCapture)
	{
		return InCapture.GetMessages(ELogVerbosity::Warning, LogPCG.GetCategoryName());
	}

	template <typename T>
	T GetValue(const FPCGMetadataDomain* InDomain, FName InAttributeName, PCGMetadataEntryKey InKey)
	{
		const FPCGMetadataAttribute<T>* Attribute = InDomain->GetConstTypedAttribute<T>(InAttributeName);
		REQUIRE(Attribute != nullptr);
		return Attribute ? Attribute->GetValueFromItemKey(InKey) : T{};
	}

	template <typename T>
	bool HasTypedAttribute(const FPCGMetadataDomain* InDomain, FName InAttributeName)
	{
		return InDomain->GetConstTypedAttribute<T>(InAttributeName) != nullptr;
	}

	TArray<FName> ToNames(const TArray<FString>& InStrings)
	{
		TArray<FName> Names;
		Names.Reserve(InStrings.Num());
		for (const FString& String : InStrings)
		{
			Names.Emplace(*String);
		}

		return Names;
	}

	FString SanitizedWarningWithActor(const AActor* InActor, const TCHAR* InOriginal, const TCHAR* InSanitized)
	{
		return FString::Printf(TEXT("Sanitized tag string on actor '%s' to remove invalid characters: '%s' -> '%s'"), *InActor->GetName(), InOriginal, InSanitized);
	}

	FString SanitizedWarning(const TCHAR* InOriginal, const TCHAR* InSanitized)
	{
		return FString::Printf(TEXT("Sanitized tag string to remove invalid characters: '%s' -> '%s'"), InOriginal, InSanitized);
	}

	/** The domain handle getters are private Blueprint-only functions on UPCGMetadata, so go through the same reflection path a Blueprint would. */
	FPCGMetadataDomainHandle GetDomainHandle(UPCGMetadata* InMetadata, const FPCGMetadataDomainID& InDomainID, bool bConst)
	{
		UFunction* Function = UPCGMetadata::StaticClass()->FindFunctionByName(bConst ? TEXT("BP_GetConstMetadataDomain") : TEXT("BP_GetMetadataDomain"));
		REQUIRE(Function != nullptr);

		const FStructProperty* DomainIDProperty = CastField<FStructProperty>(Function->FindPropertyByName(TEXT("InMetadataDomainID")));
		const FStructProperty* ReturnProperty = CastField<FStructProperty>(Function->GetReturnProperty());
		REQUIRE(DomainIDProperty != nullptr);
		REQUIRE(ReturnProperty != nullptr);

		TArray<uint8> Parms;
		Parms.SetNumZeroed(Function->ParmsSize);
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			It->InitializeValue_InContainer(Parms.GetData());
		}

		*DomainIDProperty->ContainerPtrToValuePtr<FPCGMetadataDomainID>(Parms.GetData()) = InDomainID;
		InMetadata->ProcessEvent(Function, Parms.GetData());
		const FPCGMetadataDomainHandle Handle = *ReturnProperty->ContainerPtrToValuePtr<FPCGMetadataDomainHandle>(Parms.GetData());

		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			It->DestroyValue_InContainer(Parms.GetData());
		}

		return Handle;
	}

	FPCGMetadataDomainHandle GetDefaultDomainHandle(UPCGMetadata* InMetadata)
	{
		return GetDomainHandle(InMetadata, PCGMetadataDomainID::Default, /*bConst=*/false);
	}

	AActor* CreateActorWithTags(const TArray<FName>& InTags)
	{
		AActor* Actor = NewObject<AActor>();
		Actor->Tags = InTags;
		return Actor;
	}

	/** Adds a shape primitive so FPCGActorMeshParsingContext::ParseActorComponents emits one point for the actor without needing a mesh asset. */
	void AddBoxComponent(AActor* InActor)
	{
		UBoxComponent* Box = NewObject<UBoxComponent>(InActor);
		InActor->AddOwnedComponent(Box);
	}

	bool HasLoggedError(const PCGTests::FPCGTestsLogOutputDevice& InCapture)
	{
		return InCapture.NbMessageReceived.Contains(ELogVerbosity::Error) && InCapture.NbMessageReceived[ELogVerbosity::Error] > 0;
	}
}

using namespace PCGTagHelpersTests;

TEST_CASE("PCG::TagHelpers::Parse", "[PCG][TagHelpers]")
{
	using PCG::Private::FParseTagResult;

	SECTION("Plain tag has no value")
	{
		const FParseTagResult Result(FString(TEXT("Plain")));
		REQUIRE(Result.IsValid());
		CHECK(Result.Attribute.Equals(TEXT("Plain")));
		CHECK_FALSE(Result.HasValue());
		CHECK_FALSE(Result.HasNumericValue());
		CHECK_FALSE(Result.HasBooleanValue());
		CHECK_FALSE(Result.HasBeenSanitized());
		CHECK(Result.GetOriginalAttribute().Equals(TEXT("Plain")));
	}

	SECTION("Numeric value")
	{
		const FParseTagResult Result(FString(TEXT("Health:100")));
		REQUIRE(Result.IsValid());
		CHECK(Result.Attribute.Equals(TEXT("Health")));
		REQUIRE(Result.HasValue());
		CHECK(Result.Value.GetValue().Equals(TEXT("100")));
		REQUIRE(Result.HasNumericValue());
		CHECK(Result.NumericValue.GetValue() == 100.0);
		CHECK_FALSE(Result.HasBooleanValue());
	}

	SECTION("Negative decimal value")
	{
		const FParseTagResult Result(FString(TEXT("Offset:-2.5")));
		REQUIRE(Result.HasNumericValue());
		CHECK(Result.NumericValue.GetValue() == -2.5);
	}

	SECTION("Boolean value is case insensitive")
	{
		const FParseTagResult TrueResult(FString(TEXT("Flag:true")));
		REQUIRE(TrueResult.HasBooleanValue());
		CHECK(TrueResult.BooleanValue.GetValue());
		CHECK_FALSE(TrueResult.HasNumericValue());

		const FParseTagResult FalseResult(FString(TEXT("Flag:FALSE")));
		REQUIRE(FalseResult.HasBooleanValue());
		CHECK_FALSE(FalseResult.BooleanValue.GetValue());
	}

	SECTION("String value keeps everything after the first separator")
	{
		const FParseTagResult Result(FString(TEXT("Path:A:B")));
		CHECK(Result.Attribute.Equals(TEXT("Path")));
		REQUIRE(Result.HasValue());
		CHECK(Result.Value.GetValue().Equals(TEXT("A:B")));
		CHECK_FALSE(Result.HasNumericValue());
		CHECK_FALSE(Result.HasBooleanValue());
	}

	SECTION("Missing attribute is invalid")
	{
		CHECK_FALSE(FParseTagResult(FString(TEXT(":5"))).IsValid());
		CHECK_FALSE(FParseTagResult(FString()).IsValid());
	}

	SECTION("Invalid characters are sanitized and the original is kept")
	{
		const FParseTagResult Result(FString(TEXT("My.Tag:5")));
		REQUIRE(Result.IsValid());
		CHECK(Result.HasBeenSanitized());
		CHECK(Result.Attribute.Equals(TEXT("My_Tag")));
		CHECK(Result.GetOriginalAttribute().Equals(TEXT("My.Tag")));
		REQUIRE(Result.HasNumericValue());
		CHECK(Result.NumericValue.GetValue() == 5.0);
	}

	SECTION("Allowed special characters are not sanitized")
	{
		const FParseTagResult Result(FString(TEXT("My Tag-Name/Path_1:5")));
		CHECK_FALSE(Result.HasBeenSanitized());
		CHECK(Result.Attribute.Equals(TEXT("My Tag-Name/Path_1")));
	}

	SECTION("FName and FString constructors agree")
	{
		const FParseTagResult FromString(FString(TEXT("My.Tag:42")));
		const FParseTagResult FromName(FName(TEXT("My.Tag:42")));
		CHECK(FromString.Attribute.Equals(FromName.Attribute));
		CHECK(FromString.GetOriginalAttribute().Equals(FromName.GetOriginalAttribute()));
		CHECK(FromString.Value == FromName.Value);
		CHECK(FromString.NumericValue == FromName.NumericValue);
		CHECK(FromString.BooleanValue == FromName.BooleanValue);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::CreateAttributeFromTag", "[PCG][TagHelpers]")
{
	UPCGMetadata* Metadata = CreateData<UPCGParamData>()->MutableMetadata();
	FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
	REQUIRE(Domain != nullptr);

	SECTION("UPCGMetadata and domain overloads agree")
	{
		PCG::Private::FParseTagResult MetadataResult;
		PCG::Private::FParseTagResult DomainResult;
		REQUIRE(PCG::Private::CreateAttributeFromTag(FString(TEXT("My.Health:100")), Metadata, &MetadataResult));
		REQUIRE(PCG::Private::CreateAttributeFromTag(FString(TEXT("My.Health:100")), Domain, &DomainResult));

		CHECK(MetadataResult.Attribute.Equals(DomainResult.Attribute));
		CHECK(MetadataResult.GetOriginalAttribute().Equals(DomainResult.GetOriginalAttribute()));
		CHECK(HasTypedAttribute<double>(Metadata->GetDefaultMetadataDomain(), TEXT("My_Health")));
		CHECK(HasTypedAttribute<double>(Domain, TEXT("My_Health")));
	}

	SECTION("Attribute type follows the parsed value")
	{
		REQUIRE(PCG::Private::CreateAttributeFromTag(PCG::Private::FParseTagResult(FString(TEXT("Name:Bob"))), Domain));
		REQUIRE(PCG::Private::CreateAttributeFromTag(FString(TEXT("Flag:false")), Domain));
		REQUIRE(PCG::Private::CreateAttributeFromTag(FString(TEXT("Plain")), Domain));
		REQUIRE(PCG::Private::CreateAttributeFromTag(FString(TEXT("Health:1")), Domain));

		CHECK(HasTypedAttribute<FString>(Domain, TEXT("Name")));
		CHECK(HasTypedAttribute<bool>(Domain, TEXT("Flag")));
		CHECK(HasTypedAttribute<bool>(Domain, TEXT("Plain")));
		CHECK(HasTypedAttribute<double>(Domain, TEXT("Health")));
	}

	SECTION("Invalid tag is rejected")
	{
		CHECK_FALSE(PCG::Private::CreateAttributeFromTag(FString(TEXT(":5")), Domain));
		CHECK(Domain->GetAttributeCount() == 0);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Parser::Create", "[PCG][TagHelpers][Parser]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	const TArray<FString> Tags = { TEXT("Health:100"), TEXT("Flag:true"), TEXT("Name:Bob"), TEXT("Plain"), TEXT("My.Tag:5") };

	auto Verify = [](const FPCGMetadataDomain* InDomain, const FPCGTagAttributesParser& InParser)
	{
		CHECK(InParser.IsInitialized());
		CHECK(InParser.HasSanitizedAnyName());
		CHECK(InDomain->GetAttributeCount() == 5);
		CHECK(HasTypedAttribute<double>(InDomain, TEXT("Health")));
		CHECK(HasTypedAttribute<bool>(InDomain, TEXT("Flag")));
		CHECK(HasTypedAttribute<FString>(InDomain, TEXT("Name")));
		CHECK(HasTypedAttribute<bool>(InDomain, TEXT("Plain")));
		CHECK(HasTypedAttribute<double>(InDomain, TEXT("My_Tag")));
		CHECK_FALSE(InDomain->GetConstAttribute(TEXT("My.Tag")));
	};

	FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
	FPCGTagAttributesParser Parser;
	CHECK_FALSE(Parser.IsInitialized());

	SECTION("FString container")
	{
		Parser.CreateTagAttributes(Domain, Tags);
		Verify(Domain, Parser);
	}

	SECTION("FName container")
	{
		Parser.CreateTagAttributes(Domain, ToNames(Tags));
		Verify(Domain, Parser);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Parser::CreateSkips", "[PCG][TagHelpers][Parser]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
	FPCGTagAttributesParser Parser;

	SECTION("Pre-existing attribute names are reserved and keep their type")
	{
		REQUIRE(Domain->CreateAttribute<FSoftObjectPath>(TEXT("Mesh"), FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false) != nullptr);

		Parser.CreateTagAttributes(Domain, TArray<FString>{ TEXT("Mesh:5"), TEXT("Health:1") });

		CHECK(HasTypedAttribute<FSoftObjectPath>(Domain, TEXT("Mesh")));
		CHECK(HasTypedAttribute<double>(Domain, TEXT("Health")));
		CHECK(Domain->GetAttributeCount() == 2);
	}

	SECTION("Duplicate tags create one attribute and the first type wins")
	{
		Parser.CreateTagAttributes(Domain, TArray<FString>{ TEXT("Health:1"), TEXT("Health:Bob"), TEXT("Health") });

		CHECK(HasTypedAttribute<double>(Domain, TEXT("Health")));
		CHECK(Domain->GetAttributeCount() == 1);
	}

	SECTION("Tags sharing a sanitized name create one attribute")
	{
		Parser.CreateTagAttributes(Domain, TArray<FString>{ TEXT("My.Tag:1"), TEXT("My_Tag:2"), TEXT("My#Tag:3") });

		CHECK(HasTypedAttribute<double>(Domain, TEXT("My_Tag")));
		CHECK(Domain->GetAttributeCount() == 1);
	}

	SECTION("Invalid tags are ignored")
	{
		Parser.CreateTagAttributes(Domain, TArray<FString>{ TEXT(":5"), TEXT("") });

		CHECK(Domain->GetAttributeCount() == 0);
	}

	SECTION("Null domain is a no-op")
	{
		Parser.CreateTagAttributes(static_cast<FPCGMetadataDomain*>(nullptr), TArray<FString>{ TEXT("Health:1") });

		CHECK_FALSE(Parser.IsInitialized());
		CHECK(Domain->GetAttributeCount() == 0);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Parser::CreateSanitizeLog", "[PCG][TagHelpers][Parser]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
	FPCGTagAttributesParser Parser;
	// The second sanitized tag is deduplicated, so it must not log a second time.
	const TArray<FString> Tags = { TEXT("My.Tag:1"), TEXT("Clean:2"), TEXT("My.Tag:3") };

	SECTION("With origin actor")
	{
		AActor* Actor = NewObject<AActor>();

		Parser.CreateTagAttributes(Domain, Tags, Actor);

		const TArray<FString> Warnings = GetPCGWarnings(LogCapture);
		REQUIRE(Warnings.Num() == 1);
		CHECK(Warnings[0].Equals(SanitizedWarningWithActor(Actor, TEXT("My.Tag"), TEXT("My_Tag"))));
		CHECK(Parser.HasSanitizedAnyName());
	}

	SECTION("Without origin actor")
	{
		Parser.CreateTagAttributes(Domain, Tags);

		const TArray<FString> Warnings = GetPCGWarnings(LogCapture);
		REQUIRE(Warnings.Num() == 1);
		CHECK(Warnings[0].Equals(SanitizedWarning(TEXT("My.Tag"), TEXT("My_Tag"))));
		CHECK(Parser.HasSanitizedAnyName());
	}

	SECTION("Clean tags do not log")
	{
		Parser.CreateTagAttributes(Domain, TArray<FString>{ TEXT("Clean:2"), TEXT("Other") });

		CHECK(GetPCGWarnings(LogCapture).IsEmpty());
		CHECK_FALSE(Parser.HasSanitizedAnyName());
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Parser::CreateSharedState", "[PCG][TagHelpers][Parser]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
	FPCGTagAttributesParser Parser;

	Parser.CreateTagAttributes(Domain, TArray<FString>{ TEXT("My.Tag:1"), TEXT("Health:1") });
	REQUIRE(Domain->GetAttributeCount() == 2);
	REQUIRE(GetPCGWarnings(LogCapture).Num() == 1);

	// Second batch: the sanitized name already exists, so neither spelling creates anything, only the new tag does.
	const TArray<FString> SecondTags = { TEXT("My_Tag:2"), TEXT("My.Tag:3"), TEXT("Health:Bob"), TEXT("Other:4") };

	Parser.CreateTagAttributes(Domain, SecondTags);

	CHECK(Domain->GetAttributeCount() == 3);
	CHECK(HasTypedAttribute<double>(Domain, TEXT("Health")));
	CHECK(HasTypedAttribute<double>(Domain, TEXT("Other")));
	CHECK(GetPCGWarnings(LogCapture).Num() == 1);

	// The set pass writes into the attributes created by either batch. The clean spelling was never mapped, so only the original one writes.
	PCGMetadataEntryKey Key = PCGInvalidEntryKey;
	Parser.SetTagAttributes(Domain, SecondTags, Key);

	REQUIRE(Key != PCGInvalidEntryKey);
	CHECK(GetValue<double>(Domain, TEXT("My_Tag"), Key) == 3.0);
	CHECK(GetValue<double>(Domain, TEXT("Other"), Key) == 4.0);
	CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 0.0);
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Parser::Set", "[PCG][TagHelpers][Parser]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
	const TArray<FString> Tags = { TEXT("Health:100"), TEXT("Flag:false"), TEXT("Name:Bob"), TEXT("Plain"), TEXT("My.Tag:5") };

	FPCGTagAttributesParser Parser;
	Parser.CreateTagAttributes(Domain, Tags);
	REQUIRE(Domain->GetAttributeCount() == 5);

	SECTION("Values are written and an invalid key is initialized")
	{
		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		Parser.SetTagAttributes(Domain, Tags, Key);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 100.0);
		CHECK_FALSE(GetValue<bool>(Domain, TEXT("Flag"), Key));
		CHECK(GetValue<FString>(Domain, TEXT("Name"), Key).Equals(TEXT("Bob")));
		CHECK(GetValue<bool>(Domain, TEXT("Plain"), Key));
		CHECK(GetValue<double>(Domain, TEXT("My_Tag"), Key) == 5.0);
	}

	SECTION("A valid key is reused")
	{
		PCGMetadataEntryKey Key = Domain->AddEntry();
		const PCGMetadataEntryKey OriginalKey = Key;
		Parser.SetTagAttributes(Domain, Tags, Key);

		CHECK(Key == OriginalKey);
		CHECK(Domain->GetLocalItemCount() == 1);
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 100.0);
	}

	SECTION("Only tags created by the parser are written")
	{
		FPCGTagAttributesParser HealthOnlyParser;
		FPCGMetadataDomain* OtherDomain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
		HealthOnlyParser.CreateTagAttributes(OtherDomain, TArray<FString>{ TEXT("Health:1") });
		REQUIRE(PCG::Private::CreateAttributeFromTag(FString(TEXT("Name:Default")), OtherDomain));

		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		HealthOnlyParser.SetTagAttributes(OtherDomain, Tags, Key);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(GetValue<double>(OtherDomain, TEXT("Health"), Key) == 100.0);
		CHECK(GetValue<FString>(OtherDomain, TEXT("Name"), Key).IsEmpty());
		CHECK_FALSE(OtherDomain->GetConstAttribute(TEXT("Plain")));
	}

	SECTION("No created tag leaves the key untouched")
	{
		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		Parser.SetTagAttributes(Domain, TArray<FString>{ TEXT("Unknown:1"), TEXT(":2") }, Key);

		CHECK(Key == PCGInvalidEntryKey);
		CHECK(Domain->GetLocalItemCount() == 0);
	}

	SECTION("A value that does not match the attribute type is ignored")
	{
		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		Parser.SetTagAttributes(Domain, TArray<FString>{ TEXT("Health:Bob") }, Key);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(HasTypedAttribute<double>(Domain, TEXT("Health")));
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 0.0);
	}

	SECTION("FName container writes the same values")
	{
		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		Parser.SetTagAttributes(Domain, ToNames(Tags), Key);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 100.0);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), Key).Equals(TEXT("Bob")));
		CHECK(GetValue<double>(Domain, TEXT("My_Tag"), Key) == 5.0);
	}

	SECTION("Null domain leaves the key untouched")
	{
		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		Parser.SetTagAttributes(static_cast<FPCGMetadataDomain*>(nullptr), Tags, Key);

		CHECK(Key == PCGInvalidEntryKey);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Parser::CreateAndSet", "[PCG][TagHelpers][Parser]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	const TArray<FString> Tags = { TEXT("Health:100"), TEXT("Name:Bob"), TEXT("Plain"), TEXT("My.Tag:5") };

	auto Run = [this](const auto& InContainer)
	{
		FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
		FPCGTagAttributesParser Parser;
		PCGMetadataEntryKey Key = PCGInvalidEntryKey;

		Parser.CreateAndSetTagAttributes(Domain, InContainer, Key);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(Domain->GetAttributeCount() == 4);
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 100.0);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), Key).Equals(TEXT("Bob")));
		CHECK(GetValue<bool>(Domain, TEXT("Plain"), Key));
		CHECK(GetValue<double>(Domain, TEXT("My_Tag"), Key) == 5.0);
	};

	SECTION("FString container")
	{
		Run(Tags);
	}

	SECTION("FName container")
	{
		Run(ToNames(Tags));
	}

	SECTION("Attributes created by the parser are written on later calls")
	{
		FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
		FPCGTagAttributesParser Parser;
		PCGMetadataEntryKey FirstKey = PCGInvalidEntryKey;
		PCGMetadataEntryKey SecondKey = PCGInvalidEntryKey;

		Parser.CreateAndSetTagAttributes(Domain, Tags, FirstKey);
		Parser.CreateAndSetTagAttributes(Domain, TArray<FString>{ TEXT("Health:7"), TEXT("My.Tag:9"), TEXT("Extra:1") }, SecondKey);

		REQUIRE(FirstKey != PCGInvalidEntryKey);
		REQUIRE(SecondKey != PCGInvalidEntryKey);
		CHECK(SecondKey != FirstKey);
		CHECK(Domain->GetAttributeCount() == 5);
		CHECK(GetValue<double>(Domain, TEXT("Health"), SecondKey) == 7.0);
		CHECK(GetValue<double>(Domain, TEXT("My_Tag"), SecondKey) == 9.0);
		CHECK(GetValue<double>(Domain, TEXT("Extra"), SecondKey) == 1.0);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), SecondKey).IsEmpty());
		CHECK(GetValue<double>(Domain, TEXT("Health"), FirstKey) == 100.0);
	}

	SECTION("Attributes existing before initialization are never written, whatever their type")
	{
		FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
		FPCGMetadataAttribute<FString>* NameAttribute = Domain->CreateAttribute<FString>(TEXT("Name"), TEXT("Default"), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
		FPCGMetadataAttribute<FSoftObjectPath>* MeshAttribute = Domain->CreateAttribute<FSoftObjectPath>(TEXT("Mesh"), FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
		REQUIRE(NameAttribute != nullptr);
		REQUIRE(MeshAttribute != nullptr);

		FPCGTagAttributesParser Parser;
		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		Parser.CreateAndSetTagAttributes(Domain, TArray<FString>{ TEXT("Name:Bob"), TEXT("Mesh:5"), TEXT("Health:1") }, Key);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(Domain->GetAttributeCount() == 3);
		CHECK(NameAttribute->GetValueFromItemKey(Key).Equals(TEXT("Default")));
		CHECK(HasTypedAttribute<FSoftObjectPath>(Domain, TEXT("Mesh")));
		CHECK(MeshAttribute->GetValueFromItemKey(Key) == FSoftObjectPath());
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 1.0);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Parser::Initialize", "[PCG][TagHelpers][Parser]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	FPCGMetadataDomain* Domain = CreateData<UPCGParamData>()->MutableMetadata()->GetDefaultMetadataDomain();
	FPCGTagAttributesParser Parser;

	SECTION("Explicit initialization reserves what exists at that point")
	{
		Parser.Initialize(Domain);
		REQUIRE(Parser.IsInitialized());

		REQUIRE(PCG::Private::CreateAttributeFromTag(FString(TEXT("Late:1")), Domain));

		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		Parser.CreateAndSetTagAttributes(Domain, TArray<FString>{ TEXT("Late:5"), TEXT("Health:2") }, Key);

		// "Late" was created after initialization, so it is not reserved and the parser takes ownership of it.
		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(GetValue<double>(Domain, TEXT("Late"), Key) == 5.0);
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 2.0);
	}

	SECTION("Re-initialization reserves the parser's own attributes and forgets them")
	{
		PCGMetadataEntryKey FirstKey = PCGInvalidEntryKey;
		Parser.CreateAndSetTagAttributes(Domain, TArray<FString>{ TEXT("My.Tag:1") }, FirstKey);
		REQUIRE(Parser.HasSanitizedAnyName());

		Parser.Initialize(Domain);
		CHECK_FALSE(Parser.HasSanitizedAnyName());

		PCGMetadataEntryKey SecondKey = PCGInvalidEntryKey;
		Parser.CreateAndSetTagAttributes(Domain, TArray<FString>{ TEXT("My.Tag:5") }, SecondKey);

		CHECK(SecondKey == PCGInvalidEntryKey);
		CHECK(Domain->GetAttributeCount() == 1);
		CHECK(GetValue<double>(Domain, TEXT("My_Tag"), FirstKey) == 1.0);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Library::Make", "[PCG][TagHelpers][ParserLibrary]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	UPCGMetadata* Metadata = CreateData<UPCGParamData>()->MutableMetadata();
	FPCGMetadataDomain* Domain = Metadata->GetDefaultMetadataDomain();

	SECTION("Mutable handle gives an initialized parser that reserves existing attributes")
	{
		REQUIRE(Domain->CreateAttribute<FString>(TEXT("Name"), TEXT("Default"), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false) != nullptr);

		FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParserOnDomain(GetDefaultDomainHandle(Metadata));
		REQUIRE(Parser.IsInitialized());

		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		Parser.CreateAndSetTagAttributes(Domain, TArray<FString>{ TEXT("Name:Bob"), TEXT("Health:1") }, Key);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), Key).Equals(TEXT("Default")));
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 1.0);
	}

	SECTION("Metadata gives an initialized parser that reserves the default domain attributes")
	{
		REQUIRE(Domain->CreateAttribute<FString>(TEXT("Name"), TEXT("Default"), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false) != nullptr);

		FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParser(Metadata);
		REQUIRE(Parser.IsInitialized());

		PCGMetadataEntryKey Key = PCGInvalidEntryKey;
		Parser.CreateAndSetTagAttributes(Domain, TArray<FString>{ TEXT("Name:Bob"), TEXT("Health:1") }, Key);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), Key).Equals(TEXT("Default")));
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 1.0);
	}

	SECTION("Const handle throws and gives an uninitialized parser")
	{
		const FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParserOnDomain(GetDomainHandle(Metadata, PCGMetadataDomainID::Default, /*bConst=*/true));

		CHECK(HasLoggedError(LogCapture));
		CHECK_FALSE(Parser.IsInitialized());
	}

	SECTION("Empty handle throws and gives an uninitialized parser")
	{
		const FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParserOnDomain(FPCGMetadataDomainHandle());

		CHECK(HasLoggedError(LogCapture));
		CHECK_FALSE(Parser.IsInitialized());
	}

	SECTION("Null metadata throws and gives an uninitialized parser")
	{
		const FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParser(nullptr);

		CHECK(HasLoggedError(LogCapture));
		CHECK_FALSE(Parser.IsInitialized());
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Library::Strings", "[PCG][TagHelpers][ParserLibrary]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	const TArray<FString> Strings = { TEXT("Health:100"), TEXT("Name:Bob"), TEXT("Plain") };

	SECTION("Create and set on metadata, repeated on a second entry")
	{
		UPCGMetadata* Metadata = CreateData<UPCGParamData>()->MutableMetadata();
		const FPCGMetadataDomain* Domain = Metadata->GetDefaultMetadataDomain();
		FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParser(Metadata);

		int64 FirstKey = PCGInvalidEntryKey;
		int64 SecondKey = PCGInvalidEntryKey;
		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromStrings(Parser, Metadata, FirstKey, Strings);
		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromStrings(Parser, Metadata, SecondKey, TArray<FString>{ TEXT("Health:7"), TEXT("Extra:1") });

		REQUIRE(FirstKey != PCGInvalidEntryKey);
		REQUIRE(SecondKey != PCGInvalidEntryKey);
		CHECK(SecondKey != FirstKey);
		CHECK(Domain->GetAttributeCount() == 4);
		CHECK(GetValue<double>(Domain, TEXT("Health"), FirstKey) == 100.0);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), FirstKey).Equals(TEXT("Bob")));
		CHECK(GetValue<bool>(Domain, TEXT("Plain"), FirstKey));
		CHECK(GetValue<double>(Domain, TEXT("Health"), SecondKey) == 7.0);
		CHECK(GetValue<double>(Domain, TEXT("Extra"), SecondKey) == 1.0);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), SecondKey).IsEmpty());
	}

	SECTION("A domain handle only touches that domain")
	{
		UPCGMetadata* Metadata = CreatePointData()->MutableMetadata();
		const FPCGMetadataDomain* DataDomain = Metadata->GetMetadataDomain(PCGMetadataDomainID::Data);
		REQUIRE(DataDomain != nullptr);
		const FPCGMetadataDomainHandle Handle = GetDomainHandle(Metadata, PCGMetadataDomainID::Data, /*bConst=*/false);
		FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParserOnDomain(Handle);

		int64 Key = PCGInvalidEntryKey;
		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromStringsOnDomain(Parser, Handle, Key, Strings);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(GetValue<double>(DataDomain, TEXT("Health"), Key) == 100.0);
		CHECK(GetValue<FString>(DataDomain, TEXT("Name"), Key).Equals(TEXT("Bob")));
		CHECK(GetValue<bool>(DataDomain, TEXT("Plain"), Key));
		CHECK(Metadata->GetDefaultMetadataDomain()->GetAttributeCount() == 0);
	}

	SECTION("Const and empty handles throw and change nothing")
	{
		UPCGMetadata* Metadata = CreateData<UPCGParamData>()->MutableMetadata();
		FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParser(Metadata);
		int64 Key = PCGInvalidEntryKey;

		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromStringsOnDomain(Parser, GetDomainHandle(Metadata, PCGMetadataDomainID::Default, /*bConst=*/true), Key, Strings);
		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromStringsOnDomain(Parser, FPCGMetadataDomainHandle(), Key, Strings);

		CHECK(HasLoggedError(LogCapture));
		CHECK(Key == PCGInvalidEntryKey);
		CHECK(Metadata->GetDefaultMetadataDomain()->GetAttributeCount() == 0);
	}

	SECTION("Null metadata throws and changes nothing")
	{
		UPCGMetadata* Metadata = CreateData<UPCGParamData>()->MutableMetadata();
		FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParser(Metadata);
		int64 Key = PCGInvalidEntryKey;

		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromStrings(Parser, nullptr, Key, Strings);

		CHECK(HasLoggedError(LogCapture));
		CHECK(Key == PCGInvalidEntryKey);
		CHECK(Metadata->GetDefaultMetadataDomain()->GetAttributeCount() == 0);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::Library::ActorTags", "[PCG][TagHelpers][ParserLibrary]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	AActor* Actor = CreateActorWithTags({ TEXT("Health:100"), TEXT("Name:Bob"), TEXT("My.Tag") });

	UPCGMetadata* Metadata = CreateData<UPCGParamData>()->MutableMetadata();
	const FPCGMetadataDomain* Domain = Metadata->GetDefaultMetadataDomain();
	FPCGTagAttributesParser Parser = UPCGTagAttributesParserLibrary::MakeTagAttributesParser(Metadata);

	SECTION("Create and set from actor tags names the actor in the warning")
	{
		int64 Key = PCGInvalidEntryKey;

		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTags(Parser, Metadata, Key, Actor);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 100.0);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), Key).Equals(TEXT("Bob")));
		CHECK(GetValue<bool>(Domain, TEXT("My_Tag"), Key));

		const TArray<FString> Warnings = GetPCGWarnings(LogCapture);
		REQUIRE(Warnings.Num() == 1);
		CHECK(Warnings[0].Equals(SanitizedWarningWithActor(Actor, TEXT("My.Tag"), TEXT("My_Tag"))));
		CHECK(Parser.HasSanitizedAnyName());
	}

	SECTION("A shared parser writes the second actor's values into the first actor's attributes")
	{
		AActor* SecondActor = CreateActorWithTags({ TEXT("Health:7"), TEXT("Other") });

		int64 FirstKey = PCGInvalidEntryKey;
		int64 SecondKey = PCGInvalidEntryKey;
		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTags(Parser, Metadata, FirstKey, Actor);
		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTags(Parser, Metadata, SecondKey, SecondActor);

		REQUIRE(FirstKey != PCGInvalidEntryKey);
		REQUIRE(SecondKey != PCGInvalidEntryKey);
		CHECK(SecondKey != FirstKey);
		CHECK(Domain->GetAttributeCount() == 4);
		CHECK(GetValue<double>(Domain, TEXT("Health"), FirstKey) == 100.0);
		CHECK(GetValue<double>(Domain, TEXT("Health"), SecondKey) == 7.0);
		CHECK(GetValue<bool>(Domain, TEXT("Other"), SecondKey));
		CHECK_FALSE(GetValue<bool>(Domain, TEXT("Other"), FirstKey));
		CHECK(GetValue<FString>(Domain, TEXT("Name"), SecondKey).IsEmpty());
	}

	SECTION("A domain handle only touches that domain")
	{
		UPCGMetadata* PointMetadata = CreatePointData()->MutableMetadata();
		const FPCGMetadataDomain* DataDomain = PointMetadata->GetMetadataDomain(PCGMetadataDomainID::Data);
		REQUIRE(DataDomain != nullptr);
		const FPCGMetadataDomainHandle Handle = GetDomainHandle(PointMetadata, PCGMetadataDomainID::Data, /*bConst=*/false);
		FPCGTagAttributesParser DomainParser = UPCGTagAttributesParserLibrary::MakeTagAttributesParserOnDomain(Handle);

		int64 Key = PCGInvalidEntryKey;
		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTagsOnDomain(DomainParser, Handle, Key, Actor);

		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(GetValue<double>(DataDomain, TEXT("Health"), Key) == 100.0);
		CHECK(GetValue<FString>(DataDomain, TEXT("Name"), Key).Equals(TEXT("Bob")));
		CHECK(GetValue<bool>(DataDomain, TEXT("My_Tag"), Key));
		CHECK(PointMetadata->GetDefaultMetadataDomain()->GetAttributeCount() == 0);
	}

	SECTION("Null actor throws and changes nothing")
	{
		int64 Key = PCGInvalidEntryKey;

		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTags(Parser, Metadata, Key, nullptr);
		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTagsOnDomain(Parser, GetDefaultDomainHandle(Metadata), Key, nullptr);

		CHECK(HasLoggedError(LogCapture));
		CHECK(Key == PCGInvalidEntryKey);
		CHECK(Domain->GetAttributeCount() == 0);
	}

	SECTION("Null metadata and empty handle throw and change nothing")
	{
		int64 Key = PCGInvalidEntryKey;

		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTags(Parser, nullptr, Key, Actor);
		UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTagsOnDomain(Parser, FPCGMetadataDomainHandle(), Key, Actor);

		CHECK(HasLoggedError(LogCapture));
		CHECK(Key == PCGInvalidEntryKey);
		CHECK(Domain->GetAttributeCount() == 0);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::ActorMeshParsingContext::CreateTagAttributes", "[PCG][TagHelpers][ActorMeshParsingContext]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	AActor* Actor = CreateActorWithTags({ TEXT("Health:100"), TEXT("Mesh:5"), TEXT("My.Tag:Bob") });

	UPCGBasePointData* PointData = CreatePointData();
	UPCGMetadata* Metadata = PointData->MutableMetadata();
	const FPCGMetadataDomain* Domain = Metadata->GetDefaultMetadataDomain();
	FPCGMetadataAttribute<FSoftObjectPath>* MeshAttribute = Metadata->CreateAttribute<FSoftObjectPath>(TEXT("Mesh"), FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/true);
	REQUIRE(MeshAttribute != nullptr);

	FPCGTagAttributesParser Parser;

	FPCGActorMeshParsingContext ParsingContext;
	ParsingContext.PointData = PointData;
	ParsingContext.MeshAttribute = MeshAttribute;
	ParsingContext.TagParser = &Parser;

	SECTION("Creates the tag attributes and skips pre-created ones")
	{
		ParsingContext.CreateTagAttributes(Actor);

		CHECK(Parser.IsInitialized());
		CHECK(Domain->GetAttributeCount() == 3);
		CHECK(HasTypedAttribute<FSoftObjectPath>(Domain, TEXT("Mesh")));
		CHECK(HasTypedAttribute<double>(Domain, TEXT("Health")));
		CHECK(HasTypedAttribute<FString>(Domain, TEXT("My_Tag")));

		const TArray<FString> Warnings = GetPCGWarnings(LogCapture);
		REQUIRE(Warnings.Num() == 1);
		CHECK(Warnings[0].Equals(SanitizedWarningWithActor(Actor, TEXT("My.Tag"), TEXT("My_Tag"))));
	}

	SECTION("A second actor sharing the parser only adds new tags")
	{
		ParsingContext.CreateTagAttributes(Actor);
		REQUIRE(Domain->GetAttributeCount() == 3);

		AActor* SecondActor = CreateActorWithTags({ TEXT("Health:7"), TEXT("My_Tag:1"), TEXT("Other") });

		const int32 NumWarningsBefore = GetPCGWarnings(LogCapture).Num();
		ParsingContext.CreateTagAttributes(SecondActor);

		CHECK(Domain->GetAttributeCount() == 4);
		CHECK(HasTypedAttribute<bool>(Domain, TEXT("Other")));
		CHECK(HasTypedAttribute<FString>(Domain, TEXT("My_Tag")));
		CHECK(GetPCGWarnings(LogCapture).Num() == NumWarningsBefore);
	}

	SECTION("ActorTags overrides the actor tags")
	{
		const TArray<FName> OverrideTags = { TEXT("Override:1") };
		ParsingContext.ActorTags = &OverrideTags;
		ParsingContext.CreateTagAttributes(Actor);

		CHECK(Domain->GetAttributeCount() == 2);
		CHECK(HasTypedAttribute<double>(Domain, TEXT("Override")));
		CHECK_FALSE(Domain->GetConstAttribute(TEXT("Health")));
	}

	SECTION("Null parser is a no-op")
	{
		ParsingContext.TagParser = nullptr;
		ParsingContext.CreateTagAttributes(Actor);

		CHECK(Domain->GetAttributeCount() == 1);
		CHECK_FALSE(Parser.IsInitialized());
	}

	SECTION("Deprecated containers keep the previous behavior")
	{
		TMap<FName, FPCGMetadataAttributeBase*> TagToAttributeMap;
		TSet<FName> SanitizedAttributeNames;
		ParsingContext.TagParser = nullptr;
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		ParsingContext.TagToAttributeMap = &TagToAttributeMap;
		ParsingContext.SanitizedAttributeNames = &SanitizedAttributeNames;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

		ParsingContext.CreateTagAttributes(Actor);

		CHECK_FALSE(Parser.IsInitialized());
		REQUIRE(TagToAttributeMap.Num() == 2);
		CHECK(TagToAttributeMap.FindChecked(TEXT("Health")) == Domain->GetConstAttribute(TEXT("Health")));
		CHECK(TagToAttributeMap.FindChecked(TEXT("My.Tag")) == Domain->GetConstAttribute(TEXT("My_Tag")));
		CHECK_FALSE(TagToAttributeMap.Contains(TEXT("Mesh")));
		CHECK(SanitizedAttributeNames.Num() == 2);
		CHECK(HasTypedAttribute<FSoftObjectPath>(Domain, TEXT("Mesh")));
		const TArray<FString> Warnings = GetPCGWarnings(LogCapture);
		REQUIRE(Warnings.Num() == 1);
		CHECK(Warnings[0].Equals(SanitizedWarningWithActor(Actor, TEXT("My.Tag"), TEXT("My_Tag"))));

		// A second actor sharing the containers only adds new tags, and the map keeps the first actor's entries.
		AActor* SecondActor = CreateActorWithTags({ TEXT("Health:7"), TEXT("My_Tag:1"), TEXT("Other") });
		ParsingContext.CreateTagAttributes(SecondActor);

		CHECK(TagToAttributeMap.Num() == 3);
		CHECK(TagToAttributeMap.Contains(TEXT("Other")));
		CHECK_FALSE(TagToAttributeMap.Contains(TEXT("My_Tag")));
		CHECK(Domain->GetAttributeCount() == 4);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::ActorMeshParsingContext::ParseActorComponents", "[PCG][TagHelpers][ActorMeshParsingContext]")
{
	PCGTests::FPCGTestsLogOutputDevice LogCapture(/*bInSuppressErrors=*/true);
	AActor* Actor = CreateActorWithTags({ TEXT("Health:100"), TEXT("Name:Bob"), TEXT("My.Tag") });
	AddBoxComponent(Actor);

	UPCGBasePointData* PointData = CreatePointData();
	PointData->AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::MetadataEntry | EPCGPointNativeProperties::BoundsMin | EPCGPointNativeProperties::BoundsMax | EPCGPointNativeProperties::Seed);
	const FPCGMetadataDomain* Domain = PointData->MutableMetadata()->GetDefaultMetadataDomain();

	FPCGActorMeshParsingContext ParsingContext;
	ParsingContext.PointData = PointData;
	ParsingContext.bOnlyMeshComponents = false;

	// Parses the tagged actor, then a second actor sharing one tag, and checks both points received their own values.
	auto ParseTwoActors = [Actor, PointData, Domain, &ParsingContext]()
	{
		REQUIRE(ParsingContext.ParseActorComponents(Actor) == 1);
		REQUIRE(PointData->GetNumPoints() == 1);

		const PCGMetadataEntryKey Key = PointData->GetConstMetadataEntryValueRange()[0];
		REQUIRE(Key != PCGInvalidEntryKey);
		CHECK(Domain->GetAttributeCount() == 3);
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 100.0);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), Key).Equals(TEXT("Bob")));
		CHECK(GetValue<bool>(Domain, TEXT("My_Tag"), Key));

		AActor* SecondActor = CreateActorWithTags({ TEXT("Health:7") });
		AddBoxComponent(SecondActor);

		REQUIRE(ParsingContext.ParseActorComponents(SecondActor) == 1);
		REQUIRE(PointData->GetNumPoints() == 2);

		const PCGMetadataEntryKey SecondKey = PointData->GetConstMetadataEntryValueRange()[1];
		REQUIRE(SecondKey != PCGInvalidEntryKey);
		CHECK(SecondKey != Key);
		CHECK(Domain->GetAttributeCount() == 3);
		CHECK(GetValue<double>(Domain, TEXT("Health"), SecondKey) == 7.0);
		CHECK(GetValue<FString>(Domain, TEXT("Name"), SecondKey).IsEmpty());
		CHECK_FALSE(GetValue<bool>(Domain, TEXT("My_Tag"), SecondKey));
		CHECK(GetValue<double>(Domain, TEXT("Health"), Key) == 100.0);
	};

	SECTION("With a tag parser")
	{
		FPCGTagAttributesParser Parser;
		ParsingContext.TagParser = &Parser;

		ParseTwoActors();

		CHECK(Parser.HasSanitizedAnyName());
	}

	SECTION("With the deprecated containers")
	{
		TMap<FName, FPCGMetadataAttributeBase*> TagToAttributeMap;
		TSet<FName> SanitizedAttributeNames;
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		ParsingContext.TagToAttributeMap = &TagToAttributeMap;
		ParsingContext.SanitizedAttributeNames = &SanitizedAttributeNames;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

		ParseTwoActors();

		CHECK(TagToAttributeMap.Num() == 3);
		CHECK(SanitizedAttributeNames.Num() == 3);
	}

	SECTION("Without tag tracking, points are produced but no tag attribute is created")
	{
		REQUIRE(ParsingContext.ParseActorComponents(Actor) == 1);
		CHECK(PointData->GetNumPoints() == 1);
		CHECK(Domain->GetAttributeCount() == 0);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::VerseActorTags", "[PCG][TagHelpers][ActorTags]")
{
	TStrongObjectPtr<AActor> Actor(NewObject<AActor>());
	TStrongObjectPtr<AActor> OtherActor(NewObject<AActor>());
	REQUIRE(Actor.Get() != nullptr);
	REQUIRE(OtherActor.Get() != nullptr);
	if (Actor.Get() == nullptr || OtherActor.Get() == nullptr)
	{
		return;
	}

	const FName NativeTag("NativeTag");
	const FVerseTagTypeInfo TagType(UVerseTagBase::StaticClass());
	REQUIRE(TagType.IsValid());
	const FName AdditionalTag = UVerseTagBase::StaticClass()->GetFName();
	Actor->Tags.Add(NativeTag);
	CHECK(PCG::GetActorTags(Actor.Get()) == Actor->Tags);

	UVerseTagMarkupComponent* Markup = NewObject<UVerseTagMarkupComponent>(Actor.Get());
	REQUIRE(Markup != nullptr);
	if (Markup == nullptr)
	{
		return;
	}

	Actor->AddOwnedComponent(Markup);

	// Authored tags are an editor property with no public setter.
	const FStructProperty* TagsProperty = FindFProperty<FStructProperty>(UVerseTagMarkupComponent::StaticClass(), FName("InternalTags"));
	REQUIRE(TagsProperty != nullptr);
	if (TagsProperty == nullptr)
	{
		return;
	}

	FVerseTagTypeInfoContainer* AuthoredTags = TagsProperty->ContainerPtrToValuePtr<FVerseTagTypeInfoContainer>(Markup);
	REQUIRE(AuthoredTags != nullptr);
	if (AuthoredTags == nullptr)
	{
		return;
	}

	CHECK(PCG::GetActorTags(Actor.Get()) == Actor->Tags);
	AuthoredTags->AddTag(FVerseTagTypeInfo());
	CHECK(PCG::GetActorTags(Actor.Get()) == Actor->Tags);
	AuthoredTags->AddTag(TagType);

	CHECK(PCG::GetActorTags(Actor.Get()).Contains(NativeTag));
	CHECK(PCG::GetActorTags(Actor.Get()).Contains(AdditionalTag));
	CHECK(PCG::GetActorTags(OtherActor.Get()).IsEmpty());
	CHECK_FALSE(Actor->Tags.Contains(AdditionalTag));

	FPCGActorSelectorSettings Selector;
	Selector.ActorSelectionTag = AdditionalTag;
	CHECK(Selector.MatchesTag(Actor.Get()));
	CHECK_FALSE(Selector.MatchesTag(OtherActor.Get()));

	FPCGActorSelectorSettings WildcardSelector;
	WildcardSelector.ActorSelectionTag = FName("VerseTag*");
	CHECK(WildcardSelector.MatchesTag(Actor.Get()));

	const FPCGSelectionKey ActorKey = FPCGSelectionKey::CreateFromObjectPtr(Actor.Get());
	const FPCGSelectionKey TagKey(AdditionalTag);
	const FPCGSelectionKey WildcardKey(FName("VerseTag*"));
	const TSet<IPCGGraphExecutionSource*> ExecutionSources;
	CHECK(TagKey.IsMatching(ActorKey, nullptr));
	CHECK(WildcardKey.IsMatching(ActorKey, nullptr));
	CHECK(TagKey.IsMatching(ActorKey, {}, ExecutionSources));

	UPCGParamData* ParamData = CreateData<UPCGParamData>();
	REQUIRE(ParamData != nullptr);
	if (ParamData == nullptr)
	{
		return;
	}

	FPCGTagAttributesParser Parser;
	int64 Entry = PCGInvalidEntryKey;
	UPCGTagAttributesParserLibrary::CreateAndSetAttributesFromActorTags(Parser, ParamData->MutableMetadata(), Entry, Actor.Get());
	CHECK(GetValue<bool>(ParamData->ConstMetadata()->GetConstDefaultMetadataDomain(), AdditionalTag, Entry));

	Actor->Tags.Add(AdditionalTag);
	CHECK(PCG::GetActorTags(Actor.Get()).Num() == 2);
	Actor->Tags.Remove(AdditionalTag);

	const TSet<FName> PreviousTags(PCG::GetActorTags(Actor.Get()));
	AuthoredTags->Reset();
	const TSet<FName> RemovedTags = PreviousTags.Difference(TSet<FName>(PCG::GetActorTags(Actor.Get())));
	CHECK(RemovedTags.Contains(AdditionalTag));
	CHECK_FALSE(Selector.MatchesTag(Actor.Get()));
	CHECK_FALSE(TagKey.IsMatching(ActorKey, nullptr));
	CHECK_FALSE(TagKey.IsMatching(ActorKey, {}, ExecutionSources));
	CHECK(TagKey.IsMatching(ActorKey, RemovedTags, ExecutionSources));
	CHECK(WildcardKey.IsMatching(ActorKey, RemovedTags, ExecutionSources));
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::ActorMeshParsingContext::GatherReuse", "[PCG][TagHelpers][ActorMeshParsingContext]")
{
	TStrongObjectPtr<AActor> Actor(NewObject<AActor>());
	REQUIRE(Actor.Get() != nullptr);
	if (Actor.Get() == nullptr)
	{
		return;
	}

	Actor->Tags.Add(FName("NativeTag"));
	for (int32 Index = 0; Index < 2; ++Index)
	{
		UBoxComponent* Box = NewObject<UBoxComponent>(Actor.Get());
		REQUIRE(Box != nullptr);
		if (Box == nullptr)
		{
			return;
		}

		Actor->AddOwnedComponent(Box);
	}

	Actor->Tags.Add(FName("Value:7"));

	UPCGBasePointData* PointData = CreatePointData();
	REQUIRE(PointData != nullptr);
	if (PointData == nullptr)
	{
		return;
	}

	PointData->AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::MetadataEntry | EPCGPointNativeProperties::BoundsMin | EPCGPointNativeProperties::BoundsMax | EPCGPointNativeProperties::Seed);
	UPCGMetadata* Metadata = PointData->MutableMetadata();
	REQUIRE(Metadata != nullptr);
	if (Metadata == nullptr)
	{
		return;
	}

	const FPCGMetadataDomain* Domain = Metadata->GetDefaultMetadataDomain();
	REQUIRE(Domain != nullptr);
	if (Domain == nullptr)
	{
		return;
	}

	FPCGTagAttributesParser Parser;
	FPCGActorMeshParsingContext ParsingContext;
	ParsingContext.PointData = PointData;
	ParsingContext.TagParser = &Parser;
	ParsingContext.bOnlyMeshComponents = false;

	SECTION("Every point receives the tags and the next parse sees changed tags")
	{
		REQUIRE(ParsingContext.ParseActorComponents(Actor.Get()) == 2);

		REQUIRE(PointData->GetNumPoints() == 2);
		CHECK(ParsingContext.ActorTags == nullptr);

		for (int32 Index = 0; Index < 2; ++Index)
		{
			const PCGMetadataEntryKey Key = PointData->GetConstMetadataEntryValueRange()[Index];
			REQUIRE(Key != PCGInvalidEntryKey);
			CHECK(GetValue<bool>(Domain, FName("NativeTag"), Key));
			CHECK(GetValue<double>(Domain, FName("Value"), Key) == 7.0);
		}

		Actor->Tags = { FName("NativeTag"), FName("Value:11") };
		REQUIRE(ParsingContext.ParseActorComponents(Actor.Get()) == 2);

		REQUIRE(PointData->GetNumPoints() == 4);

		for (int32 Index = 0; Index < 4; ++Index)
		{
			const PCGMetadataEntryKey Key = PointData->GetConstMetadataEntryValueRange()[Index];
			REQUIRE(Key != PCGInvalidEntryKey);
			CHECK(GetValue<double>(Domain, FName("Value"), Key) == (Index < 2 ? 7.0 : 11.0));
		}
	}

	SECTION("A supplied tag list bypasses gathering for creation and parsing")
	{
		const TArray<FName> OverrideTags = { FName("OverrideValue:3") };
		ParsingContext.ActorTags = &OverrideTags;
		ParsingContext.CreateTagAttributes(Actor.Get());
		REQUIRE(ParsingContext.ParseActorComponents(Actor.Get()) == 2);

		CHECK(ParsingContext.ActorTags == &OverrideTags);
		CHECK(Domain->GetAttributeCount() == 1);
		REQUIRE(PointData->GetNumPoints() == 2);

		for (int32 Index = 0; Index < 2; ++Index)
		{
			const PCGMetadataEntryKey Key = PointData->GetConstMetadataEntryValueRange()[Index];
			REQUIRE(Key != PCGInvalidEntryKey);
			CHECK(GetValue<double>(Domain, FName("OverrideValue"), Key) == 3.0);
		}
	}

	SECTION("An empty supplied tag list suppresses actor tags")
	{
		const TArray<FName> OverrideTags;
		ParsingContext.ActorTags = &OverrideTags;
		ParsingContext.CreateTagAttributes(Actor.Get());
		REQUIRE(ParsingContext.ParseActorComponents(Actor.Get()) == 2);

		CHECK(ParsingContext.ActorTags == &OverrideTags);
		CHECK(PointData->GetNumPoints() == 2);
		CHECK(Domain->GetAttributeCount() == 0);
	}
}

TEST_CASE_METHOD(PCGTests::FPCGBaseTestWithBasicContext, "PCG::TagHelpers::GetDataRegistry::GatherReuse", "[PCG][TagHelpers][GetDataRegistry]")
{
	TStrongObjectPtr<AActor> Actor(NewObject<AActor>());
	REQUIRE(Actor.Get() != nullptr);
	if (Actor.Get() == nullptr)
	{
		return;
	}

	Actor->Tags.Add(FName("NativeTag"));
	TArray<UBoxComponent*> Components;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		UBoxComponent* Box = NewObject<UBoxComponent>(Actor.Get());
		REQUIRE(Box != nullptr);
		if (Box == nullptr)
		{
			return;
		}

		Box->ComponentTags.Add(FName("ComponentTag"));
		Actor->AddOwnedComponent(Box);
		Components.Add(Box);
	}

	FName ChangingTag("FirstTag");
	Actor->Tags.Add(ChangingTag);

	FPCGGetDataFunctionRegistry Registry;
	FPCGGetDataFunctionRegistryParams Params;
	Params.DataTypeFilter = EPCGDataType::Primitive;

	SECTION("Every component receives the actor tags and the next operation sees changes")
	{
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			FPCGGetDataFunctionRegistryOutput Output;
			REQUIRE(Registry.GetDataFromActor(&Context, Params, Actor.Get(), Output) == 2);

			REQUIRE(Output.Collection.TaggedData.Num() == 2);

			for (const FPCGTaggedData& TaggedData : Output.Collection.TaggedData)
			{
				CHECK(TaggedData.Data != nullptr);
				CHECK(TaggedData.Tags.Num() == 3);
				CHECK(TaggedData.Tags.Contains(TEXT("ComponentTag")));
				CHECK(TaggedData.Tags.Contains(Pass == 0 ? TEXT("NativeTag") : TEXT("UpdatedNativeTag")));
				CHECK(TaggedData.Tags.Contains(ChangingTag.ToString()));
				if (Pass == 1)
				{
					CHECK_FALSE(TaggedData.Tags.Contains(TEXT("FirstTag")));
					CHECK_FALSE(TaggedData.Tags.Contains(TEXT("NativeTag")));
				}
			}

			ChangingTag = FName("SecondTag");
			Actor->Tags = { FName("UpdatedNativeTag"), ChangingTag };
		}
	}

	SECTION("Standalone component operations see current actor tags")
	{
		for (int32 Index = 0; Index < Components.Num(); ++Index)
		{
			FPCGGetDataFunctionRegistryOutput Output;
			REQUIRE(Registry.GetDataFromComponent(&Context, Params, Components[Index], Output) == 1);

			REQUIRE(Output.Collection.TaggedData.Num() == 1);
			const FPCGTaggedData& TaggedData = Output.Collection.TaggedData[0];
			CHECK(TaggedData.Data != nullptr);
			CHECK(TaggedData.Tags.Num() == 3);
			CHECK(TaggedData.Tags.Contains(TEXT("ComponentTag")));
			CHECK(TaggedData.Tags.Contains(TEXT("NativeTag")));
			CHECK(TaggedData.Tags.Contains(ChangingTag.ToString()));
			Actor->Tags.Remove(ChangingTag);
			ChangingTag = FName("SecondTag");
			Actor->Tags.Add(ChangingTag);
		}
	}

	SECTION("Disabling actor tags still keeps component tags")
	{
		Params.bAddActorTags = false;
		FPCGGetDataFunctionRegistryOutput Output;
		REQUIRE(Registry.GetDataFromActor(&Context, Params, Actor.Get(), Output) == 2);
		REQUIRE(Output.Collection.TaggedData.Num() == 2);
		for (const FPCGTaggedData& TaggedData : Output.Collection.TaggedData)
		{
			CHECK(TaggedData.Data != nullptr);
			CHECK(TaggedData.Tags.Num() == 1);
			CHECK(TaggedData.Tags.Contains(TEXT("ComponentTag")));
		}
	}
}
