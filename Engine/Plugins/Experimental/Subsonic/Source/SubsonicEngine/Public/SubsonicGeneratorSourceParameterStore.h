// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioParameter.h"
#include "Sound/SoundWave.h"
#include "StructUtils/PropertyBag.h"

#include "SubsonicGeneratorSourceParameterStore.generated.h"

class USoundBase;

#define UE_API SUBSONICENGINE_API

namespace UE::Subsonic
{
	struct FSubsonicParameterStore;

	// Metadata for a parameter entry, derived from Audio::FParameterInterface::FInput or
	// from the synthesized "Default" group. Not serialized directly; rebuilt from the
	// interface registry, sound asset, and default-group injection during Rebuild.
	USTRUCT()
	struct FSourceParameterInfo
	{
		GENERATED_BODY()

		// Name of the group this entry belongs to (interface name, "Graph Inputs" for
		// loose-leaf MetaSound graph inputs, or "Default" for built-in source parameters).
		UPROPERTY()
		FName InterfaceName;

		// Display name from FInput::DisplayName (or the parameter name for synthetic groups).
		UPROPERTY()
		FText DisplayName;

		// Description from FInput::Description (empty for synthetic groups).
		UPROPERTY()
		FText Description;

		// Sort key for UI ordering within a group.
		UPROPERTY()
		int32 SortOrderIndex = 0;
	};

	// Candidate parameter exposed by the sibling Sound (or by the always-on Default group)
	// but not yet added to the parameter store. Populated by FGeneratorSourceContext::GetAvailableParameters
	// and consumed by the editor's Add Parameter menu.
	struct FAvailableSourceParameter
	{
		// Group this parameter belongs to ("Default", "Graph Inputs", or an interface name).
		FName InterfaceName;

		// Unsanitized parameter name (as it appears on the interface input or default signature).
		FName ParamName;

#if WITH_EDITORONLY_DATA
		// Metadata to persist in the store when the user opts in.
		FSourceParameterInfo Info;
#endif // WITH_EDITORONLY_DATA

		// Default value used when seeding the bag on add. For interface entries, prefers the
		// Sound's GetAllDefaultParameters value with the registry InitValue as fallback.
		FAudioParameter InitValue;

		// Matching property-bag descriptor for the parameter.
		FPropertyBagPropertyDesc BagDesc;

		// MetaSound DataType FName for icon/color lookup in the editor menu (e.g. "Float",
		// "Trigger"). NAME_None when the type doesn't map to a registered MetaSound data type.
		FName DataType;
	};

	// Parameter store for a generator source. Holds an opt-in subset of:
	//   - the always-available "Default" built-in source parameters (Volume, PitchShift, etc.)
	//   - "Graph Inputs" loose-leaf MetaSound parameters
	//   - parameters from any audio parameter interfaces the sibling Sound implements
	// Rebuild prunes entries whose parameter is no longer available and refreshes metadata for
	// survivors, leaving values untouched.
	USTRUCT(BlueprintType)
	struct FGeneratorSourceParameterStore
	{
		GENERATED_BODY()

		UE_API bool IsEmpty() const;

#if WITH_EDITORONLY_DATA
		UE_API const FSourceParameterInfo* FindParameterInfo(FName Name) const;
#endif // WITH_EDITORONLY_DATA

		UE_API const TMap<FName, FSourceParameterInfo>& GetAllParameterInfo() const;
		UE_API const TSet<FName>& GetCachedInterfaceNames() const;
		UE_API const FInstancedPropertyBag& GetConstParameters() const;
		UE_API const TMap<FName, FSourceParameterInfo>& GetParameterInfo() const;

		UE_API bool HasParameter(FName Name) const;

		// Merges this store's bag descriptors and values into OutStore. Metadata on OutStore is
		// untouched - this is the runtime payload path, where descriptors and values are all
		// the audio render thread needs.
		UE_API void MergeInto(FGeneratorSourceParameterStore& OutStore) const;

