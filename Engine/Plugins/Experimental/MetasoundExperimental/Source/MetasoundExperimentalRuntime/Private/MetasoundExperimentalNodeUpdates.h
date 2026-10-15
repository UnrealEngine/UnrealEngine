// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"

namespace Metasound::Experimental::DynamicInterface { struct FNodeUpdateSpec; }

// Gathers the node update specs authored beside each replacement node, so StartupModule can register them once
// the nodes themselves are registered. One entry per node that replaces an older registered class.
namespace Metasound::Experimental
{
	namespace ConfigurableAbsNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs();
	}

	namespace ConfigurableClampNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs();
	}

	namespace ConfigurableDelayNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs();
	}

	namespace ConfigurableMaxNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs();
	}

	namespace ConfigurableMinNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs();
	}

	namespace ConfigurablePerlinNoiseNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs();
	}

	namespace ConfigurableTriggerAnyNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs();
	}

	namespace ConfigurableTriggerOnValueChangeNode
	{
		const TArray<DynamicInterface::FNodeUpdateSpec>& GetNodeUpdateSpecs();
	}
} // namespace Metasound::Experimental

#endif // WITH_EDITOR
