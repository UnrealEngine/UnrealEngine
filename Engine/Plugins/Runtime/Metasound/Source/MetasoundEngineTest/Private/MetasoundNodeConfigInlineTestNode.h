// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"

namespace Metasound::Test::NodeConfigInline
{
	// Test node with a variant and two sub-interfaces. It registers only while a test runs: its unresolved variant would fail the
	// automated per-node tests.
	//   Variant "Type" (float, int32): input "Value", output "Result".
	//   Sub-interface "Channels" (min 1, max 8, default 2): input "In", output "Out".
	//   Sub-interface "Taps" (min 0, max 4, default 1): input "Tap".
	namespace TestNode
	{
		inline const FName TypeVariantName = "Type";
		inline const FName ChannelsName = "Channels";
		inline const FName TapsName = "Taps";
		inline const FVertexName ValueInputName = "Value";
		inline const FVertexName ResultOutputName = "Result";
		inline const FVertexName ChannelInputName = "In";
		inline const FVertexName ChannelOutputName = "Out";
		inline const FVertexName TapInputName = "Tap";
		inline const FMetasoundFrontendClassName ClassName = { "Test", "NodeConfigInline", "" };

		inline FClassInterface CreateClassInterface()
		{
			return Metasound::CreateClassInterface(
				TInputVariantVertex<float, int32>(ValueInputName, TypeVariantName, FDataVertexMetadata{ INVTEXT("Value") }),
				TOutputVariantVertex<float, int32>(ResultOutputName, TypeVariantName, FDataVertexMetadata{ INVTEXT("Result") }),
				FSubInterfaceDescription{ ChannelsName, 1, 8, 2 },
				FSubInterface(FLazyName(ChannelsName),
					TInputDataVertex<float>(ChannelInputName, FDataVertexMetadata{ INVTEXT("Channel input") })),
				FSubInterface(FLazyName(ChannelsName),
					TOutputDataVertex<float>(ChannelOutputName, FDataVertexMetadata{ INVTEXT("Channel output") })),
				FSubInterfaceDescription{ TapsName, 0, 4, 1 },
				FSubInterface(FLazyName(TapsName),
					TInputDataVertex<float>(TapInputName, FDataVertexMetadata{ INVTEXT("Tap input") })));
		}

		class FOperator : public FNoOpOperator
		{
		public:
			static const FNodeClassMetadata& GetNodeInfo()
			{
				static const FNodeClassMetadata Info
				{
					FNodeClassName{ "Test", "NodeConfigInline", "" },
					1, // Major Version
					0, // Minor Version
					INVTEXT("Node Config Inline Test Node"),
					INVTEXT("Test node for inline node configuration edits"),
					{}, // Author
					{}, // Prompt if missing
					CreateClassInterface(),
					{}, // Category
					{}, // Keywords
					FNodeDisplayStyle()
				};
				return Info;
			}

			static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
			{
				return MakeUnique<FOperator>();
			}

			virtual void BindInputs(FInputVertexInterfaceData& InOutVertexData) override {}
			virtual void BindOutputs(FOutputVertexInterfaceData& InOutVertexData) override {}
		};

		using FNode = TNodeFacade<FOperator>;

		inline const Frontend::FModuleInfo ModuleInfo { TEXT("Metasound"), TEXT("MetasoundEngineTest") };

		inline bool Register()
		{
			return Frontend::RegisterNode<FNode, FMetaSoundDynamicInterfaceNodeConfiguration>(FOperator::GetNodeInfo(), ModuleInfo);
		}

		inline bool Unregister()
		{
			return Frontend::UnregisterNode(FOperator::GetNodeInfo(), ModuleInfo);
		}
	} // namespace TestNode

	// Instance 0 uses the base vertex name. Later instances append _N.
	inline FVertexName GetInstanceName(const FVertexName& InBaseName, int32 InIndex)
	{
		return InIndex == 0 ? InBaseName : FVertexName(*FString::Printf(TEXT("%s_%d"), *InBaseName.ToString(), InIndex));
	}
} // namespace Metasound::Test::NodeConfigInline

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
