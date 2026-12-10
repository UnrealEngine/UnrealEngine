// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"

#include "MetasoundDataReference.h"
#include "MetasoundEnum.h"
#include "MetasoundEnumRegistrationMacro.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendModuleRegistrationMacros.h"
#include "MetasoundLiteral.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertexData.h"
#include "Misc/Optional.h"

#define LOCTEXT_NAMESPACE "MetasoundNodeConfigDataTypeApiTestFixtures"

namespace Metasound
{
	enum class ENodeConfigDataTypeApiTestEnum : int32
	{
		First = 1,
		Second = 2
	};

	DECLARE_METASOUND_ENUM(ENodeConfigDataTypeApiTestEnum, ENodeConfigDataTypeApiTestEnum::First, METASOUNDENGINETEST_API,
		FNodeConfigDataTypeApiTestEnumType, FNodeConfigDataTypeApiTestEnumTypeInfo, FNodeConfigDataTypeApiTestEnumReadRef,
		FNodeConfigDataTypeApiTestEnumWriteRef)

	DEFINE_METASOUND_ENUM_BEGIN(ENodeConfigDataTypeApiTestEnum, FNodeConfigDataTypeApiTestEnumType, "NodeConfigDataTypeApiTestEnum")
		DEFINE_METASOUND_ENUM_ENTRY(ENodeConfigDataTypeApiTestEnum::First, "NodeConfigDataTypeApiTestEnumFirst", "First",
			"NodeConfigDataTypeApiTestEnumFirstTT", "First"),
		DEFINE_METASOUND_ENUM_ENTRY(ENodeConfigDataTypeApiTestEnum::Second, "NodeConfigDataTypeApiTestEnumSecond", "Second",
			"NodeConfigDataTypeApiTestEnumSecondTT", "Second")
	DEFINE_METASOUND_ENUM_END()
}

namespace Metasound::Test::NodeConfigDataTypeApiFixtures
{
	namespace FixturesPrivate
	{
		static FName GetVariantName()
		{
			return "Type";
		}

		static FDataVertexMetadata MakeMetadata(const FText& InDescription)
		{
			return FDataVertexMetadata{ InDescription };
		}

		// A variant input declares one default literal per listed data type.
		static FInputVariantVertex MakeInputVariantVertex(const TArray<FName>& InDataTypes)
		{
			TArray<FLiteral> Literals;
			Literals.SetNum(InDataTypes.Num());
			return FInputVariantVertex(GetInputName(), GetVariantName(), InDataTypes, MakeMetadata(INVTEXT("Variant input")),
				EVertexAccessType::Reference, Literals);
		}

		static FOutputVariantVertex MakeOutputVariantVertex(const TArray<FName>& InDataTypes)
		{
			return FOutputVariantVertex(GetOutputName(), GetVariantName(), InDataTypes, MakeMetadata(INVTEXT("Variant output")),
				EVertexAccessType::Reference);
		}

		// The class declares the vertices unset, as a variant without a selection is, and the configuration sets their data type.
		static FVertexInterface CreateAnyVertexInterface(FName InDataType)
		{
			FInputVertexInterface InputInterface;
			InputInterface.Add(FInputDataVertex(GetInputName(), InDataType, MakeMetadata(INVTEXT("Any input")), EVertexAccessType::Reference));

			FOutputVertexInterface OutputInterface;
			OutputInterface.Add(FOutputDataVertex(GetOutputName(), InDataType, MakeMetadata(INVTEXT("Any output")), EVertexAccessType::Reference));

			return FVertexInterface(MoveTemp(InputInterface), MoveTemp(OutputInterface));
		}

		static bool IsAnyVertex(FName InVertexName, EVertexDirection InDirection)
		{
			const FVertexName SettableName = (InDirection == EVertexDirection::Input) ? GetInputName() : GetOutputName();
			return InVertexName == SettableName;
		}

		struct FAnyVertexNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::AnyVertex;

			static FClassInterface MakeClassInterface()
			{
				return FClassInterface(CreateAnyVertexInterface(NAME_None));
			}
		};

		struct FEnumBaseVariantNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::EnumBaseVariant;

