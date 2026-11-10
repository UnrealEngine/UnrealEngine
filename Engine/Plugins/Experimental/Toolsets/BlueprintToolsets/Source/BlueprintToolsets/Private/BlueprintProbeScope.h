// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Engine/Blueprint.h"

class UEdGraph;
class UEdGraphNode;

namespace UE::BlueprintToolsets
{
	/**
	 * Brackets a probe that creates throwaway nodes or graphs to inspect them. On destruction every
	 * node and graph added since construction is removed from the Blueprint and the package dirty
	 * flag and compile status are put back, so the probe leaves nothing behind. Nodes that existed
	 * at construction are never touched.
	 */
	class FBlueprintProbeScope
	{
	public:
		explicit FBlueprintProbeScope(UBlueprint& InBlueprint);
		~FBlueprintProbeScope();

		FBlueprintProbeScope(const FBlueprintProbeScope&) = delete;
		FBlueprintProbeScope& operator=(const FBlueprintProbeScope&) = delete;

	private:
		UBlueprint& Blueprint;
		TSet<const UEdGraph*> GraphsBefore;
		TSet<const UEdGraphNode*> NodesBefore;
		EBlueprintStatus StatusBefore;
		bool bWasDirty = false;
	};
}
