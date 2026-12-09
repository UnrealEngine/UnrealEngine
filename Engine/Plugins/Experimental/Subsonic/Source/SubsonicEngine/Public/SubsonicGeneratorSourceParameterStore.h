// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	// Metadata for a parameter entry, derived from a sound's parameter surface, the synthesized
	// "Default" group, or a free-form add.
	USTRUCT()
	struct FSourceParameterInfo
	{
		GENERATED_BODY()

		// Name of the associated parameter on the Sound asset (e.g., UE.Interface.NoteNumber).
		UPROPERTY()
		FName ParameterName;

#if WITH_EDITORONLY_DATA
		// MetaSound DataType the object value class resolves from (ex. WaveAsset); the element type for
		// an object array, None for a non-object parameter. Serialized because the value class alone
		// does not distinguish an explicit data type from an open one, so the asset picker's
		// exact-class rule cannot be recovered from the property-bag descriptor.
		UPROPERTY()
		FName ObjectDataType;

		// Group the row displays under: the parameter name's namespace prefix, "Default" for the
		// built-in DSP parameters, None for a bare or free-form name. Dots within it nest further
		// in property/tree views.
		UPROPERTY(Transient)
		FName ParameterGroup;

		// Display label built from the parameter name -- its leaf (after the last '.') for
		// parameters a sound or interface enumerates, the whole name otherwise.
		UPROPERTY(Transient)
		FText DisplayName;

		// Description from FInput::Description (empty for 'Default' group).
		UPROPERTY(Transient)
		FText Description;

		// Sort key for UI ordering within a group.
		UPROPERTY(Transient)
		int32 SortOrderIndex = 0;
#endif // WITH_EDITORONLY_DATA
	};

	// Candidate parameter exposed by the sibling Sound (or by the always-on Default group)
	// but not yet added to the parameter store. Populated by GetAvailableParameters or
	// GetBuiltInAvailableParameters and consumed by the editor's Add Parameter menu.
	struct FAvailableSourceParameter
	{
#if WITH_EDITORONLY_DATA
		// Metadata to persist in the store when the user opts in. Carries the unsanitized
		// Sound asset parameter name (Info.ParameterName) and group name (Info.ParameterGroup).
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

#if WITH_EDITOR
	// A MetaSound-registry object data type offered by the free-form custom-parameter add flow. Only asset
	// types the registry supports (ex. WaveAsset -> USoundWave, AudioBus) are offered, each identified by
	// its registry data type name.
	struct FSubsonicObjectParameterType
	{
		// MetaSound data type name (ex. WaveAsset).
		FName DataType;

		// Proxy generator class the asset picker filters to (ex. USoundWave).
		const UClass* ValueClass = nullptr;

		// Display label for the type dropdown.
		FText DisplayName;
	};
#endif // WITH_EDITOR

	// Parameter values set on one sound: built-in ones such as Volume, the inputs a MetaSound exposes, and custom ones.
	//~ The audio parameter surface of a single sound, stored as a field on one action or modifier.
	//~ Unrelated to FSubsonicParameterStore: this is not scoped and not access-controlled, and its
	//~ entries never supply the parameter name a binding is keyed by -- only the path a binding
	//~ targets ("Context.SourceParameters.Volume"; see BindingUtils::ResolvePropertyByPath).
	//~ Confusing the two is the most common mistake in this area.
	//~
	//~ Holds an opt-in subset of the always-available "Default" built-in DSP parameters (Volume,
	//~ PitchShift, HighpassCutoff, LowpassCutoff, ReleaseTime), whichever audio parameters a
	//~ referenced sound exposes, and free-form parameters added by name and type. Two parallel
	//~ members keyed by the same sanitized bag name: the bag holds values, ParameterInfo holds
	//~ metadata.
	//~
	//~ FSourceParameterInfo::ParameterName deliberately keeps the UNSANITIZED name and is
	//~ serialized, because the runtime recovers it to talk to MetaSound. ObjectDataType is
	//~ serialized for the same reason a value class is not enough: it cannot distinguish an explicit
	//~ data type from an open one. The remaining display fields are transient and rebuilt from the
	//~ MetaSound registry.
	//~
	//~ Built-in names are shadowable: if the sound's graph exposes an input of the same name, the
	//~ value routes to the graph rather than the wrapper's DSP handler. See SubsonicGenerator.h.
	//~
	//~ Two add flows. Paired with a sound, FGeneratorSourceContext supplies the candidate set, the
	//~ stale-parameter sweep, and default resolution. Standalone, the store offers only the built-in
	//~ candidates plus free-form parameters added by name and type. The HiddenSourceParameters
	//~ UPROPERTY metadata removes named candidates from either menu.
	//~
	//~ The Sound actions and modifiers use this struct as well.
	USTRUCT(BlueprintType)
	struct FGeneratorSourceParameterStore
	{
		GENERATED_BODY()

		UE_API bool IsEmpty() const;

#if WITH_EDITORONLY_DATA
		// Returns the FSourceParameterInfo stored under the bag's sanitized property name,
		// or nullptr if no entry exists.
		UE_API const FSourceParameterInfo* FindParameterInfo(FName SanitizedBagName) const;
#endif // WITH_EDITORONLY_DATA

		UE_API const FInstancedPropertyBag& GetConstParameters() const;
		UE_API const TMap<FName, FSourceParameterInfo>& GetParameterInfo() const;

		// Returns true if the bag contains a property under SanitizedBagName.
		UE_API bool HasParameter(FName SanitizedBagName) const;

		// Merges this store's bag descriptors, values, and ParameterInfo entries into OutStore.
		// ParameterInfo propagates because the runtime path (transmitter dispatch) reads
		// FSourceParameterInfo::ParameterName to recover the unsanitized Sound asset parameter
		// name from the sanitized bag key. Entries on OutStore whose keys collide with this
		// store's ParameterInfo are overwritten.
		UE_API void MergeInto(FGeneratorSourceParameterStore& OutStore) const;

		// Updates the store to reflect the currently-available parameter set. Drops entries whose
		// parameter is no longer present in Available; a survivor's ParameterInfo carries over
		// unchanged, except that WITH_EDITORONLY_DATA builds refresh its display metadata from the
		// matching candidate (those fields, and the FAvailableSourceParameter::Info they come from,
		// exist only in that configuration). A survivor keeps its value unless its stored descriptor
		// type drifted, in which case the entry is rewritten and loses a value the corrected type
		// cannot hold. Returns true when anything mutated. Available is keyed by the bag's sanitized
		// property name, the same key ParameterInfo uses.
		UE_API bool RemoveStaleParameters(const TMap<FName, FAvailableSourceParameter>& Available);

#if WITH_EDITOR
		// Adds a free-form parameter of the given type under Name. Container selects scalar vs array;
		// ValueTypeObject is the value class for Object types and null otherwise; ObjectDataType records
		// the MetaSound data type that value class resolves from. The value seeds to the type's zero.
		// Returns false if Name is None, if Type is None, or if an entry already exists under Name's
		// sanitized key: replacing one would discard its authored value and retype it.
		UE_INTERNAL UE_API bool AddCustomParameter(FName Name, EPropertyBagPropertyType Type, EPropertyBagContainerType Container, const UObject* ValueTypeObject, FName ObjectDataType);

		// Adds a new parameter to the opt-in set. Writes DefaultValue into the property bag
		// under Desc.Name (the bag's sanitized identifier) and records Info under the same
		// key in ParameterInfo, stamping Info.ParameterName = ParamName (the Sound asset's
		// unsanitized parameter name). An existing entry under Desc.Name is replaced so the new
		// descriptor fully applies. Returns false if the descriptor is invalid or ParamName is None.
		UE_INTERNAL UE_API bool AddParameter(FName ParamName, const FSourceParameterInfo& Info, const FPropertyBagPropertyDesc& Desc, const FAudioParameter& DefaultValue);

		// Returns the candidate parameters not yet added, grouped by group name: the built-in "Default"
		// candidates regardless of Sound, and the audio parameters Sound exposes, if any. Each inner
		// array is sorted by SortOrderIndex.
		UE_API TMap<FName, TArray<FAvailableSourceParameter>> GetAvailableParameters(const USoundBase* Sound) const;

		// Returns the always-on built-in "Default" candidates not yet added to this store, grouped
		// by group name and sorted by SortOrderIndex. Independent of any Sound; used to author
		// parameters when no Sound is available to enumerate against.
		UE_API TMap<FName, TArray<FAvailableSourceParameter>> GetBuiltInAvailableParameters() const;

		// Removes the parameters Sound no longer offers. A MetaSound offers its graph inputs only once
		// its resources are initialized.
		UE_INTERNAL UE_API bool RemoveStaleParameters(const USoundBase* Sound);

		// Refreshes the editor-only metadata fields on each ParameterInfo entry against the metadata
		// exposed by Sound's implemented interfaces and the Default group. Leaves ParameterName
		// untouched (that field is serialized).
		UE_INTERNAL UE_API void RepopulateInterfaceParameterMetadata(const USoundBase* Sound);

		// Resolves the current default value for ParamName. For interface params, prefers
		// Sound->GetAllDefaultParameters and falls back to the registry's FInput::InitValue. For
		// Default-group params, returns the corresponding entry from the built-in signature. Returns
		// false if no source supplies a value.
		UE_INTERNAL UE_API static bool ResolveDefaultValue(const USoundBase* Sound, FName ParamName, FAudioParameter& OutValue);

		// Returns the MetaSound-registry object data types (ex. WaveAsset, AudioBus) a free-form Object
		// parameter can adopt, each with its proxy class. Sorted by data type name.
		UE_API static TArray<FSubsonicObjectParameterType> GetObjectParameterTypes();

		UE_INTERNAL UE_API FInstancedPropertyBag& GetParameters();
		UE_INTERNAL UE_API static FName GetParametersPropertyName();

		// Returns true when Name is one of the always-on built-in "Default" source parameters (Volume,
		// PitchShift, etc.), whether or not it has been added to this store. Name is the unsanitized
		// parameter name, matching FSourceParameterInfo::ParameterName.
		UE_API static bool IsBuiltInParameterName(FName Name);

		// Returns true when ObjectDataType names a MetaSound object data type the registry marks
		// explicit, meaning only the proxy generator class itself is a valid value (ex. WaveAsset
		// accepts USoundWave and rejects every subclass). False for an unregistered or open type.
		UE_API static bool IsExplicitObjectDataType(FName ObjectDataType);

		// Returns true when Candidate is a class a free-form object parameter can adopt: the proxy
		// generator class of a MetaSound-registry object data type, honoring the type's exact-class
		// rule. Matches the object types surfaced by GetObjectParameterTypes.
		UE_API static bool IsObjectParameterClassSupported(const UClass* Candidate);

		// Removes the entry stored under SanitizedBagName from both the bag and ParameterInfo.
		// Returns false if no such entry exists.
		UE_INTERNAL UE_API bool RemoveParameter(FName SanitizedBagName);
#endif // WITH_EDITOR

		UE_INTERNAL UE_API void SetParameterInfo(TMap<FName, FSourceParameterInfo> NewInfo);

		// Bag of values for the user-added parameters, keyed by the bag's sanitized
		// property name. Schema is amended by AddParameter / RemoveParameter /
		// RemoveStaleParameters. Users edit values in the details panel.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (ShowOnlyInnerProperties))
		FInstancedPropertyBag Parameters;

	private:
		// Per-parameter metadata for entries in `Parameters`, keyed by the bag's
		// sanitized property name (FPropertyBagPropertyDesc::Name).
		UPROPERTY()
		TMap<FName, FSourceParameterInfo> ParameterInfo;
	};

	// USoundWave with assigned, acceptable parameters.
	USTRUCT(MinimalAPI, BlueprintType)
	struct FGeneratorSourceContext
	{
		GENERATED_BODY()

		// Sound the parameters resolve against. Drives the candidate set in the add menu.
		UPROPERTY(EditAnywhere, Category = "Subsonic")
		TObjectPtr<USoundWave> Sound;

		// Parameters to be set on the given sound.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		FGeneratorSourceParameterStore SourceParameters;

#if WITH_EDITOR
		// Returns the candidate parameters not yet added, grouped by group name. The built-in
		// "Default" candidates are offered regardless of Sound type; Audio Parameters are only
		// available if the sibling 'Sound' reference has any exposed. Each inner array is sorted
		// by SortOrderIndex.
		UE_API TMap<FName, TArray<FAvailableSourceParameter>> GetAvailableParameters() const;

		// Checks what parameters are available/valid given the referenced Sound asset and removes any stale parameters.
		UE_INTERNAL UE_API bool RemoveStaleParameters();

		// Refreshes the editor-only metadata fields on each ParameterInfo entry against
		// the metadata exposed by the current Sound's implemented interfaces and the
		// Default group. Leaves ParameterName untouched (that field is serialized).
		UE_INTERNAL UE_API void RepopulateInterfaceParameterMetadata();

		// Resolves the current default value for ParamName. For interface params, prefers
		// Sound->GetAllDefaultParameters and falls back to the registry's FInput::InitValue.
		// For Default-group params, returns the corresponding entry from the built-in signature.
		// Returns false if no source supplies a value.
		UE_INTERNAL UE_API bool ResolveDefaultValue(FName ParamName, FAudioParameter& OutValue) const;
#endif // WITH_EDITOR
	};
} // namespace UE::Subsonic

#undef UE_API
