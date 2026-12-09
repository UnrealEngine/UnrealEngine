// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGCommon.h"

#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Templates/SubclassOf.h"

class UPCGGraph;
class UPCGNode;
class UPCGSettings;
struct FPCGGraphEditorCustomization;

/**
* Facade for PCG node filtering & validation queries. Both the editor (palette, paste, node badges) and the graph
* compiler consult this logic so that the answers are consistent across all enforcement points.
*
* Two query tiers:
* - IsNodeAllowed: may this node exist and execute in the given graph? Intersection of the host environment
*   restrictions and the graph context restriction profiles (both on FPCGNodeRestrictions).
* - IsNodeVisible: should this node appear in the palette/context menus? IsNodeAllowed further intersected with the
*   global class visibility filter and user-facing graph customization. These never invalidate content. Editor-Only.
*/
namespace PCGNodeFiltering
{
	enum class EPCGNodeDenialReason : uint8
	{
		None,
		/** Denied by the restriction profile associated with the graph's usage context. */
		GraphContext,
		/** Denied by the host environment (class permission list, banned capabilities or host delegates). */
		HostRestriction
	};

	struct FPCGNodeDenialInfo
	{
		EPCGNodeDenialReason Reason = EPCGNodeDenialReason::None;

		/** Capabilities of the node that caused the denial, when the denial is capability-driven. */
		EPCGNodeCapabilities OffendingCapabilities = EPCGNodeCapabilities::None;

		/** User-facing description of the denial, suitable for node badges and notifications. */
		PCG_API FText GetDescription() const;
	};

	/** May a node with these settings exist and execute in the given graph? Graph can be null to check host restrictions only. */
	PCG_API bool IsNodeAllowed(TSubclassOf<UPCGSettings> InSettingsClass, const UPCGGraph* InGraph, FPCGNodeDenialInfo* OutDenialInfo = nullptr);

	/**
	* Batch equivalent of IsNodeAllowed, meant for palette building: clears InOutAllowed entries for settings classes
	* that may not exist in the given graph. Entries already false are left untouched, and host filter delegates are
	* invoked once with the whole batch rather than per class. InOutAllowed must have the same size as InSettingsClasses.
	*/
	PCG_API void FilterAllowedNodeClasses(TConstArrayView<const UClass*> InSettingsClasses, const UPCGGraph* InGraph, TArrayView<bool> InOutAllowed);

	struct FPCGGraphNodeDenial
	{
		const UPCGNode* Node = nullptr;
		FPCGNodeDenialInfo DenialInfo;
	};

	/**
	* Returns true if every node of the graph is allowed to exist and execute in it; denied nodes are reported through
	* OutDenials. 
	* Deliberately not recursive: nodes of included subgraphs must be checked against their own graph's
	* context, not this one's.
	*/
	PCG_API bool AreGraphNodesAllowed(const UPCGGraph* InGraph, TArray<FPCGGraphNodeDenial>* OutDenials = nullptr);

#if WITH_EDITOR
	/** Should a node appear in the palette/context menus? InCustomization overrides the graph's customization when provided. */
	PCG_API bool IsNodeVisible(TSubclassOf<UPCGSettings> InSettingsClass, const UPCGGraph* InGraph, const FPCGGraphEditorCustomization* InCustomization = nullptr);

	/**
	* Batch equivalent of IsNodeVisible. Entries already false are left untouched. InOutVisible must have the same size
	* as InSettingsClasses. InCustomization overrides the graph's customization when provided.
	*/
	PCG_API void FilterVisibleNodeClasses(
		TConstArrayView<UClass*> InSettingsClasses,
		const UPCGGraph* InGraph,
		TArrayView<bool> InOutVisible,
		const FPCGGraphEditorCustomization* InCustomization = nullptr);
#endif
}