		// Updates the store to reflect the currently-available parameter set. Drops entries
		// whose parameter is no longer present in Available, refreshes metadata for survivors,
		// and never modifies surviving values. Returns true when anything mutated.
		UE_API bool RemoveStaleParameters(const TMap<FName, FAvailableSourceParameter>& Available);

#if WITH_EDITOR
		// Adds a new parameter to the opt-in set. Writes DefaultValue into the property bag.
		// Returns false if ParamName is already present or the descriptor is invalid.
		UE_INTERNAL UE_API bool AddParameter(
			FName ParamName,
			const FSourceParameterInfo& Info,
			const FPropertyBagPropertyDesc& Desc,
			const FAudioParameter& DefaultValue);

		UE_INTERNAL UE_API FInstancedPropertyBag& GetParameters();
		UE_INTERNAL UE_API static FName GetParametersPropertyName();

		// Removes a parameter from the opt-in set. Returns false if not present.
		UE_INTERNAL UE_API bool RemoveParameter(FName ParamName);

		UE_INTERNAL UE_API void SetCachedInterfaceNames(TSet<FName> NewNames);
		UE_INTERNAL UE_API void SetParameterInfo(TMap<FName, FSourceParameterInfo> NewInfo);
#endif // WITH_EDITOR

		// Bag of values for the user-added parameters. Schema is amended by AddParameter /
		// RemoveParameter / Rebuild. Users edit values in the details panel.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FInstancedPropertyBag Parameters;

	private:
		// Per-parameter metadata for the user-added set, rebuilt from the interface registry
		// and the synthetic Default-group signature. Transient: repopulated after deserialization.
		UPROPERTY(Transient)
		TMap<FName, FSourceParameterInfo> ParameterInfo;

		// Cached set of group names represented by currently-added parameters. Transient: used
		// for rebuild short-circuit detection.
		UPROPERTY(Transient)
		TSet<FName> CachedInterfaceNames;
	};

	// Pairs a USoundWave with the parameter store consumed by the generator-source action.
	// The store is opt-in: users add parameters via the details panel's selector menu (built-in
	// Default group, plus any Graph Inputs / interface inputs the Sound exposes). Rebuild prunes
	// entries whose parameter is no longer available - the Default group always survives.
	USTRUCT(BlueprintType)
	struct FGeneratorSourceContext
	{
		GENERATED_BODY()

		// SoundWave to play. May be a plain USoundWave or a UMetaSoundSource.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundWave> Sound;

		// Opt-in parameter store: Default + (optionally) Graph Inputs and interface params.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceParameterStore SourceParameters;

#if WITH_EDITOR
		// Returns the candidate parameters not yet added, grouped by group name. Always includes
		// a "Default" group regardless of Sound type; "Graph Inputs" and interface groups appear
		// when the Sound exposes them. Each inner array is sorted by SortOrderIndex.
		UE_API TMap<FName, TArray<FAvailableSourceParameter>> GetAvailableParameters() const;

		// Checks what parameters are available/valid given the referenced Sound asset and removes any stale parameters.
		UE_API bool RemoveStaleParameters();

		// Repopulates the SourceParameters store's transient ParameterInfo and CachedInterfaceNames
		// from the parameter names currently present in its bag, matched against the metadata
		// exposed by the Sound's implemented interfaces and the Default group. Used during
		// collection load to recover editor-only metadata that is not serialized.
		UE_API void RepopulateInterfaceParameterMetadata();

		// Resolves the current default value for ParamName. For interface params, prefers
		// Sound->GetAllDefaultParameters and falls back to the registry's FInput::InitValue.
		// For Default-group params, returns the corresponding entry from the built-in signature.
		// Returns false if no source supplies a value.
		UE_API bool ResolveDefaultValue(FName ParamName, FAudioParameter& OutValue) const;
#endif // WITH_EDITOR
	};
} // namespace UE::Subsonic

#undef UE_API
