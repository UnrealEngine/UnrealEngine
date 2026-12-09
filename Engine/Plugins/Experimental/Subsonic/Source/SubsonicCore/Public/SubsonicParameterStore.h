// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "StructUtils/PropertyBag.h"

#include "SubsonicParameterStore.generated.h"

#define UE_API SUBSONICCORE_API


// Shared access level for Subsonic members (event-definition parameters, collection
// parameters, and events). Private parameters are pruned at cook, audio handles aside; a
// Private event ships but ExecuteEvent refuses to dispatch it.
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
	// Named parameter values, each Public or Private. A cooked build keeps only the Public ones.
	//~ A named, typed value set backed by FInstancedPropertyBag, with an editor-only access level
	//~ per name.
	//~
	//~ Sanitization is the trap. FInstancedPropertyBag stores every slot under
	//~ SanitizePropertyName(Name) -- an authored "My.Param" lands as "My_Param" -- and its lookups
	//~ do NOT sanitize. Every API here therefore takes an already-sanitized name, with one
	//~ exception: SetValue sanitizes for the caller by default, and takes bSanitizeName = false for
	//~ the case where the caller already holds a bag key. Binding map keys come off the bag's own
	//~ FProperty and are already sanitized, so bindings and descriptor lookups agree by
	//~ construction, while FSourceParameterInfo::ParameterName deliberately keeps the unsanitized
	//~ form because the MetaSound side expects it.
	//~
	//~ Access. A name absent from ParameterAccess reads as Private, and SetMemberAccess removes
	//~ rather than stores a Private entry, so the map only records non-default access. Serialize
	//~ prunes, on a cooking save, every name a cook does not keep (see IsKeptByCook): a Private one,
	//~ unless it is an audio handle, which a cook keeps whatever its access (see
	//~ SubsonicDataStoreHandle.h). It serializes MakeCookedCopy, leaving *this untouched. The runtime
	//~ contract that follows: a parameter present at runtime is Public or a handle, and there is no
	//~ runtime access check. An unmarked parameter vanishing from a packaged build is this rule, not a
	//~ bug. A Private parameter is therefore a constant of authoring: the editor seeds its value into
	//~ the properties bound to it. An event's own Private parameter shadows a collection parameter of
	//~ its name, and a cook re-keys the bindings it drives so that they read nothing (see
	//~ FSubsonicEvent::MakeCookedCopy). A binding to a collection's Private parameter reads a Public
	//~ parameter of its name in its place wherever one is in reach (see BindingUtils::FindBindingSource).
	//~ In the editor, where Private parameters remain, the runtime read passes over those of the
	//~ collection's levels and stops at the event's own (see FExecutorContext::FindBoundParameter), so
	//~ the editor plays what a cooked build plays. Data saved without editor-only data, as a cook saves
	//~ it, holds no access levels, so an editor build that loads it marks each of its parameters Public
	//~ rather than reading each as Private.
	//~
	//~ SetValue is a sparse-overlay write: it first reconciles the slot against the source property's
	//~ type -- growing the schema when the slot is absent, leaving a matching slot alone, retyping a
	//~ mismatched one and migrating the value only where the new type can hold it -- then dispatches
	//~ by FProperty subclass, copying an array or a set whole. Because that reconciliation runs
	//~ before the type dispatch, an unsupported type would strand an empty slot -- and an empty
	//~ slot still outranks whatever it was meant to overlay -- so a slot this call introduced is
	//~ withdrawn on a failed write. A pre-existing slot is not withdrawn, and keeps whichever type
	//~ the reconciliation left it with.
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

		// Whether a cook keeps the entry stored under SanitizedBagName: a Public parameter, or an audio handle, which a
		// cook keeps whatever its access (see SubsonicDataStoreHandle.h). False for a name the store does not hold.
		UE_API bool IsKeptByCook(FName SanitizedBagName) const;

		// Sets the access level for the entry stored under SanitizedBagName. No-ops
		// when the bag does not contain a property matching SanitizedBagName.
		UE_API void SetMemberAccess(FName SanitizedBagName, ESubsonicMemberAccess Access);

		// Iterates every parameter in the runtime bag, pairing each FPropertyBagPropertyDesc
		// with its ESubsonicMemberAccess looked up from the editor-only ParameterAccess
		// map (parameters without an entry default to `Private`).
		UE_API void ForEachParameter(TFunctionRef<void(const FPropertyBagPropertyDesc&, ESubsonicMemberAccess Access)> Func) const;

		// A copy holding only the entries a cook keeps (see IsKeptByCook), the store a cooking save serializes.
		UE_INTERNAL UE_API FSubsonicParameterStore MakeCookedCopy() const;

		// Remembers each parameter's name under its ID (FPropertyBagPropertyDesc::ID), which a rename in place keeps, so
		// FindRenamedParameter can later tell which parameter a name became. Run once the bindings name the parameters as
		// they stand (see FSubsonicEventCollectionDefinition::RemoveStaleBindings). A cache, so const, and never serialized
		// or transacted.
		UE_INTERNAL UE_API void RememberParameterNames() const;

		// The name now of the parameter RememberParameterNames last saw as OldName, while the bag holds it under another
		// name; None otherwise.
		UE_INTERNAL UE_API FName FindRenamedParameter(FName OldName) const;

		// Moves the access level of each parameter renamed since RememberParameterNames last ran from its old name to its new
		// one, since a rename in place keeps the parameter's ID but leaves its level under the old name, which would make a
		// renamed Public parameter Private. Run before RememberParameterNames takes the new names.
		UE_INTERNAL UE_API void MoveAccessToRenamedParameters();
