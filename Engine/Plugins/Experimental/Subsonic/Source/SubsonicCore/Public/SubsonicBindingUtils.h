// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Delegates/DelegateBase.h"
#include "Delegates/DelegateCombinations.h"
#include "SubsonicHandles.h"
#include "Templates/Casts.h"
#include "Templates/IsTObjectPtr.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include <type_traits>


#define UE_API SUBSONICCORE_API

namespace UE::Subsonic::Core
{
	/**
	 * Utilities backing property binding: the wiring that lets a named parameter-store entry
	 * drive an action UPROPERTY in place of the value authored on the action.
	 *
	 * The bindings themselves live on the action, in FSubsonicEventActionBase::Bindings. This
	 * namespace supplies what every consumer of that map needs: a way to address a property, a way
	 * to decide whether a parameter may drive it, and a way to detect when the pairing has rotted.
	 *
	 * Addressing. A binding target is a dot- and bracket-qualified path anchored at the first
	 * segment owned by an action -- "Volume", "Context.Sound", "Modifiers[0].Sound". MakePathName
	 * joins the segments with '.' and nothing else, so a "[N]" index arrives already baked into the
	 * segment the caller passes. ResolvePropertyByPath is the only supported way to resolve a path.
	 *
	 * Type gates. Three checks of increasing strictness that deliberately disagree, and most
	 * parameter bugs trace to the gaps between the three. ArePropertiesBindingCompatible decides
	 * what may bind; CopyCompatibleValue performs the conversions that check admits;
	 * IsPropertyCompatibleWithType decides what may be read back through a raw pointer. Each
	 * declaration states its own rules. The one rule spanning all three: int32 <-> int64 is
	 * admitted nowhere, so a parameter and a property differing only in integer width never bind.
	 *
	 * Staleness. A parameter can be renamed, retyped, or deleted while bindings still reference
	 * the old name or type, so a binding is a claim to revalidate rather than a settled pairing.
	 * The editor-only section at the end of this namespace detects the breakage and prompts for a
	 * response; FSubsonicEventCollectionDefinition::RemoveStaleBindings applies it.
	 */
	namespace BindingUtils
	{
		// Returns true when a value typed as FromBag can be assigned into ToAction. Accepts:
		//   * exact-type match (FProperty::SameType),
		//   * FObjectPropertyBase widening (BagObj->PropertyClass IsChildOf ActionObj->PropertyClass),
		//   * FFloatProperty <-> FDoubleProperty in either direction (a real-valued conversion happens
		//     at copy time; see CopyCompatibleValue).
		// Does not currently handle inner-type variance for container properties (TArray, etc.).
		// Callers must use CopyCompatibleValue (not raw FProperty::CopyCompleteValue) when types may
		// differ, since CopyCompleteValue is a strict, size-based memcpy.
		UE_INTERNAL UE_API bool ArePropertiesBindingCompatible(const FProperty* FromBag, const FProperty* ToAction);

		// Copies the value at FromAddr (typed as FromProp) into ToAddr (typed as ToProp), applying
		// a narrowing/widening conversion when the types differ but binding compatibility allows it.
		// Supported pairs match ArePropertiesBindingCompatible:
		//   * exact-type match  -> ToProp->CopyCompleteValue(ToAddr, FromAddr),
		//   * FObjectPropertyBase widening -> CopyCompleteValue (pointer copy is type-stable),
		//   * FFloatProperty <-> FDoubleProperty -> read via the source's typed getter, cast, write
		//     via the destination's typed setter.
		// Returns false if the property pair isn't supported. Centralises the conversion semantics so
		// the runtime overlay and the editor's bind-time seed apply identical rules.
		UE_INTERNAL UE_API bool CopyCompatibleValue(const FProperty* FromProp, const void* FromAddr, const FProperty* ToProp, void* ToAddr);

