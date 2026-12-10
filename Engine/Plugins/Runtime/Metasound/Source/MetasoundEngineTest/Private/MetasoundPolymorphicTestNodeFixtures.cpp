// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundPolymorphicTestNodeFixtures.h"

#include "Algo/AllOf.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendModuleRegistrationMacros.h"
#include "MetasoundLiteral.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPrimitives.h"


namespace Metasound::Test::PolymorphicTestNodeFixtures
{
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	namespace FixturesPrivate
	{
		static const ETestNode AllTestNodes[] =
		{
			ETestNode::PolymorphicCat,
			ETestNode::PolymorphicAmbisonics,
			ETestNode::PolymorphicConcreteCat,
			ETestNode::PolymorphicConcreteAmbisonics,
			ETestNode::ListedMonoAmbisonics,
			ETestNode::ListedMono
		};

		static FMetaSoundFrontendSettableDataTypes GetSupportAnswer(ETestNode InNode)
		{
			using FSupport = FMetaSoundFrontendSettableDataTypes;
			switch (InNode)
			{
				case ETestNode::PolymorphicCat:
					return FSupport::MakePolymorphic("Cat");

				case ETestNode::PolymorphicAmbisonics:
					return FSupport::MakePolymorphic("Cat:Ambisonics");

				case ETestNode::PolymorphicConcreteCat:
					return FSupport::MakePolymorphicConcrete("Cat");

				case ETestNode::PolymorphicConcreteAmbisonics:
					return FSupport::MakePolymorphicConcrete("Cat:Ambisonics");

				case ETestNode::ListedMonoAmbisonics:
					return FSupport::MakeListed({ "Cat:Mono1Dot0", "Cat:AmbisonicsOrder1" });

				case ETestNode::ListedMono:
				default:
					return FSupport::MakeListed({ "Cat:Mono1Dot0" });
			}
		}

		static const FMetaSoundFrontendSettableDataTypes* FindSupportAnswer(const FMetasoundFrontendClass& InClass)
		{
			static TArray<TPair<FMetasoundFrontendClassName, FMetaSoundFrontendSettableDataTypes>> Answers = []()
			{
				TArray<TPair<FMetasoundFrontendClassName, FMetaSoundFrontendSettableDataTypes>> Result;
				for (const ETestNode Node : AllTestNodes)
				{
					Result.Emplace(GetClassName(Node), GetSupportAnswer(Node));
				}
				return Result;
			}();

			const FMetasoundFrontendClassName& ClassName = InClass.Metadata.GetClassName();
			const TPair<FMetasoundFrontendClassName, FMetaSoundFrontendSettableDataTypes>* Found = Answers.FindByPredicate(
				[&ClassName](const TPair<FMetasoundFrontendClassName, FMetaSoundFrontendSettableDataTypes>& InAnswer)
				{
					return InAnswer.Key == ClassName;
				});
			return Found ? &Found->Value : nullptr;
		}

		static bool IsSettableVertex(FName InVertexName, EVertexDirection InDirection)
		{
			return ((InVertexName == GetInputName()) && (InDirection == EVertexDirection::Input))
				|| ((InVertexName == GetOutputName()) && (InDirection == EVertexDirection::Output));
		}

		// The class declares a variant input and output. The configuration's interface replaces their data types.
		static FClassInterface MakeClassInterface()
		{
			const TArray<FName> VariantDataTypes = { GetMetasoundDataTypeName<float>(), GetMetasoundDataTypeName<int32>() };
			TArray<FLiteral> Literals;
			Literals.SetNum(VariantDataTypes.Num());
			return CreateClassInterface(
				FInputVariantVertex(GetInputName(), "DataType", VariantDataTypes, FDataVertexMetadata{ INVTEXT("Polymorphic input") },
					EVertexAccessType::Reference, Literals),
				FOutputVariantVertex(GetOutputName(), "DataType", VariantDataTypes, FDataVertexMetadata{ INVTEXT("Polymorphic output") },
					EVertexAccessType::Reference)
			);
		}

		template<ETestNode Node>
		class TOperator : public FNoOpOperator
		{
		public:
			static const FNodeClassMetadata& GetNodeInfo()
			{
				auto Create = []() -> FNodeClassMetadata
				{
					const FMetasoundFrontendClassName ClassName = GetClassName(Node);
					return FNodeClassMetadata
					{
						FNodeClassName{ ClassName.Namespace, ClassName.Name, "" },
						1, // Major Version
						0, // Minor Version
						INVTEXT("Polymorphic Test"),
						INVTEXT("Test node for polymorphic vertex data type support"),
						{}, // Author
						{}, // Prompt if missing
						MakeClassInterface(),
						{}, // Category
						{}, // Keywords
						FNodeDisplayStyle()
					};
				};
				static const FNodeClassMetadata Info = Create();
				return Info;
			}

			static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams& InParams, FBuildResults& OutResults)
			{
				return MakeUnique<TOperator>();
			}
		};

		static Frontend::FModuleInfo GetModuleInfo()
		{
#if WITH_EDITORONLY_DATA
			return Frontend::FModuleInfo{ TEXT(UE_STRINGIZE(METASOUND_PLUGIN)), TEXT(UE_STRINGIZE(METASOUND_MODULE)) };
#else
			return Frontend::FModuleInfo{};
#endif
		}

		template<ETestNode Node>
		static bool RegisterTestNode()
		{
			using FOperator = TOperator<Node>;
			return Frontend::RegisterNode<TNodeFacade<FOperator>, FMetaSoundPolymorphicTestNodeConfiguration>(FOperator::GetNodeInfo(),
				GetModuleInfo());
		}

