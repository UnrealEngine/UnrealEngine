// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"

#if WITH_DEV_AUTOMATION_TESTS

// Source-builder helpers for tests of the CAT nodes, reached by class name since their node configurations are private to MetasoundStandardNodes.
namespace Metasound::Test::CatSourceBuilder
{
	inline const FMetasoundFrontendClassName MakeNodeClassName { "Experimental", "CatMakeOperator", "" };
	inline const FMetasoundFrontendClassName BreakNodeClassName { "Experimental", "CatBreakOperator", "" };

	inline const FName CatInputName = "Input";
	inline const FName CatOutputName = "Output";

	enum class EVertexSide : uint8
	{
		Input,
		Output
	};

	inline Frontend::FNodeClassRegistryKey MakeNodeKey(const FMetasoundFrontendClassName& InClassName)
	{
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, InClassName, 1, 0);
	}

	inline bool AreCatNodesRegistered()
	{
		using namespace Metasound::Frontend;

		FMetasoundFrontendClass Unused;
		return INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(MakeNodeKey(MakeNodeClassName), Unused)
			&& INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(MakeNodeKey(BreakNodeClassName), Unused);
	}

	// Sets the format on the CAT vertex of a default configuration, then applies the configuration to the node.
	inline bool TrySetNodeCATFormat(UMetaSoundSourceBuilder& InBuilder, const FMetaSoundNodeHandle& InNode,
		const FMetasoundFrontendClassName& InClassName, const FName InFormat, const EVertexSide InSide)
	{
		using namespace Metasound::Frontend;

		const INodeClassRegistry& Registry = INodeClassRegistry::GetChecked();
		FMetasoundFrontendClass RegisteredClass;
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Registry.CreateFrontendNodeConfiguration(MakeNodeKey(InClassName));
		if (!Configuration.IsValid() || !Registry.FindFrontendClassFromRegistered(MakeNodeKey(InClassName), RegisteredClass))
		{
			return false;
		}

		const bool bIsInput = (InSide == EVertexSide::Input);
		const FName CatVertexName = bIsInput ? CatInputName : CatOutputName;
		const EVertexDirection CatVertexDirection = bIsInput ? EVertexDirection::Input : EVertexDirection::Output;
		const FMetasoundFrontendNode Node(RegisteredClass, Configuration);
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bRetyped = Configuration.GetMutable().TrySetVertexDataType(RegisteredClass, Node, CatVertexName, CatVertexDirection,
			InFormat);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		return bRetyped && InBuilder.GetBuilder().SetNodeConfiguration(InNode.NodeID, MoveTemp(Configuration));
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