			static FClassInterface MakeClassInterface()
			{
				const TArray<FName> DataTypes = GetVariantDataTypes(Node);
				return CreateClassInterface(MakeInputVariantVertex(DataTypes), MakeOutputVariantVertex(DataTypes));
			}
		};

		struct FFloatTimeVariantNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::FloatTimeVariant;

			static FClassInterface MakeClassInterface()
			{
				const TArray<FName> DataTypes = GetVariantDataTypes(Node);
				return CreateClassInterface(MakeInputVariantVertex(DataTypes), MakeOutputVariantVertex(DataTypes));
			}
		};

		struct FUnsetVariantNodeTraits
		{
			static constexpr ETestNode Node = ETestNode::UnsetVariant;

			static FClassInterface MakeClassInterface()
			{
				const TArray<FName> DataTypes = GetVariantDataTypes(Node);
				return CreateClassInterface(
					TInputDataVertex<FTrigger>(GetTriggerName(), MakeMetadata(INVTEXT("Trigger input"))),
					MakeInputVariantVertex(DataTypes),
					MakeOutputVariantVertex(DataTypes)
				);
			}
		};

		// Binds only the output, to a default value of the node's data type, so a live connection from it has a data reference to read.
		template<typename NodeTraits>
		class TOperator : public FNoOpOperator
		{
		public:
			explicit TOperator(TOptional<FAnyDataReference>&& InOutput)
				: Output(MoveTemp(InOutput))
			{
			}

			virtual void BindOutputs(FOutputVertexInterfaceData& InVertexData) override
			{
				if (Output.IsSet())
				{
					InVertexData.BindVertex(GetOutputName(), *Output);
				}
			}

			static const FNodeClassMetadata& GetNodeInfo()
			{
				auto Create = []() -> FNodeClassMetadata
				{
					return FNodeClassMetadata
					{
						FNodeClassName{ GetClassName(NodeTraits::Node).Namespace, GetClassName(NodeTraits::Node).Name, "" },
						1, // Major Version
						0, // Minor Version
						INVTEXT("Node Configuration Data Type API Test"),
						INVTEXT("Test node for the node configuration data type API"),
						{}, // Author
						{}, // Prompt if missing
						NodeTraits::MakeClassInterface(),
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
				TOptional<FAnyDataReference> Output;
				const FOutputDataVertex* OutputVertex = InParams.Node.GetVertexInterface().GetOutputInterface().Find(GetOutputName());
				if (OutputVertex && !OutputVertex->DataTypeName.IsNone())
				{
					const Frontend::IDataTypeRegistry& DataTypeRegistry = Frontend::IDataTypeRegistry::Get();
					Output = DataTypeRegistry.CreateDataReference(OutputVertex->DataTypeName, EDataReferenceAccessType::Write,
						DataTypeRegistry.CreateDefaultLiteral(OutputVertex->DataTypeName), InParams.OperatorSettings);
				}
				return MakeUnique<TOperator>(MoveTemp(Output));
			}

		private:
			TOptional<FAnyDataReference> Output;
		};

		static Frontend::FModuleInfo GetModuleInfo()
		{
#if WITH_EDITORONLY_DATA
			return Frontend::FModuleInfo{ TEXT(UE_STRINGIZE(METASOUND_PLUGIN)), TEXT(UE_STRINGIZE(METASOUND_MODULE)) };
#else
			return Frontend::FModuleInfo{};
#endif
		}

		template<typename NodeTraits, typename ConfigurationType>
		static bool RegisterTestNode()
		{
			using FOperator = TOperator<NodeTraits>;
			return Frontend::RegisterNode<TNodeFacade<FOperator>, ConfigurationType>(FOperator::GetNodeInfo(), GetModuleInfo());
		}

		template<typename NodeTraits>
		static void UnregisterTestNode()
		{
			Frontend::UnregisterNode(TOperator<NodeTraits>::GetNodeInfo(), GetModuleInfo());
		}
	} // namespace FixturesPrivate

	TArray<ETestNode> GetTestNodes()
	{
		return { ETestNode::AnyVertex, ETestNode::EnumBaseVariant, ETestNode::FloatTimeVariant, ETestNode::UnsetVariant };
	}

	FMetasoundFrontendClassName GetClassName(ETestNode InNode)
	{
		switch (InNode)
		{
			case ETestNode::AnyVertex:
				return FMetasoundFrontendClassName{ "Test", "DataTypeApiAnyVertex", "" };

			case ETestNode::EnumBaseVariant:
				return FMetasoundFrontendClassName{ "Test", "DataTypeApiEnumBaseVariant", "" };

			case ETestNode::FloatTimeVariant:
				return FMetasoundFrontendClassName{ "Test", "DataTypeApiFloatTimeVariant", "" };

			case ETestNode::UnsetVariant:
			default:
				return FMetasoundFrontendClassName{ "Test", "DataTypeApiUnsetVariant", "" };
		}
	}

	Frontend::FNodeClassRegistryKey GetRegistryKey(ETestNode InNode)
	{
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, GetClassName(InNode), 1, 0);
	}

	FVertexName GetInputName()
	{
		return "In";
	}

	FVertexName GetOutputName()
	{
		return "Out";
	}

	FVertexName GetTriggerName()
	{
		return "Trigger";
	}

	TArray<FName> GetVariantDataTypes(ETestNode InNode)
	{
		switch (InNode)
		{
			case ETestNode::EnumBaseVariant:
				return { GetEnumBaseDataTypeName(), GetTestEnumDataTypeName() };

			case ETestNode::FloatTimeVariant:
				return { GetMetasoundDataTypeName<float>(), GetMetasoundDataTypeName<FTime>() };

			case ETestNode::UnsetVariant:
				return { GetMetasoundDataTypeName<float>(), GetMetasoundDataTypeName<int32>() };

			case ETestNode::AnyVertex:
			default:
				return {};
		}
	}

	FName GetEnumBaseDataTypeName()
	{
		return GetMetasoundDataTypeName<FEnumBase>();
	}

	FName GetTestEnumDataTypeName()
	{
		return GetMetasoundDataTypeName<FNodeConfigDataTypeApiTestEnumType>();
	}

	FScopedTestNodes::FScopedTestNodes()
	{
		using namespace FixturesPrivate;

		const bool bAnyVertexRegistered = RegisterTestNode<FAnyVertexNodeTraits, FMetaSoundAnyVertexTestNodeConfiguration>();
		const bool bEnumBaseVariantRegistered = RegisterTestNode<FEnumBaseVariantNodeTraits, FMetaSoundDynamicInterfaceNodeConfiguration>();
		const bool bFloatTimeVariantRegistered = RegisterTestNode<FFloatTimeVariantNodeTraits, FMetaSoundDynamicInterfaceNodeConfiguration>();
		const bool bUnsetVariantRegistered = RegisterTestNode<FUnsetVariantNodeTraits, FMetaSoundDynamicInterfaceNodeConfiguration>();
		bIsRegistered = bAnyVertexRegistered && bEnumBaseVariantRegistered && bFloatTimeVariantRegistered && bUnsetVariantRegistered;
	}

	FScopedTestNodes::~FScopedTestNodes()
	{
		using namespace FixturesPrivate;

		UnregisterTestNode<FAnyVertexNodeTraits>();
		UnregisterTestNode<FEnumBaseVariantNodeTraits>();
		UnregisterTestNode<FFloatTimeVariantNodeTraits>();
		UnregisterTestNode<FUnsetVariantNodeTraits>();
	}

	bool FScopedTestNodes::IsRegistered() const
	{
		return bIsRegistered;
	}
} // namespace Metasound::Test::NodeConfigDataTypeApiFixtures

