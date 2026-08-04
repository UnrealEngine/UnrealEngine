// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "StructUtils/PropertyBag.h"

#include "SubsonicParameterStore.generated.h"

#define UE_API SUBSONICCORE_API


// Shared access level for Subsonic members (event-definition parameters, collection
// parameters, and events). Public members survive into cooked builds and are mutable
// and scriptable at runtime; Private members are editor-only and pruned at cook.
UENUM()
enum class ESubsonicMemberAccess : uint8
{
	Private,
	Public
};

// Controls how a write to a parameter store combines with the store's existing contents.
UENUM(BlueprintType)
enum class ESubsonicParameterSetMode : uint8
{
	// Overlay the incoming parameters. Names absent from the incoming set keep their current values.
	Merge,

	// Discard the store's current contents, then apply the incoming parameters.
	Replace
};

namespace UE::Subsonic
{
	// A parameter store backed by FInstancedPropertyBag. In the editor, the store
	// holds every authored parameter alongside an ESubsonicMemberAccess per name.
	// At cook time, FSubsonicParameterStore::Serialize prunes any parameter whose
	// access is not `Public` from the bag before writing, so cooked builds only
	// see Public parameters and runtime mutability is implicit (a parameter present
	// at runtime IS Public).
	USTRUCT(BlueprintType)
	struct FSubsonicParameterStore
	{
		GENERATED_BODY()

		// Returns true if the bag contains a property under SanitizedBagName.
		UE_API bool HasParameter(FName SanitizedBagName) const;

		// Removes the property stored under SanitizedBagName from the bag.
		UE_API void RemoveParameter(FName SanitizedBagName);

		UE_API void Reset();
		UE_API bool IsEmpty() const;

		UE_API const FInstancedPropertyBag& GetConstParameters() const;

#if WITH_EDITORONLY_DATA
		UE_API FInstancedPropertyBag& GetParameters();

		UE_API static FName GetParameterAccessPropertyName();
		UE_API static FName GetParametersPropertyName();

		// Returns the access level for the entry stored under the bag's sanitized
		// property name (FPropertyBagPropertyDesc::Name). Parameters not explicitly
		// tracked default to `Private`. Callers holding a user-authored parameter
		// name should pass it through FInstancedPropertyBag::SanitizePropertyName first.
		UE_API ESubsonicMemberAccess GetMemberAccess(FName SanitizedBagName) const;

		// Sets the access level for the entry stored under SanitizedBagName. No-ops
		// when the bag does not contain a property matching SanitizedBagName.
		UE_API void SetMemberAccess(FName SanitizedBagName, ESubsonicMemberAccess Access);

		// Iterates every parameter in the runtime bag, pairing each FPropertyBagPropertyDesc
		// with its ESubsonicMemberAccess looked up from the editor-only ParameterAccess
		// map (parameters without an entry default to `Private`).
		UE_API void ForEachParameter(TFunctionRef<void(const FPropertyBagPropertyDesc&, ESubsonicMemberAccess Access)> Func) const;
#endif // WITH_EDITORONLY_DATA

		// Overlay: each property in Other is added to this store, overriding any
		// existing value with the same name.
		UE_API void MergeFrom(const FSubsonicParameterStore& Other);

		// Returns the bag's property descriptor for SanitizedBagName, or nullptr if absent.
		UE_API const FPropertyBagPropertyDesc* FindPropertyDescByName(FName SanitizedBagName) const;

		// Sets a parameter by name from an arbitrary FProperty + value address.
		// Adds the property to the bag if it is not already present, using the
		// source property's type. Lets callers grow the bag as a sparse overlay
		// without having to pre-seed every slot. Leaves the bag unchanged when the
		// value cannot be written. Clear bSanitizeName only when Name is already a
		// bag key, since the bag stores and finds slots under sanitized names.
		UE_API EPropertyBagResult SetValue(FName Name, const FProperty* SourceProperty, const void* SourceContainerAddress, bool bSanitizeName = true);

		// Custom serializer. On cook saves, prunes any parameter from the runtime
		// `Parameters` bag whose ESubsonicMemberAccess is not `Public`, so cooked
		// builds only ship Public parameters. All other archives (in-editor save,
		// load, transient, duplication) fall back to default tagged-property
		// serialization.
		UE_API bool Serialize(FArchive& Ar);

	private:
		// Parameters available for modification via Blueprint, Verse, or native code
		// at runtime.  Also participates in edit-time binding propagation.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (
			IsPinTypeAccepted = "/Script/SubsonicEditor.SubsonicParameterBagSchema:IsPinTypeAccepted",
			PropertyBagSchemaClass = "/Script/SubsonicEditor.SubsonicParameterBagSchema"))
		FInstancedPropertyBag Parameters;

#if WITH_EDITORONLY_DATA
		// Per-parameter access level keyed by FInstancedPropertyBag's sanitized
		// property name (so an authored "My.Param" lands here as "My_Param", matching
		// FPropertyBagPropertyDesc::Name). Parameters absent from this map default
		// to `Private` (see GetMemberAccess). Private parameters are stripped
		// from `Parameters` at cook time by Serialize.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		TMap<FName, ESubsonicMemberAccess> ParameterAccess;
#endif // WITH_EDITORONLY_DATA
	};
} // namespace UE::Subsonic

template <>
struct TStructOpsTypeTraits<UE::Subsonic::FSubsonicParameterStore> : public TStructOpsTypeTraitsBase2<UE::Subsonic::FSubsonicParameterStore>
{
	enum
	{
		WithSerializer = true,
	};
};

#undef UE_API
