// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Serialization/StructuredArchive.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UObject/ObjectMacros.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/StructOpsTypeTraits.h"

#include <atomic>

#include "UAFSubTreeInput.generated.h"

#define UE_API UAFANIMNODE_API

class FArchive;
class FOutputDevice;
class FReferenceCollector;
struct FPropertyTag;

/**
 * A FUAFAnimNodeDescEx that copies of this struct share.
 * A copy copies the pointer, not the node tree.
 * Code that changes the node sets a new node, so a running instance never sees its node change.
 * Two paths write the node in place: MakeUniqueForEdit, after it unshares the node, and an archive that replaces object references.
 * The struct serializes and exports as the FUAFAnimNodeDescEx it holds, and it loads data saved as a plain FUAFAnimNodeDescEx.
 */
USTRUCT(DisplayName = "UAF Shared Anim Node")
struct FUAFSharedAnimNodeDescEx
{
	GENERATED_BODY()

	/**
	 * Returns the node, or an empty node when none is set.
	 * The reference stays valid until this struct's node is next replaced.
	 * Copy the struct to keep the node alive for longer.
	 */
	[[nodiscard]] UE_API const UE::UAF::FUAFAnimNodeDescEx& Get() const;

	/**
	 * Returns the shared node, or null when none is set.
	 * The returned pointer holds a reference, so a caller that keeps it makes the node shared.
	 */
	[[nodiscard]] TSharedPtr<const UE::UAF::FUAFAnimNodeDescEx> GetShared() const
	{
		return Node.IsValid() ? TSharedPtr<const UE::UAF::FUAFAnimNodeDescEx>(Node, &Node->Desc) : nullptr;
	}

	/** Returns whether a node is set, even an empty one. */
	[[nodiscard]] bool IsSet() const
	{
		return Node.IsValid();
	}

	/** Returns whether the node is set and holds a baked node to instance. */
	[[nodiscard]] bool IsValid() const
	{
		return Node.IsValid() && Node->Desc.IsValid();
	}

	/** Replaces the node with InDesc. */
	void Set(UE::UAF::FUAFAnimNodeDescEx&& InDesc)
	{
		Node = MakeShared<FNode>(MoveTemp(InDesc));
	}

#if WITH_EDITOR
	/**
	 * Returns the node for editing in place.
	 * The struct first copies a node that another struct or a running instance holds, and allocates a node when none is set.
	 * Call this function only on the game thread, right before a write, on a struct that nothing reads concurrently.
	 */
	UE_API UE::UAF::FUAFAnimNodeDescEx& MakeUniqueForEdit();
#endif

	// StructOps API
	bool Serialize(FArchive& Ar);
	bool SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot);
	bool Identical(const FUAFSharedAnimNodeDescEx* Other, uint32 PortFlags) const;
	bool ExportTextItem(FString& ValueStr, const FUAFSharedAnimNodeDescEx& DefaultValue, UObject* Parent, int32 PortFlags, UObject* ExportRootScope) const;
	bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
	void AddStructReferencedObjects(FReferenceCollector& Collector);
	void GetPreloadDependencies(TArray<UObject*>& OutDeps);
	EPropertyVisitorControlFlow Visit(FPropertyVisitorContext& Context, const TFunctionRef<EPropertyVisitorControlFlow(const FPropertyVisitorContext&)> InFunc) const;
	void* ResolveVisitedPathInfo(const FPropertyVisitorInfo& Info) const;

private:
	// The node that copies of the struct share, and the GC pass that last collected the node's references.
	struct FNode
	{
		FNode() = default;

		explicit FNode(UE::UAF::FUAFAnimNodeDescEx&& InDesc)
			: Desc(MoveTemp(InDesc))
		{
		}

		explicit FNode(const UE::UAF::FUAFAnimNodeDescEx& InDesc)
			: Desc(InDesc)
		{
		}

		UE::UAF::FUAFAnimNodeDescEx Desc;

		// Parallel GC workers can reach the node through several copies in one pass.
		// Only the first one to swap in the pass index collects the references, as FSharedStruct does.
		mutable std::atomic<uint32> LastGCPassIndex = 0;
	};

	// Serialization, GC and visitors take a non-const pointer.
	// Only MakeUniqueForEdit, after it unshares the node, and an archive that replaces object references write through that pointer.
	UE::UAF::FUAFAnimNodeDescEx* GetMutableDesc() const
	{
		return const_cast<UE::UAF::FUAFAnimNodeDescEx*>(&Node->Desc);
	}

	// Null when no node is set.
	TSharedPtr<const FNode> Node;
};