		// Compile-time type compatibility check used by FSubsonicEventActionBase::GetParameter to verify
		// a runtime FProperty matches a requested template DataType. Mirrors the SetValue dispatch in
		// FSubsonicParameterStore plus the object-subclass fallback from ArePropertiesBindingCompatible:
		//   * fundamental types (bool/uint8/int32/int64/float/double/FName/FString) match exactly,
		//     and bool additionally requires a native bool rather than a bitfield,
		//   * TObjectPtr<T> / T* match an FObjectProperty whose PropertyClass IsChildOf T,
		//   * USTRUCT T matches an FStructProperty whose Struct == T::StaticStruct(),
		//   * unsupported DataTypes fail at compile time via static_assert.
		// This check is the gate for GetParameter's direct pointer return -- by contract a `const T*`
		// must point into actual T-typed memory. Cross-width matches (e.g. FFloatProperty against
		// DataType=double) are intentionally rejected. CopyCompatibleValue is the only converting
		// path, and FSubsonicEventActionBase::ResolveParameter reaches it only for bindings nested
		// inside a USTRUCT DataType.
		template <typename DataType>
		bool IsPropertyCompatibleWithType(const FProperty* Property)
		{
			if (!Property)
			{
				return false;
			}

			if constexpr (std::is_same_v<DataType, bool>)
			{
				// A bitfield FBoolProperty's value address is the byte holding the bit rather than a
				// bool object, so only a native bool can be read back through a `const bool*`.
				const FBoolProperty* BoolProperty = CastField<FBoolProperty>(Property);
				return BoolProperty != nullptr && BoolProperty->IsNativeBool();
			}
			else if constexpr (std::is_same_v<DataType, uint8>)
			{
				return CastField<FByteProperty>(Property) != nullptr;
			}
			else if constexpr (std::is_same_v<DataType, int32>)
			{
				return CastField<FIntProperty>(Property) != nullptr;
			}
			else if constexpr (std::is_same_v<DataType, int64>)
			{
				return CastField<FInt64Property>(Property) != nullptr;
			}
			else if constexpr (std::is_same_v<DataType, float>)
			{
				return CastField<FFloatProperty>(Property) != nullptr;
			}
			else if constexpr (std::is_same_v<DataType, double>)
			{
				return CastField<FDoubleProperty>(Property) != nullptr;
			}
			else if constexpr (std::is_same_v<DataType, FName>)
			{
				return CastField<FNameProperty>(Property) != nullptr;
			}
			else if constexpr (std::is_same_v<DataType, FString>)
			{
				return CastField<FStrProperty>(Property) != nullptr;
			}
			else if constexpr (TIsTObjectPtr<DataType>::Value)
			{
				using ElementType = typename DataType::ElementType;
				const FObjectProperty* ObjectProp = CastField<FObjectProperty>(Property);
				return ObjectProp != nullptr
					&& ObjectProp->PropertyClass != nullptr
					&& ObjectProp->PropertyClass->IsChildOf(ElementType::StaticClass());
			}
			else if constexpr (std::is_pointer_v<DataType>
				&& std::is_base_of_v<UObject, std::remove_pointer_t<DataType>>)
			{
				using ElementType = std::remove_pointer_t<DataType>;
				const FObjectProperty* ObjectProp = CastField<FObjectProperty>(Property);
				return ObjectProp != nullptr
					&& ObjectProp->PropertyClass != nullptr
					&& ObjectProp->PropertyClass->IsChildOf(ElementType::StaticClass());
			}
			else if constexpr (requires { DataType::StaticStruct(); })
			{
				const FStructProperty* StructProp = CastField<FStructProperty>(Property);
				return StructProp != nullptr && StructProp->Struct == DataType::StaticStruct();
			}
			else
			{
				static_assert(sizeof(DataType) == 0,
					"IsPropertyCompatibleWithType: unsupported DataType. Supported: bool, uint8, int32, int64, "
					"float, double, FName, FString, TObjectPtr<T>, T* (T derived from UObject), and USTRUCT types.");
				return false;
			}
		}

		// Result of resolving a property name against a reflected container. Property is the
		// FProperty whose type determines compatibility; ValueAddress is the field's memory
		// (already at the value offset). Both fields are null when no match was found.
		struct FResolvedActionProperty
		{
			const FProperty* Property = nullptr;
			const void* ValueAddress = nullptr;
		};

		// Joins the given FName segments with '.' separators into a single FName suitable
		// for ResolvePropertyByPath / FSubsonicEventActionBase::GetParameter. Empty input
		// returns NAME_None; a single segment is returned unchanged.
		// Intended use: cache the result in a callsite-local static so the joined name is
		// interned once and subsequent lookups are direct.
		UE_INTERNAL UE_API FName MakePathName(TConstArrayView<FName> Segments);

