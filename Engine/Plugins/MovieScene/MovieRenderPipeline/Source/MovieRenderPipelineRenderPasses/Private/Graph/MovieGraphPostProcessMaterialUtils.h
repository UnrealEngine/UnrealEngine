// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"
#include "Templates/FunctionFwd.h"
#include "UObject/NameTypes.h"

class FArrayProperty;
class FBoolProperty;
class FProperty;
class UMovieGraphImagePassBaseNode;
struct FMovieGraphEvaluationContext;
struct FMovieGraphPropertyInfo;
struct FMoviePipelinePostProcessPass;
struct FPropertyChangedEvent;

namespace UE::MovieGraph::Private
{
	/**
	 * Handles the additional post-process material passes of an image pass node: the pins for the properties of each pass, and adding
	 * the passes of a node to the passes of the nodes upstream of it when a graph is flattened. UMovieGraphImagePassBaseNode calls
	 * these from the functions that it overrides, and they use what the node keeps for them.
	 */
	struct FPostProcessMaterialUtils
	{
		/**
		 * Adds the properties of InNode's passes that can be promoted to a pin to InOutPropertyInfo. They live in an array, so
		 * UMovieGraphNode::GetOverrideablePropertyInfo() does not find them.
		 */
		static void AppendOverrideablePropertyInfo(const UMovieGraphImagePassBaseNode& InNode, TArray<FMovieGraphPropertyInfo>& InOutPropertyInfo);

		/**
		 * Gets the value that a pass property of InNode has, to be the default value of the variable that it is promoted to. Returns
		 * false if InPropertyInfo is not a pass property of InNode.
		 */
		static bool GetPromotionDefaultValue(const UMovieGraphImagePassBaseNode& InNode, const FMovieGraphPropertyInfo& InPropertyInfo, FString& OutSerializedValue);

		/**
		 * Collects the entries that InNode contributes when a graph is flattened, on the node that it is merged into. Does nothing if
		 * a node downstream of InNode has already replaced the passes from upstream nodes.
		 */
		static void CollectEntriesForFlattening(const UMovieGraphImagePassBaseNode& InNode, UMovieGraphImagePassBaseNode& InFlattenedNode, const FMovieGraphEvaluationContext& InEvaluationContext);

		/** Builds the passes of a flattened node from the entries that were collected on it. */
		static void BuildFlattenedPasses(UMovieGraphImagePassBaseNode& InFlattenedNode);

		/** Resolves pass names and, when nodes contributed entries, merges them using their resolved output names. */
		static void ResolvePassNames(UMovieGraphImagePassBaseNode& InFlattenedNode, TFunctionRef<void(FString&)> InResolveFunc);

		/**
		 * Gets the pin name for the property named InPropertyName of the pass named InPassName. If the property can't be promoted,
		 * reports an error in the name of the function InFunctionName and returns NAME_None.
		 */
		static FName GetPinName(const FString& InPassName, const FName& InPropertyName, const ANSICHAR* InFunctionName);

		/**
		 * Gets the pin name for InProperty (a property of FMoviePipelinePostProcessPass) of the pass named InPassName, or NAME_None if it
		 * can't be promoted. Unlike GetPinName(), no error is reported.
		 */
		static FName GetPinNameIfPromotable(FStringView InPassName, const FProperty* InProperty);

		/**
		 * Gets the name that identifies a pass: its Name, or the name of its material if its Name is empty (the name of the material
		 * itself, which is not the name of its asset for a material that is inside one).
		 */
		static FString GetPassName(const FMoviePipelinePostProcessPass& InPass);

#if WITH_EDITOR
		/** Remembers the names of InNode's passes before a property change, so that UpdatePinsAfterChange() can find the passes it renames. */
		static void SavePassNamesBeforeChange(UMovieGraphImagePassBaseNode& InNode);

		/**
		 * Keeps the pins of InNode's pass properties in step with a change to its passes: the pins of a pass that was renamed move to
		 * its new name, and the pins of pass properties that the node no longer has are removed.
		 */
		static void UpdatePinsAfterChange(UMovieGraphImagePassBaseNode& InNode, const FPropertyChangedEvent& InPropertyChangedEvent);
#endif