template<>
struct TStructOpsTypeTraits<FUAFSharedAnimNodeDescEx> : TStructOpsTypeTraitsBase2<FUAFSharedAnimNodeDescEx>
{
	enum
	{
		WithSerializer = true,
		WithStructuredSerializeFromMismatchedTag = true,
		WithIdentical = true,
		WithExportTextItem = true,
		WithImportTextItem = true,
		WithAddStructReferencedObjects = true,
		WithGetPreloadDependencies = true,
		WithVisitor = true,
		// A copy shares the node, so no TObjectPtr assignment marks the node's objects for an incremental reachability analysis.
		WithCopyGCBarrier = true,
	};
};

namespace UE::UAF
{
	/**
	 * The type of a sub tree input.
	 * A sub tree input is a Parameter variable that holds a node for the asset to play, e.g. through a Sub Tree Input node.
	 * An anim tree graph authors a sub tree input as a pose input pin on the node that plays the asset.
	 * The graph compiles the node linked to that pin into the parameter.
	 * This type wraps the node so that only variables declared as sub tree inputs become pose pins.
	 * Copies share the node, so the asset's constant, the variable and the Sub Tree Input node hold one node tree.
	 */
	USTRUCT(BlueprintType, DisplayName = "UAF Sub Tree Input")
	struct FUAFSubTreeInput
	{
		GENERATED_BODY()

		/**
		 * Returns the node to play, or an empty node when none is set.
		 * The reference stays valid until this struct's node is next replaced.
		 */
		[[nodiscard]] const FUAFAnimNodeDescEx& GetSubTree() const
		{
			return SubTree.Get();
		}

		/** Returns the shared node to play, or null when none is set. */
		[[nodiscard]] TSharedPtr<const FUAFAnimNodeDescEx> GetSharedSubTree() const
		{
			return SubTree.GetShared();
		}

		/** Returns whether the node to play is set and holds a baked node. */
		[[nodiscard]] bool HasSubTree() const
		{
			return SubTree.IsValid();
		}

		/** Replaces the node to play with InSubTree. */
		void SetSubTree(FUAFAnimNodeDescEx&& InSubTree)
		{
			SubTree.Set(MoveTemp(InSubTree));
		}

		/**
		 * Returns whether the host's parameter bindings wrote this value into the variable.
		 * Then the host authored SubTree, so a Sub Tree Input node resolves the bindings of SubTree against the host's variables.
		 * Returns false for the asset's own default, which resolves against the asset's variables.
		 */
		bool IsSuppliedByHost() const
		{
			return bSuppliedByHost;
		}

	private:
		// Only the bindings that apply the value can mark it, because the mark changes which variables a Sub Tree Input node reads.
		friend struct FAssetParameterBindingsInstance;

		/** The node to play. */
		UPROPERTY(EditAnywhere, Category = "Sub Tree")
		FUAFSharedAnimNodeDescEx SubTree;

		// Not serialized: FAssetParameterBindingsInstance sets it each time it applies the value.
		bool bSuppliedByHost = false;
	};
}

template<>
struct TStructOpsTypeTraits<UE::UAF::FUAFSubTreeInput> : TStructOpsTypeTraitsBase2<UE::UAF::FUAFSubTreeInput>
{
	enum
	{
		// CopyScriptStruct checks only the copied struct's own trait, and runtime copies copy FUAFSubTreeInput as a whole.
		WithCopyGCBarrier = true,
	};
};

#undef UE_API