#endif // WITH_EDITORONLY_DATA

		// Overlay: each property in Other is added to this store, overriding any
		// existing value with the same name.
		UE_API void MergeFrom(const FSubsonicParameterStore& Other);

		// The same overlay from a bare bag, whose property names are already bag keys. Access levels
		// are untouched, as above.
		UE_API void MergeFrom(const FInstancedPropertyBag& Other);

		// Returns the bag's property descriptor for SanitizedBagName, or nullptr if absent.
		UE_API const FPropertyBagPropertyDesc* FindPropertyDescByName(FName SanitizedBagName) const;

		// Sets a parameter by name from an arbitrary FProperty + value address.
		// Clear bSanitizeName only when Name is already a bag key, since the bag
		// stores and finds slots under sanitized names.
		UE_API EPropertyBagResult SetValue(FName Name, const FProperty* SourceProperty, const void* SourceContainerAddress, bool bSanitizeName = true);

		// Custom serializer. On cook saves, prunes any parameter from the runtime
		// `Parameters` bag whose ESubsonicMemberAccess is not `Public`, so cooked
		// builds only ship Public parameters. On loads of data saved without
		// editor-only data, marks each parameter loaded Public. All other archives
		// (in-editor save, load, transient, duplication) fall back to default
		// tagged-property serialization.
		UE_API bool Serialize(FArchive& Ar);

	private:
		// Parameters available for modification via Blueprint, Verse, or native code
		// at runtime.  Also participates in edit-time binding propagation.
		UPROPERTY(EditAnywhere, Category = "Parameters", meta = (
			IsPinTypeAccepted = "/Script/SubsonicEditor.SubsonicParameterBagSchema:IsPinTypeAccepted",
			PropertyBagSchemaClass = "/Script/SubsonicEditor.SubsonicParameterBagSchema"))
		FInstancedPropertyBag Parameters;

#if WITH_EDITORONLY_DATA
		// Each parameter's access level. A parameter not listed is Private, and a cook removes Private parameters other
		// than audio handles.
		//~ Keyed by FInstancedPropertyBag's sanitized property name (so an authored "My.Param" lands here as
		//~ "My_Param", matching FPropertyBagPropertyDesc::Name). Parameters absent from this map default to `Private`
		//~ (see GetMemberAccess). Serialize strips the entries a cook does not keep from `Parameters` at cook time.
		UPROPERTY(EditAnywhere, Category = "Parameters")
		TMap<FName, ESubsonicMemberAccess> ParameterAccess;

		// Each parameter's name under its ID, as RememberParameterNames last saw them.
		mutable TMap<FGuid, FName> RememberedNames;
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
