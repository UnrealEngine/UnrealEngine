// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundVertex.h"
#include "Misc/ScopedCVar.h"
#include "StructUtils/InstancedStruct.h"

// Changing a CAT node's Format retypes its CAT vertex and reshapes its speaker vertices. These pin
// which connections survive that: a speaker pin present in both formats should keep its wire, while
// the CAT pin is retyped to a sibling format and cannot.
//
// Reached by class name, since the node configurations are private to MetasoundStandardNodes.

namespace Metasound::Test::CatConfigReconnect
{
	static const FMetasoundFrontendClassName MakeNodeClassName { "Experimental", "CatMakeOperator", "" };
	static const FMetasoundFrontendClassName BreakNodeClassName { "Experimental", "CatBreakOperator", "" };

	static const FName StereoFormat = "Cat:Stereo2Dot0";
	static const FName SurroundFormat = "Cat:Surround5Dot1";
	static const FName SharedSpeaker = "FL";
	static const FName CatInputName = "Input";
	static const FName CatOutputName = "Output";

	static Frontend::FNodeClassRegistryKey MakeNodeKey(const FMetasoundFrontendClassName& InClassName)
	{
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, InClassName, 1, 0);
	}

	static bool AreCatNodesRegistered()
	{
		using namespace Metasound::Frontend;

		FMetasoundFrontendClass Unused;
		return INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(MakeNodeKey(MakeNodeClassName), Unused)
			&& INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(MakeNodeKey(BreakNodeClassName), Unused);
	}

	enum class EVertexSide : uint8
	{
		Input,
		Output
	};

	// Sets the format on the CAT vertex of a default configuration, then applies the configuration to the node.
	static bool TrySetNodeFormat(UMetaSoundSourceBuilder& InBuilder, const FMetaSoundNodeHandle& InNode,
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

TEST_CLASS_WITH_TAGS(
	MetaSoundCatConfigReconnectTests,
	"Audio.Metasound.Cat.ConfigReconnect",
	"[MustPass]")
{
	UMetaSoundSourceBuilder* Builder = nullptr;
	TArray<FMetaSoundBuilderNodeInputHandle> AudioOuts;
	FMetaSoundNodeHandle MakeNode;
	FMetaSoundNodeHandle BreakNode;

	// CAT nodes are Experimental, and the builder refuses gated classes.
	TUniquePtr<FScopedCVar<bool>> ShowExperimentalNodes;

	BEFORE_EACH()
	{
		ShowExperimentalNodes = MakeUnique<FScopedCVar<bool>>(TEXT("au.MetaSound.Editor.ShowExperimentalNodes"), true, TEXT("CatConfigReconnect"));
	}

	// Make(Stereo2Dot0) -> Break(Stereo2Dot0), with Break's FL speaker feeding the graph's audio out.
	bool BuildStereoGraph()
	{
		using namespace Metasound::Test::CatConfigReconnect;

		EMetaSoundBuilderResult Result;
		FMetaSoundBuilderNodeOutputHandle OnPlay;
		FMetaSoundBuilderNodeInputHandle OnFinished;
		Builder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder(
			"CatConfigReconnectTest", OnPlay, OnFinished, AudioOuts, Result, EMetaSoundOutputAudioFormat::Mono, true);
		if (!Builder || Result != EMetaSoundBuilderResult::Succeeded || AudioOuts.IsEmpty())
		{
			return false;
		}

		MakeNode = Builder->AddNodeByClassName(MakeNodeClassName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		BreakNode = Builder->AddNodeByClassName(BreakNodeClassName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		if (!TrySetNodeFormat(*Builder, MakeNode, MakeNodeClassName, StereoFormat, EVertexSide::Output)
			|| !TrySetNodeFormat(*Builder, BreakNode, BreakNodeClassName, StereoFormat, EVertexSide::Input))
		{
			return false;
		}

		Builder->ConnectNodes(MakeNode, CatOutputName, BreakNode, CatInputName, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		const FMetaSoundBuilderNodeOutputHandle SpeakerOut = Builder->FindNodeOutputByName(BreakNode, SharedSpeaker, Result);
		if (Result != EMetaSoundBuilderResult::Succeeded)
		{
			return false;
		}

		Builder->ConnectNodes(SpeakerOut, AudioOuts[0], Result);
		return Result == EMetaSoundBuilderResult::Succeeded;
	}

	bool IsNamedInputConnected(const FMetaSoundNodeHandle& InNode, const FName InInputName) const
	{
		EMetaSoundBuilderResult Result;
		const FMetaSoundBuilderNodeInputHandle Input = Builder->FindNodeInputByName(InNode, InInputName, Result);
		return Result == EMetaSoundBuilderResult::Succeeded && Builder->NodeInputIsConnected(Input);
	}

	AFTER_EACH()
	{
		Builder = nullptr;
		AudioOuts.Reset();
		ShowExperimentalNodes.Reset();
	}

	TEST_METHOD(SpeakerPresentInBothFormatsKeepsItsConnection)
	{
		using namespace Metasound::Test::CatConfigReconnect;

		ASSERT_THAT(IsTrue(AreCatNodesRegistered(), TEXT("CAT Make and Break are registered")));

		ASSERT_THAT(IsTrue(BuildStereoGraph(), TEXT("built Make -> Break -> audio out at Stereo2Dot0")));
		ASSERT_THAT(IsTrue(Builder->NodeInputIsConnected(AudioOuts[0]), TEXT("FL feeds the audio out to begin with")));

		ASSERT_THAT(IsTrue(TrySetNodeFormat(*Builder, BreakNode, BreakNodeClassName, SurroundFormat, EVertexSide::Input),
			TEXT("Break retyped to Surround5Dot1")));

		// FL exists in both formats, so the vertex is matched by name, keeps its VertexID, and does
		// not change type. Nothing about the downstream edge has become invalid.
		ASSERT_THAT(IsTrue(Builder->NodeInputIsConnected(AudioOuts[0]),
			TEXT("FL still feeds the audio out after the format change")));
	}

	TEST_METHOD(RetypedCatPinDropsAnIncompatibleSource)
	{
		using namespace Metasound::Test::CatConfigReconnect;

		ASSERT_THAT(IsTrue(AreCatNodesRegistered(), TEXT("CAT Make and Break are registered")));

		ASSERT_THAT(IsTrue(BuildStereoGraph(), TEXT("built Make -> Break -> audio out at Stereo2Dot0")));
		ASSERT_THAT(IsTrue(IsNamedInputConnected(BreakNode, CatInputName), TEXT("Make feeds Break to begin with")));

		ASSERT_THAT(IsTrue(TrySetNodeFormat(*Builder, BreakNode, BreakNodeClassName, SurroundFormat, EVertexSide::Input),
			TEXT("Break retyped to Surround5Dot1")));

		// Documents today's rule rather than endorsing it: edge validity is strict castability, and
		// Stereo2Dot0 is a sibling of Surround5Dot1, not a base of it. A transcode could satisfy this.
		ASSERT_THAT(IsFalse(IsNamedInputConnected(BreakNode, CatInputName),
			TEXT("the Stereo source no longer feeds the retyped CAT input")));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
