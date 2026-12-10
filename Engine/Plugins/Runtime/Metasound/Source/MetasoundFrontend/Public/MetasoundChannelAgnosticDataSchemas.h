// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/NumericLimits.h"
#include "Internationalization/Text.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

#include "MetasoundChannelAgnosticDataSchemas.generated.h"

namespace Metasound
{
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API TArray<FName> LoadChannelAgnosticDataSchemas(const FString& InContentPath);
	
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API void UnloadChannelAgnosticDataSchemas(const TArray<FName>&);

	// Loads the CAT schemas exactly once (safe to call more than once). Reached from both the
	// MetasoundEngine module startup and the lazy default-format path; loading once avoids the
	// double-registration that would trip the channel-type asserts.
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API void EnsureChannelAgnosticDataSchemasLoaded();

	// Unloads any schemas previously loaded by EnsureChannelAgnosticDataSchemasLoaded().
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API void UnloadAllChannelAgnosticDataSchemas();

	// Put these here for now.
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API FName AddNamespaceToName(const FName InDatatype, const FName InNamespace);

	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")	
	METASOUNDFRONTEND_API FName AddCatNamespaceToName(const FName InDatatype);
}

USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") FCatDataTypeSchema
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "CAT")
	FName Name;

	UPROPERTY(EditAnywhere, Category = "CAT")
	FName BaseType;

	// Derived from the concrete schema struct type at registration; not authored directly.
	UPROPERTY()
	FName FamilyType;

	// Localizable display name. FText so the asset loc gather picks it up; the loose-JSON path stores
	// a plain string. Resolved to FString for the channel registry at registration.
	UPROPERTY(EditAnywhere, Category = "CAT")
	FText FriendlyName;

	UPROPERTY(EditAnywhere, Category = "CAT")
	bool bIsAbstract = false;

	// The schema a vertex takes when it is set to this abstract schema. It is a direct child of this schema and can be abstract too.
	UPROPERTY(EditAnywhere, Category = "CAT", meta = (EditCondition = "bIsAbstract"))
	FName DefaultConcreteType;

	// For formats that aren't user-facing yet. They stay out of the editor's dropdowns, but graphs that use them still load.
	UPROPERTY(EditAnywhere, Category = "CAT")
	bool bHiddenInEditor = false;
};

USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") FCatSoundfieldDataSchema : public FCatDataTypeSchema
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "CAT")
	int32 NumOrders = 1;
};

UENUM()
enum class UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") ECatSpeakerRole : uint8
{
	Main,
	LFE,
};

// One entry in the speaker list. Formats may only name speakers the list holds.
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") FCatSpeakerSchema
{
	GENERATED_BODY()

	// The identity and the pin name. Permanent once shipped; never localized.
	UPROPERTY(EditAnywhere, Category = "CAT")
	FName ID;

	UPROPERTY(EditAnywhere, Category = "CAT")
	FText DisplayName;

	// False for a speaker with no direction, such as LFE. Every format using the speaker inherits it.
	UPROPERTY(EditAnywhere, Category = "CAT")
	bool bIsSpatialized = true;

	// Default direction, which a format inherits unless it gives its own.
	UPROPERTY(EditAnywhere, Category = "CAT", meta = (EditCondition = "bIsSpatialized"))
	float AzimuthDegrees = 0.f;

	UPROPERTY(EditAnywhere, Category = "CAT", meta = (EditCondition = "bIsSpatialized"))
	float ElevationDegrees = 0.f;

	UPROPERTY(EditAnywhere, Category = "CAT")
	ECatSpeakerRole Role = ECatSpeakerRole::Main;

	// EAudioMixerChannel index, for WAV masks and mixer output; INDEX_NONE for none. A format using a speaker without one has no mask.
	UPROPERTY(EditAnywhere, Category = "CAT")
	int32 WavChannelBit = INDEX_NONE;
};

// Speakers.json in the schema folder holds one of these.
USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") FCatSpeakerList
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "CAT")
	TArray<FCatSpeakerSchema> Speakers;
};

USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") FCatDiscreteChannel
{
	GENERATED_BODY()

	// Left at UnsetDegrees, a direction comes from the speaker list. The JSON reader has no optional fields, hence the sentinel.
	static constexpr float UnsetDegrees = TNumericLimits<float>::Max();

	UPROPERTY(EditAnywhere, Category = "CAT")
	float ElevationDegrees = UnsetDegrees;	// In Degrees. +180 to -180

	UPROPERTY(EditAnywhere, Category = "CAT")
	float AzimuthDegrees = UnsetDegrees;	// -180 to 180 azimuth.

	UPROPERTY(EditAnywhere, Category = "CAT")
	FName ID;							// A speaker list ID. Spatialization and role come from the list.

	UPROPERTY(EditAnywhere, Category = "CAT")
	bool bIsReserved = false;			// Left out of the panner and decoder, so it takes only same-ID copies (dialogue centre).
};

USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") FCatDiscreteDataSchema : public FCatDataTypeSchema
{
	GENERATED_BODY()

	// The channel order. Abstract families have no channels, so it's only editable on concrete schemas.
	UPROPERTY(EditAnywhere, Category = "CAT", meta = (EditCondition = "!bIsAbstract"))
	TArray<FCatDiscreteChannel> Speakers;
};

USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") FCatCompositeDataSchema : public FCatDataTypeSchema
{
	GENERATED_BODY()
};

namespace Metasound
{
	// A source-agnostic bundle of CAT schemas by family. Views are non-owning -- the caller owns the
	// backing arrays for the duration of the RegisterCatSchemas call. Every data source (cooked asset,
	// test structs, loose JSON) funnels through this, so registration doesn't care about the source.
	struct FCatSchemaSet
	{
		TConstArrayView<FCatDiscreteDataSchema>		Discrete;
		TConstArrayView<FCatSoundfieldDataSchema>	Soundfield;
		TConstArrayView<FCatCompositeDataSchema>	Composite;
		TConstArrayView<FCatSpeakerSchema>			Speakers;	// Registered before the formats that name them.
	};

	// Source-agnostic keystone of CAT registration: registers into the channel registry + MetaSound
	// data type registry, applying the "Cat:" namespace and topo-sorting each family so parents come
	// before children. Names already registered are skipped, so it composes with the load-once Ensure
	// path and never double-registers (which would trip the DefaultChild / bitmask asserts). Returns
	// the names actually registered.
	// OutRegisteredSpeakers gains the speaker IDs this call added, for UnregisterCatSpeakers.
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API TArray<FName> RegisterCatSchemas(const FCatSchemaSet& InSchemas, TArray<FName>& OutRegisteredSpeakers);

	// Adds speakers to the list a plugin or project can extend before its formats load. An ID or WAV bit already listed is
	// skipped with a log line, so the first registration wins.
	// @return The IDs added.
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API TArray<FName> RegisterCatSpeakers(TConstArrayView<FCatSpeakerSchema> InSpeakers);

	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API void UnregisterCatSpeakers(TConstArrayView<FName> InSpeakerIds);

	// Valid until the next Register/UnregisterCatSpeakers call. Same threading as the channel registry: filled at startup, read after.
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API const FCatSpeakerSchema* FindCatSpeaker(const FName InSpeakerId);

	// Supplies the CAT schemas to EnsureChannelAgnosticDataSchemasLoaded(). MetasoundFrontend can't
	// load a UDataAsset, so the Engine-aware module installs this callback. It fills the caller-owned
	// output arrays (which back the FCatSchemaSet views, so nothing dangles). Once installed it's the only
	// source: returning false leaves just the built-in default format. Without a provider, as in engine-less
	// programs, the loose JSON loads instead.
	using FCatSchemaProvider = TFunction<bool(
		TArray<FCatDiscreteDataSchema>&		/*OutDiscrete*/,
		TArray<FCatSoundfieldDataSchema>&	/*OutSoundfield*/,
		TArray<FCatCompositeDataSchema>&	/*OutComposite*/,
		TArray<FCatSpeakerSchema>&			/*OutSpeakers*/)>;

	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API void SetCatSchemaProvider(FCatSchemaProvider InProvider);

	// Deserializes the loose JSON CAT schemas under InContentPath (Schemas/ChannelAgnostic/{Discrete,
	// Soundfield,Composite}) into the output arrays -- no namespacing, topo-sort, or registration.
	// Lets the asset migration commandlet reuse the one JSON parser.
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API void DeserializeCatSchemasFromJson(
		const FString& InContentPath,
		TArray<FCatDiscreteDataSchema>& OutDiscrete,
		TArray<FCatSoundfieldDataSchema>& OutSoundfield,
		TArray<FCatCompositeDataSchema>& OutComposite);

	// Deserializes Schemas/ChannelAgnostic/Speakers.json under InContentPath. No registration.
	// Speakers registered by LoadChannelAgnosticDataSchemas stay listed after UnloadChannelAgnosticDataSchemas.
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API TArray<FCatSpeakerSchema> DeserializeCatSpeakersFromJson(const FString& InContentPath);
}