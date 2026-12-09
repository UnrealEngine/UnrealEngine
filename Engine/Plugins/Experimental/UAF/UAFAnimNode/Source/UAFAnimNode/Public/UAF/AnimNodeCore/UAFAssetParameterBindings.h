// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BindableValue/UAFBindableUtils.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "UAFAssetParameterBindings.generated.h"

#define UE_API UAFANIMNODE_API

class UUAFRigVMAsset;
struct FBindableStruct;
struct FUAFAssetInstance;

namespace UE::UAF
{
	struct FUAFAnimNodeDesc;
	struct FUAFAnimNodeDescEx;
}

/**
 * Bindable inputs for the Parameter-scope variables of an asset that an anim node instances, such as an Anim Tree.
 * The bag holds one bindable (FBindableFloat, FBindableEnum etc.) per Parameter variable, named after the variable.
 * An entry's constant is a copy of the variable's default, taken when Refresh creates the entry or the variable changes type.
 * Later edits to the variable's default do not reach the entry, and every instance applies the entry's constant over the default.
 * A sub tree input's entry starts with an empty sub tree instead, and an empty sub tree leaves the asset's own default in place.
 */
USTRUCT()
struct FUAFAssetParameterBindings
{
	GENERATED_BODY()

#if WITH_EDITOR
	/**
	 * Rebuilds the bag to match InAsset's Parameter variables, in the asset's order.
	 * Entries whose variable still exists with the same type keep their binding and constant.
	 * New entries take the variable's default as their constant, and a new sub tree input takes an empty sub tree.
	 * Entries whose variable changed to another enum, struct or object class also take that initial constant, and lose their binding.
	 * @param	InAsset				The asset whose Parameter variables to mirror. Null clears the bag.
	 * @param	OutDroppedBindings	If set, receives the names of the entries that had a binding and lost it.
	 * @return true if the bag changed.
	 */
	UE_API bool Refresh(const UUAFRigVMAsset* InAsset, TArray<FName>* OutDroppedBindings = nullptr);

	/**
	 * Returns the entry that Refresh gives a new Parameter variable: a bindable of the variable's type with its initial constant, and no binding.
	 * The initial constant is the variable's default, or an empty sub tree for a sub tree input.
	 * Reset to Default on an entry gives this value.
	 * @param	InAsset		The asset that declares the variable.
	 * @param	InName		The name of the variable and of its entry.
	 * @return The entry, or an empty struct when InAsset is null or has no Parameter variable InName that a bindable can hold.
	 */
	[[nodiscard]] static UE_API TInstancedStruct<FBindableValueBase> MakeDefaultEntry(const UUAFRigVMAsset* InAsset, FName InName);

	/**
	 * Returns whether the entry named InName is a sub tree input.
	 * A sub tree input is an entry for a Parameter variable of exactly type FUAFSubTreeInput, which holds a node to instance.
	 * An anim tree graph authors sub tree inputs as pose input pins rather than as properties.
	 * Returns false when there is no entry named InName.
	 */
	[[nodiscard]] UE_API bool IsSubTreeInput(FName InName) const;

	/** Gets the names of the sub tree inputs in OutNames, in the order of the bag. Resets OutNames first. */
	UE_API void GetSubTreeInputNames(TArray<FName>& OutNames) const;

	/**
	 * Returns the sub tree that a sub tree input's constant holds, as stored: its base, modifiers and baked node.
	 * Get() on the sub tree gives the baked node by reference, so reading the node copies nothing.
	 * @return The sub tree, or nullptr if there is no such sub tree input. The pointer is valid until the bag changes.
	 */
	[[nodiscard]] UE_API const UE::UAF::FUAFAnimNodeDescEx* FindSubTree(FName InName) const;

	/**
	 * Sets the node that a sub tree input's constant holds, baked into a sub tree with no modifiers.
	 * An invalid desc sets an empty sub tree.
	 * Also clears the entry's binding, because a binding would win over the constant at runtime.
	 * @return false if there is no such sub tree input.
	 */
	UE_API bool SetSubTreeInput(FName InName, const TInstancedStruct<UE::UAF::FUAFAnimNodeDesc>& InPose);