		template<ETestNode Node>
		static void UnregisterTestNode()
		{
			Frontend::UnregisterNode(TOperator<Node>::GetNodeInfo(), GetModuleInfo());
		}
	} // namespace FixturesPrivate
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

	FMetasoundFrontendClassName GetClassName(ETestNode InNode)
	{
		switch (InNode)
		{
			case ETestNode::PolymorphicCat:
				return FMetasoundFrontendClassName{ "Test", "PolymorphicCat", "" };

			case ETestNode::PolymorphicAmbisonics:
				return FMetasoundFrontendClassName{ "Test", "PolymorphicAmbisonics", "" };

			case ETestNode::PolymorphicConcreteCat:
				return FMetasoundFrontendClassName{ "Test", "PolymorphicConcreteCat", "" };

			case ETestNode::PolymorphicConcreteAmbisonics:
				return FMetasoundFrontendClassName{ "Test", "PolymorphicConcreteAmbisonics", "" };

			case ETestNode::ListedMonoAmbisonics:
				return FMetasoundFrontendClassName{ "Test", "PolymorphicListedMonoAmbisonics", "" };

			case ETestNode::ListedMono:
			default:
				return FMetasoundFrontendClassName{ "Test", "PolymorphicListedMono", "" };
		}
	}

	FVertexName GetInputName()
	{
		return "In";
	}

	FVertexName GetOutputName()
	{
		return "Out";
	}

	FScopedTestNodes::FScopedTestNodes()
	{
		using namespace FixturesPrivate;

		// Registers every node even when one fails, so the destructor can unregister whichever succeeded.
		const bool bRegisteredResults[] =
		{
			RegisterTestNode<ETestNode::PolymorphicCat>(),
			RegisterTestNode<ETestNode::PolymorphicAmbisonics>(),
			RegisterTestNode<ETestNode::PolymorphicConcreteCat>(),
			RegisterTestNode<ETestNode::PolymorphicConcreteAmbisonics>(),
			RegisterTestNode<ETestNode::ListedMonoAmbisonics>(),
			RegisterTestNode<ETestNode::ListedMono>()
		};
		bIsRegistered = Algo::AllOf(bRegisteredResults);
	}

	FScopedTestNodes::~FScopedTestNodes()
	{
		using namespace FixturesPrivate;

		UnregisterTestNode<ETestNode::PolymorphicCat>();
		UnregisterTestNode<ETestNode::PolymorphicAmbisonics>();
		UnregisterTestNode<ETestNode::PolymorphicConcreteCat>();
		UnregisterTestNode<ETestNode::PolymorphicConcreteAmbisonics>();
		UnregisterTestNode<ETestNode::ListedMonoAmbisonics>();
		UnregisterTestNode<ETestNode::ListedMono>();
	}

	bool FScopedTestNodes::IsRegistered() const
	{
		return bIsRegistered;
	}
} // namespace Metasound::Test::PolymorphicTestNodeFixtures

TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundPolymorphicTestNodeConfiguration::OverrideDefaultInterface(
	const FMetasoundFrontendClass& InNodeClass) const
{
	using namespace Metasound::Test::PolymorphicTestNodeFixtures;

	FMetasoundFrontendClassInterface Interface = InNodeClass.GetDefaultInterface();
	for (FMetasoundFrontendClassInput& Input : Interface.Inputs)
	{
		if (Input.Name == GetInputName())
		{
			Input.TypeName = DataType;
			Input.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		}
	}
	for (FMetasoundFrontendClassOutput& Output : Interface.Outputs)
	{
		if (Output.Name == GetOutputName())
		{
			Output.TypeName = DataType;
			Output.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		}
	}
	Interface.UpdateChangeID();
	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(MoveTemp(Interface));
}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundPolymorphicTestNodeConfiguration::GetSettableVertexDataTypes(
	const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& /*InNode*/, FName InVertexName,
	Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound::Test::PolymorphicTestNodeFixtures::FixturesPrivate;

	const FMetaSoundFrontendSettableDataTypes* Answer = FindSupportAnswer(InClass);
	if (!Answer || !IsSettableVertex(InVertexName, InDirection))
	{
		return FMetaSoundFrontendSettableDataTypes::MakeFixed();
	}
	return *Answer;
}

bool FMetaSoundPolymorphicTestNodeConfiguration::ResolveVertexDataType(const FMetasoundFrontendClass& InClass,
	const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
	FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const
{
	using namespace Metasound;
	using namespace Metasound::Test::PolymorphicTestNodeFixtures;

	// The dynamic configuration answers for variants. This node answers through its own support value.
	if (!FMetaSoundFrontendNodeConfiguration::ResolveVertexDataType(InClass, InNode, InVertexName, InDirection, InDataType, OutResolution))
	{
		return false;
	}

	OutResolution.Changes.Reset();
	OutResolution.Changes.Add({ GetInputName(), EVertexDirection::Input, OutResolution.DataType, EMetasoundFrontendVertexAccessType::Reference,
		EMetaSoundFrontendVertexChangeKind::Retyped });
	OutResolution.Changes.Add({ GetOutputName(), EVertexDirection::Output, OutResolution.DataType, EMetasoundFrontendVertexAccessType::Reference,
		EMetaSoundFrontendVertexChangeKind::Retyped });
	return true;
}

bool FMetaSoundPolymorphicTestNodeConfiguration::ApplyVertexDataType(const FMetasoundFrontendClass& /*InClass*/,
	const FMetasoundFrontendNode& /*InNode*/, FName /*InVertexName*/, Metasound::EVertexDirection /*InDirection*/,
	const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	DataType = InResolution.DataType;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
