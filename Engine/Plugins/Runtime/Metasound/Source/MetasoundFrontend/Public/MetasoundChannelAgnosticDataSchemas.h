// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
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

USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") FCatDiscreteChannel
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "CAT")
	float ElevationDegrees = 0;			// In Degrees. +180 to -180

	UPROPERTY(EditAnywhere, Category = "CAT")
	float AzimuthDegrees = 0;			// -180 to 180 azimuth.

	UPROPERTY(EditAnywhere, Category = "CAT")
	FName ID;							// ID of the Speaker. This could be unique ID or match the Short form of the Speaker ID.

	UPROPERTY(EditAnywhere, Category = "CAT")
	bool bIsSpatialized = true;			// Has a direction. If this is off, azimuth+degrees do nothing.

	UPROPERTY(EditAnywhere, Category = "CAT")
	ECatSpeakerRole Role = ECatSpeakerRole::Main;	// LFE is never panned, encoded or decoded; it reaches only LFE-role speakers.

	UPROPERTY(EditAnywhere, Category = "CAT")
	bool bIsReserved = false;			// Left out of the panner and decoder, so it takes only same-ID copies (dialogue centre).
};

UENUM()
enum class UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") ECatDiscreteOrderPolicy : uint32
{
	ChannelEnum,					// Format uses the order of the AudioMixerChannel (which is the same as WavFormatEx) 
	Explicit,						// If explicit, use the Order[] array here to define it. 
};

USTRUCT()
struct UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental") FCatDiscreteDataSchema : public FCatDataTypeSchema
{
	GENERATED_BODY()

	// Abstract families have no concrete channel layout, so the order/speaker fields are only meaningful
	// (and only editable) on concrete schemas. Grey them out when bIsAbstract is set.
	UPROPERTY(EditAnywhere, Category = "CAT", meta = (EditCondition = "!bIsAbstract"))
	ECatDiscreteOrderPolicy OrderPolicy = ECatDiscreteOrderPolicy::ChannelEnum;

	UPROPERTY(EditAnywhere, Category = "CAT", meta = (EditCondition = "!bIsAbstract"))
	TArray<FName> Order;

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
	};

	// Source-agnostic keystone of CAT registration: registers into the channel registry + MetaSound
	// data type registry, applying the "Cat:" namespace and topo-sorting each family so parents come
	// before children. Names already registered are skipped, so it composes with the load-once Ensure
	// path and never double-registers (which would trip the DefaultChild / bitmask asserts). Returns
	// the names actually registered.
	UE_EXPERIMENTAL(6.0, "Channel Angostic Types are Experimental")
	METASOUNDFRONTEND_API TArray<FName> RegisterCatSchemas(const FCatSchemaSet& InSchemas);

	// Supplies the CAT schemas to EnsureChannelAgnosticDataSchemasLoaded(). MetasoundFrontend can't
	// load a UDataAsset, so the Engine-aware module installs this callback. It fills the caller-owned
	// output arrays (which back the FCatSchemaSet views, so nothing dangles). Once installed it's the only
	// source: returning false leaves just the built-in default format. Without a provider, as in engine-less
	// programs, the loose JSON loads instead.
	using FCatSchemaProvider = TFunction<bool(
		TArray<FCatDiscreteDataSchema>&		/*OutDiscrete*/,
		TArray<FCatSoundfieldDataSchema>&	/*OutSoundfield*/,
		TArray<FCatCompositeDataSchema>&	/*OutComposite*/)>;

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
}