		// Resolves a property by an explicit path against an arbitrary reflected container, and is the
		// only supported resolver for a binding path.
		//
		// Segments are separated by '.', and each names a UPROPERTY at the current container. A
		// non-final segment must be an FStructProperty, into which the walk descends. A "[N]" suffix
		// requires an FArrayProperty and a bounds-checked index, and the walk continues into that
		// element, unwrapping an FInstancedStruct element to its concrete struct. A non-final segment
		// landing on an FInstancedPropertyBag makes the next segment a bag entry lookup, which
		// continues into the entry's struct value memory when segments remain.
		//
		// A name carrying no '.' or "[N]" resolves only against the top-level owning struct -- no
		// depth-first search, no bag descent -- so every path reaches exactly one location.
		//
		// Examples:
		//   "Volume"                          -> direct UPROPERTY on the owning struct.
		//   "Context.Sound"                   -> Sound UPROPERTY on the FGeneratorSourceContext field.
		//   "Context.SourceParameters.Volume" -> Volume bag entry inside the SourceParameters bag.
		//   "Bag.Velocity.X"                  -> X field of the FVector bag entry "Velocity".
		//   "Modifiers[0].Sound"              -> Sound on that element alone, not all elements.
		//
		// Resolving a path any other way is not merely a shortcut. A resolver treating a whole path as
		// one literal name cannot see a '.' or "[N]", so every path-shaped binding reads as
		// unresolvable, and the staleness pass then prunes valid bindings -- silently, since load prunes
		// without a dialog.
		UE_INTERNAL UE_API FResolvedActionProperty ResolvePropertyByPath(const void* ContainerPtr, const UScriptStruct* OwningStruct, FName PropertyName);

#if WITH_EDITOR
		// Response returned by OnStaleBindingsDetected to indicate whether to remove all stale
		// bindings (proceeding with the parameter structural change), revert the change, or rebind
		// stale bindings to a renamed parameter (where applicable).
		enum class EStaleBindingResponse : uint8
		{
			RemoveBindings,
			Revert,
			Rebind
		};

		// Represents minimal information required to locate a stale binding entry.
		struct FStalePropertyHandle
		{
			// Action containing stale binding.
			FActionHandle Action;

			// Name of property on action that is stale
			FName Property;
		};

		// Map of stale parameter name to action pointing to stale property
		using FStaleBindingsMap = TMap<FName, TArray<FStalePropertyHandle>>;

		// Fired when a structural parameter change (type or name change) creates stale editor bindings.
		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnStaleBindingsDetected, const FStaleBindingsMap&, EStaleBindingResponse&);

		// For a stale parameter name, finds a likely rename candidate in the current bags: a parameter
		// that no binding anywhere in the collection already references, and whose type is compatible
		// with every action property StaleEntries names. StaleEntries is what FindStaleBindings
		// collected for OldParamName, and supplies those properties, so a set whose entries resolve to
		// no reflected property yields no candidate at all.
		// Returns NAME_None if no unique candidate is found.
		UE_INTERNAL UE_API FName FindRenameCandidate(const FSubsonicEventCollectionDefinition& Definition, FName OldParamName, const TArray<FStalePropertyHandle>& StaleEntries);

		// Returns a map of parameter name to the stale binding entries referencing that name. A binding
		// is stale when its parameter name resolves nowhere, when its path no longer resolves, or when
		// the two properties are no longer binding-compatible. Event-definition parameters are checked
		// first, then the effective collection parameters, so a binding to an inherited parameter is not
		// flagged; the leftmost ancestor wins among those.
		UE_INTERNAL UE_API TMap<FName, TArray<FStalePropertyHandle>> FindStaleBindings(const FSubsonicEventCollectionDefinition& Definition, const FCollectionHandle& ParentHandle);

		// Prompts the user to handle stale bindings caused by a parameter rename or removal.
		// Detects rename candidates and shows either a 3-option (rename/remove/revert) or 2-option
		// (remove/revert) dialog. Sets OutResponse accordingly. Reserved for a collection's own
		// structural parameter edit. Undo, load, and any cross-collection cascade prune silently
		// instead, because no user gesture drives those.
		UE_INTERNAL UE_API void PromptForStaleBindings(const FSubsonicEventCollectionDefinition& Definition, const FStaleBindingsMap& StaleBindings, EStaleBindingResponse& OutResponse);
#endif // WITH_EDITOR
	} // namespace BindingUtils
} // namespace UE::Subsonic::Core

#undef UE_API // SUBSONICCORE_API