	/**
	 * Sets the sub tree that a sub tree input's constant holds, as given, baked or not.
	 * Also clears the entry's binding, as SetSubTreeInput does.
	 * @return false if there is no such sub tree input.
	 */
	UE_API bool SetSubTree(FName InName, const UE::UAF::FUAFAnimNodeDescEx& InSubTree);

	/** Clears the constant and the binding of every sub tree input. */
	UE_API void ResetSubTreeInputs();
#endif

	/** The details customization shows these entries directly under the owning property's row. */
	UPROPERTY(EditAnywhere, Category = Parameters, meta = (FixedLayout))
	FInstancedPropertyBag Bindings;

#if WITH_EDITOR
private:
	// True if InDesc, an entry of Bindings, is a sub tree input.
	bool IsSubTreeInputEntry(const FPropertyBagPropertyDesc& InDesc) const;

	// The bindable of the sub tree input InName, or nullptr if there is no such sub tree input.
	FBindableStruct* FindSubTreeInputEntry(FName InName) const;
#endif
};

namespace UE::UAF
{
	/** Applies FUAFAssetParameterBindings to the instance created from the asset they mirror. */
	struct FAssetParameterBindingsInstance
	{
		/**
		 * Writes every binding into InTarget once, constants included.
		 * Skips entries whose variable is missing, no longer Parameter-scoped, or of a different type, so bindings saved against an older version of the asset are safe to apply.
		 * Skips a sub tree input whose constant holds an empty sub tree and that has no binding, so the variable keeps the asset's default.
		 * Applies a sub tree input only here, never in Update, and marks the variable's value as supplied by the host.
		 * Applies nothing when InTarget has no asset or the bag is empty.
		 * @param	InBindings			The bindings to apply. Must outlive this object.
		 * @param	InTarget			The instance that receives the values.
		 *								Its asset need not be the one the bindings mirror, because entries match its Parameter variables by name and type.
		 * @param	InSource			The instance that bindings resolve against, where the bindings were authored.
		 *								May be null, in which case each entry applies its constant.
		 * @param	InSkippedVariableIndices	The indices, in the variable layout of InTarget's asset, of the variables that this instance never writes.
		 *										Another source, such as an Asset Parameter Override, supplies them.
		 * @param	OutAppliedVariableIndices	If set, receives the index, in the variable layout of InTarget's asset, of each variable that this instance writes.
		 *										Initialize empties it first.
		 */
		UE_API void Initialize(const FUAFAssetParameterBindings& InBindings, FUAFAssetInstance& InTarget, FUAFAssetInstance* InSource,
			TConstArrayView<int32> InSkippedVariableIndices = {}, TArray<int32>* OutAppliedVariableIndices = nullptr);

		/**
		 * Re-evaluates the bound (non-constant) entries into InTarget.
		 * Does nothing after an editor refresh changes the bag layout, until Initialize runs again.
		 * @param	InTarget			The instance that receives the values.
		 * @param	InSource			The instance that bindings resolve against. May be null.
		 */
		UE_API void Update(FUAFAssetInstance& InTarget, FUAFAssetInstance* InSource) const;

	private:
		struct FBoundEntry
		{
			// The bindable's property in the bindings bag.
			const FProperty* BindableProperty = nullptr;

			// The evaluator for the bindable's struct type.
			BindableValue::FEvaluateBindableFn Evaluator = nullptr;
		};

		// Evaluates each of InEntries into the variable at the same position in InVariableIndices.
		static void Apply(const uint8* InBindingsMemory, TConstArrayView<FBoundEntry> InEntries, TConstArrayView<int32> InVariableIndices, FUAFAssetInstance& InTarget,
			FUAFAssetInstance* InSource);

		const FInstancedPropertyBag* Bindings = nullptr;

		// The bag layout that BoundEntries was built against.
		// Weak, because a collected bag's address can be reused by a bag with another layout.
		TWeakObjectPtr<const UPropertyBag> BindingsStruct;

		TArray<FBoundEntry> BoundEntries;

		// The index of each bound entry's variable in the asset's variable layout, in BoundEntries order.
		TArray<int32> BoundVariableIndices;
	};
}

#undef UE_API