	private:
		/** Gets InNode's passes and whether the node overrides them, or nullptr if the node type has no passes. */
		static const TArray<FMoviePipelinePostProcessPass>* GetPasses(const UMovieGraphImagePassBaseNode& InNode, bool& bOutIsOverridden);

		/** Gets the property that holds the passes that GetPasses() returns, or nullptr if the node type has no passes. */
		static const FArrayProperty* FindPassesProperty(const UMovieGraphImagePassBaseNode& InNode);

		/** Gets the property that InNode names with GetReplacePostProcessMaterialsPropertyName(), or nullptr if the node type has none. */
		static const FBoolProperty* FindReplaceProperty(const UMovieGraphImagePassBaseNode& InNode);

		/**
		 * Whether InNode's passes replace the passes from upstream nodes when the graph is flattened: the value supplied to the pin of
		 * the property that FindReplaceProperty() returns if it is connected, otherwise the node's own value if it is overridden,
		 * otherwise the default value of the property.
		 */
		static bool ShouldReplace(const UMovieGraphImagePassBaseNode& InNode, const FMovieGraphEvaluationContext& InEvaluationContext);

		/**
		 * Gets the entries that InNode contributes when the graph is flattened: the ones supplied to the pin of the passes property if
		 * it is connected, otherwise its own (if overridden) with the values supplied to the pins of their properties. Returns false if
		 * the node contributes no entries, which is not the same as contributing an empty array.
		 */
		static bool ResolveEntries(const UMovieGraphImagePassBaseNode& InNode, const FMovieGraphEvaluationContext& InEvaluationContext, TArray<FMoviePipelinePostProcessPass>& OutEntries);

		/**
		 * Calls InFunction with each property of each of InNode's entries that can be promoted to a pin, along with its pin name, until
		 * InFunction returns false. Entries with the same name share their pins, so only the first of them is visited.
		 */
		static void ForEachPromotableProperty(const UMovieGraphImagePassBaseNode& InNode,
			TFunctionRef<bool(const FMoviePipelinePostProcessPass& InPass, const FProperty* InProperty, const FName InPinName)> InFunction);

		/**
		 * Builds the passes of a flattened node from the entries that were collected on it. The entries of the most upstream node are
		 * kept as they are, and the entries of each of the other nodes are added to the passes of the nodes upstream of it.
		 */
		static TArray<FMoviePipelinePostProcessPass> CombinePendingEntries(const UMovieGraphImagePassBaseNode& InFlattenedNode);

#if WITH_EDITOR
		/**
		 * Moves the pins of the passes that were renamed since SavePassNamesBeforeChange() to their new names, so that their connections
		 * are kept. Returns true if any exposed property changed.
		 */
		static bool RenamePins(UMovieGraphImagePassBaseNode& InNode);

		/**
		 * Removes the pins of pass properties that InNode no longer has (eg, because their entry was removed). Returns true if any
		 * exposed property was removed.
		 */
		static bool RemoveStalePins(UMovieGraphImagePassBaseNode& InNode);

		/** Removes a property's exposed-pin state and breaks its pin's connections. */
		static void RemoveExposedProperty(UMovieGraphImagePassBaseNode& InNode, const FName InPropertyName);

		/**
		 * Renames an exposed property and its pins to match InNewPropertyInfo, or removes it if the new name is already exposed. Returns
		 * false if InOldPropertyName is not exposed.
		 */
		static bool RenameExposedProperty(UMovieGraphImagePassBaseNode& InNode, const FName InOldPropertyName, const FMovieGraphPropertyInfo& InNewPropertyInfo);
#endif
	};

	/**
	 * Finds the additional post-process material passes in InPasses that the Deferred Renderer can't render together. A pass that is
	 * enabled and has a material is written to an output that has the name of the pass (or of its material, if the pass has no name),
	 * and the image of a material is only given to one pass. So a pass conflicts with an earlier pass that has its output name or a
	 * material with the same name, and with the beauty pass if it has its output name (InBeautyOutputName, which is empty if the beauty
	 * pass is not written).
	 *
	 * Adds a description of each conflict to OutConflicts, and returns true if there are any. FMovieGraphDeferredPass::Render() stops
	 * the render if there are.
	 */
	bool FindPostProcessMaterialConflicts(TConstArrayView<FMoviePipelinePostProcessPass> InPasses, FStringView InBeautyOutputName, TArray<FString>& OutConflicts);
}