TInstancedStruct<FMetasoundFrontendClassInterface> FMetaSoundAnyVertexTestNodeConfiguration::OverrideDefaultInterface(
	const FMetasoundFrontendClass& /*InNodeClass*/) const
{
	using namespace Metasound::Test::NodeConfigDataTypeApiFixtures::FixturesPrivate;

	return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(
		FMetasoundFrontendClassInterface::GenerateClassInterface(CreateAnyVertexInterface(DataType)));
}

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
FMetaSoundFrontendSettableDataTypes FMetaSoundAnyVertexTestNodeConfiguration::GetSettableVertexDataTypes(
	const FMetasoundFrontendClass& /*InClass*/, const FMetasoundFrontendNode& /*InNode*/, FName InVertexName,
	Metasound::EVertexDirection InDirection) const
{
	using namespace Metasound::Test::NodeConfigDataTypeApiFixtures::FixturesPrivate;

	return IsAnyVertex(InVertexName, InDirection)
		? FMetaSoundFrontendSettableDataTypes::MakeAny(true)
		: FMetaSoundFrontendSettableDataTypes::MakeFixed();
}

bool FMetaSoundAnyVertexTestNodeConfiguration::ResolveVertexDataType(const FMetasoundFrontendClass& InClass,
	const FMetasoundFrontendNode& InNode, FName InVertexName, Metasound::EVertexDirection InDirection, FName InDataType,
	FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const
{
	using namespace Metasound;
	using namespace Metasound::Test::NodeConfigDataTypeApiFixtures::FixturesPrivate;

	if (!Super::ResolveVertexDataType(InClass, InNode, InVertexName, InDirection, InDataType, OutResolution))
	{
		return false;
	}

	OutResolution.Changes.Reset();
	const FVertexInterface ConfiguredInterface = CreateAnyVertexInterface(OutResolution.DataType);
	for (const FInputDataVertex& Input : ConfiguredInterface.GetInputInterface())
	{
		OutResolution.Changes.Add({ Input.VertexName, EVertexDirection::Input, Input.DataTypeName,
			Frontend::CoreVertexAccessTypeToFrontendVertexAccessType(Input.AccessType), EMetaSoundFrontendVertexChangeKind::Retyped });
	}

	for (const FOutputDataVertex& Output : ConfiguredInterface.GetOutputInterface())
	{
		OutResolution.Changes.Add({ Output.VertexName, EVertexDirection::Output, Output.DataTypeName,
			Frontend::CoreVertexAccessTypeToFrontendVertexAccessType(Output.AccessType), EMetaSoundFrontendVertexChangeKind::Retyped });
	}
	return true;
}

bool FMetaSoundAnyVertexTestNodeConfiguration::ApplyVertexDataType(const FMetasoundFrontendClass& /*InClass*/,
	const FMetasoundFrontendNode& /*InNode*/, FName /*InVertexName*/, Metasound::EVertexDirection /*InDirection*/,
	const FMetaSoundFrontendVertexDataTypeResolution& InResolution)
{
	DataType = InResolution.DataType;
	return true;
}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#undef LOCTEXT_NAMESPACE
