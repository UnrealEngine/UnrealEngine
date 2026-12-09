// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UAF/AnimNodeCore/UAFAssetParameterBindings.h"
#include "UAF/AnimNodeCore/UAFScopedTypeId.h"

#define UE_API UAFANIMNODE_API

struct FUAFAssetInstance;

namespace UE::UAF
{
	class FUAFAnimGraphUpdateContext;

	/**
	 * FAssetParameterOverrideScope
	 *
	 * Carries override values for the Parameter variables of the nearest node below it that instances an asset.
	 * That node is an Anim Tree, State Tree or Layer Stack node, and an Asset Player, a Chooser or an Anim Tree node can build it.
	 *
	 * An Asset Parameter Override node with entries pushes it around the build of its child and during its update.
	 * A node that instances an asset reads it through FAssetParameterSource, and then pushes its own barrier.
	 * So the trees that the overridden asset nests keep their own values.
	 *
	 * A scope with no bindings is a barrier, because the context does not accept a null scoped type.
	 * Modifier Input and Sub Tree Input nodes also push barriers around inputs that were authored outside their tree.
	 *
	 * FAssetParameterOverrideScope is not a USTRUCT.
	 * Bindings point at the desc of the override node, and SourceVariablesOwner at the variables owner that encloses that node.
	 * Both outlive every node that the override node builds.
	 */
	struct FAssetParameterOverrideScope
	{
		static constexpr FUAFScopedTypeId TypeId = FUAFScopedTypeId::MakeFromString(TEXT("FAssetParameterOverrideScope"));

		/** Returns true when this scope overrides nothing, and hides any scope further out. */
		[[nodiscard]] bool IsBarrier() const
		{
			return Bindings == nullptr;
		}

		/** The override bindings, or null for a barrier. */
		const FUAFAssetParameterBindings* Bindings = nullptr;

		/**
		 * The instance that the override bindings resolve against: the variables owner that encloses the override node.
		 * A Modifier Input or Sub Tree Input node between the override node and the asset can push another variables owner.
		 * The bindings must still resolve where they were authored.
		 */
		FUAFAssetInstance* SourceVariablesOwner = nullptr;
	};

	/**
	 * FAssetParameterSource
	 *
	 * Applies parameter values to the instance of the asset that a node instances.
	 * Each Parameter variable takes the entry of the nearest Asset Parameter Override above the node when that entry matches its name and type.
	 * Otherwise the variable takes the node's own entry, if one exists.
	 *
	 * The owning node pushes GetBarrier around the build of its asset, and from its PreUpdate to its PostUpdate.
	 * So an override never reaches past an asset boundary.
	 */
	class FAssetParameterSource
	{
	public:
		/**
		 * Selects the entries and writes each of them into InTarget once, constants included.
		 * Call it before the owning node pushes its own variables owner and barrier.
		 * The own entries resolve against the enclosing variables owner, and the nearest override must be visible.
		 * With no override above the node, only the own entries apply, and with null InOwnBindings, only the override applies.
		 * @param	InOwnBindings		The node's own bindings, or null when it has none.
		 *								They must outlive this object.
		 * @param	InTarget			The instance of the asset that receives the values.
		 */
		UE_API void Initialize(FUAFAnimGraphUpdateContext& Context, const FUAFAssetParameterBindings* InOwnBindings, FUAFAssetInstance& InTarget);

		/** Applies no bindings until the next Initialize. */
		UE_API void Reset();

		/**
		 * Re-evaluates the bound entries into InTarget.
		 * Call it in PreUpdate before the owning node pushes its own variables owner and barrier.
		 */
		UE_API void Update(FUAFAnimGraphUpdateContext& Context, FUAFAssetInstance& InTarget) const;

		/** Returns the barrier that the owning node pushes. */
		[[nodiscard]] FAssetParameterOverrideScope* GetBarrier()
		{
			return &Barrier;
		}

	private:
		// Applies the node's own bindings, except for the variables that OverrideInstance writes.
		// The own bindings resolve against the enclosing variables owner.
		FAssetParameterBindingsInstance OwnInstance;

		// Applies the bindings of Override.
		// The override bindings resolve against the variables owner of the override node.
		FAssetParameterBindingsInstance OverrideInstance;

		// The scope of the override that applies, or null when there is none.
		// An override node owns the scope and is an ancestor of the owning node, so it outlives the owning node.
		const FAssetParameterOverrideScope* Override = nullptr;

		FAssetParameterOverrideScope Barrier;
	};
}

#undef UE_API
