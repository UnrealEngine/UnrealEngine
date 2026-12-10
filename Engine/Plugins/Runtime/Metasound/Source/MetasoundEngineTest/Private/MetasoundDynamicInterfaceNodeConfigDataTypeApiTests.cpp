// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundNodeConfigDataTypeApiTestChecks.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundLiteral.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"

// Covers the node configuration data type API on FMetaSoundDynamicInterfaceNodeConfiguration. The configuration answers from the
// variants and sub-interfaces the class interface declares.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::DynamicInterfaceDataTypeApi
{
	static const FName ChannelsName = "Channels";
	static const FName TypeVariantName = "Type";
	static const FName ModeVariantName = "Mode";
	static const FVertexName GainName = "Gain";
	static const FVertexName DataInName = "Data In";
	static const FVertexName DataOutName = "Data Out";
	static const FVertexName ModeOutName = "Mode Out";
	static const FName EmptyVariantName = "Empty";
	static const FVertexName EmptyOutName = "Empty Out";
	static const FVertexName PlainOutName = "Plain Out";
	static const FVertexName MissingName = "Missing";
	static constexpr uint32 ChannelsMax = 8;
	static constexpr uint32 ChannelsDefault = 2;

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetInt32DataTypeName()
	{
		return GetMetasoundDataTypeName<int32>();
	}

	static FName GetBoolDataTypeName()
	{
		return GetMetasoundDataTypeName<bool>();
	}

	static FName GetUnregisteredDataTypeName()
	{
		return FName("DynamicInterfaceDataTypeApiUnregisteredDataType");
	}

	static TArray<FName> GetTypeVariantDataTypes()
	{
		return { GetFloatDataTypeName(), GetInt32DataTypeName() };
	}

	static TArray<FName> GetModeVariantDataTypes()
	{
		return { GetInt32DataTypeName(), GetBoolDataTypeName() };
	}

	// The name of sub-interface instance InIndex of a declared vertex, as the editor displays it. The first instance
	// keeps the declared name.
	static FVertexName GetInstanceName(FVertexName InDeclaredName, int32 InIndex)
	{
		if (InIndex == 0)
		{
			return InDeclaredName;
		}
		return FVertexName(*FString::Printf(TEXT("%s_%d"), *InDeclaredName.ToString(), InIndex));
	}

	// A vertex a test case names.
	struct FTestVertex
	{
		FVertexName Name;
		EVertexDirection Direction = EVertexDirection::Input;
	};

	static FTestVertex GetInputVertex(FVertexName InName)
	{
		return FTestVertex{ InName, EVertexDirection::Input };
	}

	static FTestVertex GetOutputVertex(FVertexName InName)
	{
		return FTestVertex{ InName, EVertexDirection::Output };
	}

	// A description identifies a vertex, so sorted descriptions compare vertex sets.
	static FString DescribeVertex(FName InVertexName, EVertexDirection InDirection)
	{
		const TCHAR* Direction = (InDirection == EVertexDirection::Input) ? TEXT("input") : TEXT("output");
		return FString::Printf(TEXT("%s %s"), Direction, *InVertexName.ToString());
	}

	static FString DescribeVertex(const FTestVertex& InVertex)
	{
		return DescribeVertex(InVertex.Name, InVertex.Direction);
	}

	// A fixed Gain input and a Channels sub-interface. The sub-interface's Data In input and Data Out output share the Type
	// variant. A Mode Out output outside the sub-interface has a Mode variant of its own. Data In declares Value access and
	// Data Out declares Reference, so each change entry carries its own vertex's access type.
	struct FVariantNodeTraits
	{
		static FName GetClassName()
		{
			return "DynamicInterfaceDataTypeApi";
		}

		static FClassInterface MakeClassInterface()
		{
			return CreateClassInterface(
				TInputDataVertex<float>(GainName, FDataVertexMetadata{ INVTEXT("Gain") }),
				FSubInterfaceDescription{ ChannelsName, 1, ChannelsMax, ChannelsDefault },
				FSubInterface(FLazyName(ChannelsName),
					FInputVariantVertex(DataInName, TypeVariantName, GetTypeVariantDataTypes(), FDataVertexMetadata{ INVTEXT("Data input") },
						EVertexAccessType::Value, TArray<FLiteral>{ FLiteral(), FLiteral() })
				),
				FSubInterface(FLazyName(ChannelsName),
					TOutputVariantVertex<float, int32>(DataOutName, TypeVariantName, FDataVertexMetadata{ INVTEXT("Data output") })
				),
				TOutputVariantVertex<int32, bool>(ModeOutName, ModeVariantName, FDataVertexMetadata{ INVTEXT("Mode output") })
			);
		}
	};

	// A fixed Gain input, and an output with a variant of no data types.
	struct FEmptyVariantNodeTraits
	{
		static FName GetClassName()
		{
			return "DynamicInterfaceDataTypeApiEmptyVariant";
		}

		static FClassInterface MakeClassInterface()
		{
			return CreateClassInterface(
				TInputDataVertex<float>(GainName, FDataVertexMetadata{ INVTEXT("Gain") }),
				FOutputVariantVertex(EmptyOutName, EmptyVariantName, TArray<FName>(), FDataVertexMetadata{ INVTEXT("Empty output") },
					EVertexAccessType::Reference)
			);
		}
	};

	// Neither sub-interfaces nor variants, registered with the dynamic interface configuration anyway.
	struct FPlainNodeTraits
	{
		static FName GetClassName()
		{
			return "DynamicInterfaceDataTypeApiPlain";
		}

		static FClassInterface MakeClassInterface()
		{
			return CreateClassInterface(
				TInputDataVertex<float>(GainName, FDataVertexMetadata{ INVTEXT("Gain") }),
				TOutputDataVertex<float>(PlainOutName, FDataVertexMetadata{ INVTEXT("Plain output") })
			);
		}
	};

	template<typename NodeTraits>
	class TOperator : public FNoOpOperator
	{
	public:
		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto Create = []() -> FNodeClassMetadata
			{
				return FNodeClassMetadata
				{
					FNodeClassName{ "Test", NodeTraits::GetClassName(), "" },
					1, // Major Version
					0, // Minor Version
					INVTEXT("Dynamic Interface Data Type API Test"),
					INVTEXT("Test node for the node configuration data type API on a dynamic interface"),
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
			return MakeUnique<TOperator>();
		}
	};

	template<typename NodeTraits>
	static bool RegisterTestNode()
	{
		return Frontend::RegisterNode<TNodeFacade<TOperator<NodeTraits>>, FMetaSoundDynamicInterfaceNodeConfiguration>(
			TOperator<NodeTraits>::GetNodeInfo(), Frontend::FModuleInfo{ TEXT("Metasound"), TEXT("MetasoundEngineTest") });
	}

	template<typename NodeTraits>
	static void UnregisterTestNode()
	{
		Frontend::UnregisterNode(TOperator<NodeTraits>::GetNodeInfo(), Frontend::FModuleInfo{ TEXT("Metasound"), TEXT("MetasoundEngineTest") });
	}

	// Registered only while a test runs: the operators bind no vertex, so the automated node sweep would fail the nodes.
	static bool RegisterTestNodes()
	{
		const bool bVariantNodeRegistered = RegisterTestNode<FVariantNodeTraits>();
		const bool bEmptyVariantNodeRegistered = RegisterTestNode<FEmptyVariantNodeTraits>();
		const bool bPlainNodeRegistered = RegisterTestNode<FPlainNodeTraits>();
		return bVariantNodeRegistered && bEmptyVariantNodeRegistered && bPlainNodeRegistered;
	}

	static void UnregisterTestNodes()
	{
		UnregisterTestNode<FVariantNodeTraits>();
		UnregisterTestNode<FEmptyVariantNodeTraits>();
		UnregisterTestNode<FPlainNodeTraits>();
	}

	template<typename NodeTraits>
	static Frontend::FNodeClassRegistryKey GetTestNodeKey()
	{
		return Frontend::FNodeClassRegistryKey(TOperator<NodeTraits>::GetNodeInfo());
	}

	// The registered class and a configuration the registry created for it.
	struct FTestNode
	{
		FMetasoundFrontendClass Class;
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration;

		bool IsValid() const
		{
			return Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>() != nullptr;
		}

		// The API is called through the base class, as the builder calls it.
		FMetaSoundFrontendNodeConfiguration& GetConfiguration()
		{
			return Configuration.GetMutable();
		}

		FMetaSoundDynamicInterfaceNodeConfiguration& GetDynamicConfiguration()
		{
			return Configuration.GetMutable<FMetaSoundDynamicInterfaceNodeConfiguration>();
		}

		// A node presenting the class with the current configuration, for an answer about the class.
		FMetasoundFrontendNode CreateClassLevelNode() const
		{
			return FMetasoundFrontendNode(Class, Configuration);
		}

		// The interface a node presents with the current configuration.
		FMetasoundFrontendClassInterface CreateClassInterface() const
		{
			const TInstancedStruct<FMetasoundFrontendClassInterface> Override = Configuration.Get().OverrideDefaultInterface(Class);
			return Override.IsValid() ? Override.Get() : Class.GetDefaultInterface();
		}
	};

	template<typename NodeTraits = FVariantNodeTraits>
	static FTestNode CreateRegistryTestNode()
	{
		FTestNode Node;
		Frontend::INodeClassRegistry& Registry = Frontend::INodeClassRegistry::GetChecked();
		const Frontend::FNodeClassRegistryKey Key = GetTestNodeKey<NodeTraits>();
		if (Registry.FindFrontendClassFromRegistered(Key, Node.Class))
		{
			Node.Configuration = Registry.CreateFrontendNodeConfiguration(Key);
		}
		return Node;
	}

	// The registry creates the node with every variant unset, so each test states the selections it needs.
	static FTestNode CreateTestNode(uint32 InNumChannels)
	{
		FTestNode Node = CreateRegistryTestNode();
		if (Node.IsValid())
		{
			FMetaSoundDynamicInterfaceNodeConfiguration& Configuration = Node.GetDynamicConfiguration();
			Configuration.SubInterfaceCounts.Reset();
			Configuration.SubInterfaceCounts.Add(ChannelsName, InNumChannels);
		}
		return Node;
	}

	// Every vertex of the Type variant on a node with InNumChannels Channels instances.
	static TArray<FTestVertex> GetTypeVariantVertices(int32 InNumChannels)
	{
		TArray<FTestVertex> Vertices;
		for (int32 Index = 0; Index < InNumChannels; ++Index)
		{
			Vertices.Add(GetInputVertex(GetInstanceName(DataInName, Index)));
			Vertices.Add(GetOutputVertex(GetInstanceName(DataOutName, Index)));
		}
		return Vertices;
	}

	static TArray<FString> DescribeVertices(const TArray<FTestVertex>& InVertices)
	{
		TArray<FString> Descriptions;
		for (const FTestVertex& Vertex : InVertices)
		{
			Descriptions.Add(DescribeVertex(Vertex));
		}
		return Descriptions;
	}

	static TArray<FString> GetChangedVertices(const TArray<FMetaSoundFrontendVertexDataTypeChange>& InChanges)
	{
		TArray<FString> Vertices;
		for (const FMetaSoundFrontendVertexDataTypeChange& Change : InChanges)
		{
			Vertices.Add(DescribeVertex(Change.VertexName, Change.Direction));
		}
		return Vertices;
	}

	static bool HaveSameVertices(TArray<FString> InLHS, TArray<FString> InRHS)
	{
		InLHS.Sort();
		InRHS.Sort();
		return InLHS == InRHS;
	}

	static const FMetasoundFrontendClassVertex* FindClassVertex(const FMetasoundFrontendClassInterface& InInterface, FName InVertexName,
		EVertexDirection InDirection)
	{
		auto HasName = [InVertexName](const FMetasoundFrontendClassVertex& InClassVertex)
		{
			return InClassVertex.Name == InVertexName;
		};

		if (InDirection == EVertexDirection::Input)
		{
			return InInterface.Inputs.FindByPredicate(HasName);
		}
		return InInterface.Outputs.FindByPredicate(HasName);
	}

	// Collects every vertex the applied class interface retypes, compared with the interface the node presents.
	// Returns false if the applied interface adds or removes a vertex.
	static bool FindRetypedVertices(const FMetasoundFrontendClassInterface& InBefore, const FMetasoundFrontendClassInterface& InAfter,
		TArray<FString>& OutRetyped)
	{
		OutRetyped.Reset();

		auto DiffVertices = [&OutRetyped, &InAfter](const auto& InBeforeVertices, int32 InNumAfterVertices, EVertexDirection InDirection) -> bool
		{
			if (InBeforeVertices.Num() != InNumAfterVertices)
			{
				return false;
			}

			for (const FMetasoundFrontendClassVertex& BeforeVertex : InBeforeVertices)
			{
				const FMetasoundFrontendClassVertex* AfterVertex = FindClassVertex(InAfter, BeforeVertex.Name, InDirection);
				if (!AfterVertex)
				{
					return false;
				}

				if (AfterVertex->TypeName != BeforeVertex.TypeName)
				{
					OutRetyped.Add(DescribeVertex(BeforeVertex.Name, InDirection));
				}
			}
			return true;
		};

		return DiffVertices(InBefore.Inputs, InAfter.Inputs.Num(), EVertexDirection::Input)
			&& DiffVertices(InBefore.Outputs, InAfter.Outputs.Num(), EVertexDirection::Output);
	}

	// Checks that the class interface gives every vertex in InVertices the data type InDataType.
	static bool HaveDataType(const FMetasoundFrontendClassInterface& InInterface, const TArray<FTestVertex>& InVertices, FName InDataType)
	{
		for (const FTestVertex& Vertex : InVertices)
		{
			const FMetasoundFrontendClassVertex* ClassVertex = FindClassVertex(InInterface, Vertex.Name, Vertex.Direction);
			if (!ClassVertex || ClassVertex->TypeName != InDataType)
			{
				return false;
			}
		}
		return true;
	}
}

TEST_CLASS(MetasoundDynamicInterfaceDataTypeApiTests, "Audio.Metasound.NodeConfig.DataTypeApi.Dynamic")
{
	bool bTestNodeRegistered = false;

	BEFORE_EACH()
	{
		bTestNodeRegistered = Metasound::Test::DynamicInterfaceDataTypeApi::RegisterTestNodes();
	}

	AFTER_EACH()
	{
		Metasound::Test::DynamicInterfaceDataTypeApi::UnregisterTestNodes();
	}

	// The answer depends only on the class interface, so a configuration the registry creates answers with no node.
	TEST_METHOD(ClassLevelQueryListsVariantDataTypes)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		FTestNode Node = CreateRegistryTestNode();
		ASSERT_THAT(IsTrue(Node.IsValid(), TEXT("The registry creates a dynamic interface configuration for the test node")));
		const FMetaSoundFrontendNodeConfiguration& Configuration = Node.GetConfiguration();
		const FMetasoundFrontendNode ClassLevelNode = Node.CreateClassLevelNode();

		struct FListedCase
		{
			FTestVertex Vertex;
			TArray<FName> DataTypes;
		};
		const FListedCase ListedCases[] =
		{
			{ GetInputVertex(DataInName), GetTypeVariantDataTypes() },
			{ GetOutputVertex(DataOutName), GetTypeVariantDataTypes() },
			{ GetInputVertex(GetInstanceName(DataInName, 1)), GetTypeVariantDataTypes() },
			// Beyond the default instance count but within the sub-interface's maximum, in both directions.
			{ GetOutputVertex(GetInstanceName(DataOutName, static_cast<int32>(ChannelsMax) - 1)), GetTypeVariantDataTypes() },
			{ GetInputVertex(GetInstanceName(DataInName, static_cast<int32>(ChannelsMax) - 1)), GetTypeVariantDataTypes() },
			{ GetOutputVertex(ModeOutName), GetModeVariantDataTypes() }
		};
		for (const FListedCase& Case : ListedCases)
		{
			const FMetaSoundFrontendSettableDataTypes Support =
				Configuration.GetSettableVertexDataTypes(Node.Class, ClassLevelNode, Case.Vertex.Name, Case.Vertex.Direction);
			ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Listed, Support.Kind, DescribeVertex(Case.Vertex)));
			ASSERT_THAT(AreEqual(Case.DataTypes, Support.ListedDataTypes, DescribeVertex(Case.Vertex)));
		}

		const FTestVertex FixedCases[] =
		{
			GetInputVertex(GainName),
			GetInputVertex(MissingName),
			// A variant vertex name in the other direction.
			GetOutputVertex(DataInName),
			GetInputVertex(DataOutName),
			// An instance the sub-interface's maximum does not allow, in both directions.
			GetInputVertex(GetInstanceName(DataInName, static_cast<int32>(ChannelsMax))),
			GetOutputVertex(GetInstanceName(DataOutName, static_cast<int32>(ChannelsMax))),
			// Only a sub-interface repeats its vertices.
			GetOutputVertex(GetInstanceName(ModeOutName, 1)),
			GetInputVertex(GetInstanceName(GainName, 1))
		};
		for (const FTestVertex& Vertex : FixedCases)
		{
			const FMetaSoundFrontendSettableDataTypes Support =
				Configuration.GetSettableVertexDataTypes(Node.Class, ClassLevelNode, Vertex.Name, Vertex.Direction);
			ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, Support.Kind, DescribeVertex(Vertex)));
			ASSERT_THAT(IsTrue(Support.ListedDataTypes.IsEmpty(),
				FString::Printf(TEXT("Fixed reports no data types for %s"), *DescribeVertex(Vertex))));
		}
	}

	// A node's selections and instance counts do not change which data types its vertices support.
	TEST_METHOD(NodeLevelQueryMatchesClassLevelQuery)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		FTestNode Node = CreateTestNode(3);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		Node.GetDynamicConfiguration().VariantSelections.Add(TypeVariantName, GetInt32DataTypeName());
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

		const FTestVertex Vertices[] =
		{
			GetInputVertex(GainName),
			GetInputVertex(GetInstanceName(DataInName, 2)),
			GetOutputVertex(GetInstanceName(DataOutName, 5)),
			GetOutputVertex(ModeOutName)
		};
		for (const FTestVertex& Vertex : Vertices)
		{
			const FMetaSoundFrontendSettableDataTypes ClassLevelSupport =
				Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, Node.CreateClassLevelNode(), Vertex.Name, Vertex.Direction);
			const FMetaSoundFrontendSettableDataTypes NodeLevelSupport =
				Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, CurrentNode, Vertex.Name, Vertex.Direction);
			ASSERT_THAT(AreEqual(ClassLevelSupport.Kind, NodeLevelSupport.Kind, DescribeVertex(Vertex)));
			ASSERT_THAT(AreEqual(ClassLevelSupport.ListedDataTypes, NodeLevelSupport.ListedDataTypes, DescribeVertex(Vertex)));
		}
	}

	TEST_METHOD(CanSetListsEveryVertexOfTheVariant)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		constexpr int32 NumChannels = 3;
		FTestNode Node = CreateTestNode(NumChannels);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);
		const TArray<FTestVertex> TypeVariantVertices = GetTypeVariantVertices(NumChannels);

		// Any vertex of the variant, in either direction and in any instance, reports the same vertices.
		const FTestVertex RequestedVertices[] =
		{
			GetInputVertex(DataInName),
			GetInputVertex(GetInstanceName(DataInName, NumChannels - 1)),
			GetOutputVertex(GetInstanceName(DataOutName, 1))
		};
		for (const FTestVertex& Requested : RequestedVertices)
		{
			// Seeded so the test sees the call replace the list rather than append to it.
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode, Requested.Name, Requested.Direction,
				GetInt32DataTypeName(), &Changes),
				DescribeVertex(Requested)));
			ASSERT_THAT(IsTrue(HaveSameVertices(DescribeVertices(TypeVariantVertices), GetChangedVertices(Changes)),
				FString::Printf(TEXT("Setting %s reports every vertex of the variant and no other"), *DescribeVertex(Requested))));
			for (const FMetaSoundFrontendVertexDataTypeChange& Change : Changes)
			{
				const FString ChangedVertex = DescribeVertex(Change.VertexName, Change.Direction);
				ASSERT_THAT(AreEqual(GetInt32DataTypeName(), Change.DataType, ChangedVertex));
				ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Change.Kind, ChangedVertex));
			}

			ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode, Requested.Name, Requested.Direction,
				GetInt32DataTypeName())));
		}

		// A variant outside the sub-interface reports only its own vertex.
		TArray<FMetaSoundFrontendVertexDataTypeChange> ModeChanges;
		ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode, ModeOutName, EVertexDirection::Output,
			GetBoolDataTypeName(), &ModeChanges)));
		ASSERT_THAT(AreEqual(1, ModeChanges.Num()));
		ASSERT_THAT(AreEqual(ModeOutName, ModeChanges[0].VertexName, TEXT("The change names the Mode vertex")));
		ASSERT_THAT(AreEqual(EVertexDirection::Output, ModeChanges[0].Direction, TEXT("The change names the Mode output")));
		ASSERT_THAT(AreEqual(GetBoolDataTypeName(), ModeChanges[0].DataType));

		// The check stores nothing.
		ASSERT_THAT(IsTrue(Node.GetDynamicConfiguration().VariantSelections.IsEmpty(), TEXT("CanSetVertexDataType selects nothing")));
	}

	TEST_METHOD(ChangeListCarriesDeclaredAccessTypes)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		constexpr int32 NumChannels = 3;
		FTestNode Node = CreateTestNode(NumChannels);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

		// Every instance copies the vertex the class declares, so each entry carries the declared vertex's access type.
		const FMetasoundFrontendClassVertex* DeclaredInput = FindClassVertex(Node.Class.GetDefaultInterface(), DataInName, EVertexDirection::Input);
		const FMetasoundFrontendClassVertex* DeclaredOutput =
			FindClassVertex(Node.Class.GetDefaultInterface(), DataOutName, EVertexDirection::Output);
		ASSERT_THAT(IsNotNull(DeclaredInput));
		ASSERT_THAT(IsNotNull(DeclaredOutput));
		ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Value, DeclaredInput->AccessType, TEXT("The class declares Data In as Value")));
		ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Reference, DeclaredOutput->AccessType,
			TEXT("The class declares Data Out as Reference")));

		for (const FName DataType : { GetFloatDataTypeName(), FName() })
		{
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode,
				DataInName, EVertexDirection::Input, DataType, &Changes)));
			ASSERT_THAT(AreEqual(2 * NumChannels, Changes.Num()));
			for (const FMetaSoundFrontendVertexDataTypeChange& Change : Changes)
			{
				const EMetasoundFrontendVertexAccessType DeclaredAccessType =
					(Change.Direction == EVertexDirection::Input) ? DeclaredInput->AccessType : DeclaredOutput->AccessType;
				ASSERT_THAT(AreEqual(DeclaredAccessType, Change.AccessType, DescribeVertex(Change.VertexName, Change.Direction)));
			}
		}
	}

	TEST_METHOD(TrySetRetypesExactlyTheChangeList)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		constexpr int32 NumChannels = 3;
		FTestNode Node = CreateTestNode(NumChannels);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		Node.GetDynamicConfiguration().VariantSelections.Add(ModeVariantName, GetBoolDataTypeName());

		// Unset to float, then float to int32: each step retypes the whole variant and nothing else.
		for (const FName DataType : { GetFloatDataTypeName(), GetInt32DataTypeName() })
		{
			const FMetasoundFrontendClassInterface Before = Node.CreateClassInterface();
			const FMetasoundFrontendNode BeforeNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, Before);
			const FTestVertex Requested = GetInputVertex(GetInstanceName(DataInName, 1));

			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, Requested.Name, Requested.Direction, DataType,
				&Changes)));

			const TInstancedStruct<FMetasoundFrontendClassInterface> After =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, Requested.Name, Requested.Direction, DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsTrue(After.IsValid(), TEXT("A successful set returns an interface")));

			const FName* Selection = Node.GetDynamicConfiguration().VariantSelections.Find(TypeVariantName);
			ASSERT_THAT(IsNotNull(Selection, TEXT("The set writes the variant's selection")));
			ASSERT_THAT(AreEqual(DataType, *Selection));
			ASSERT_THAT(AreEqual(2, Node.GetDynamicConfiguration().VariantSelections.Num(), TEXT("The other variant keeps its selection")));
			ASSERT_THAT(AreEqual(GetBoolDataTypeName(), Node.GetDynamicConfiguration().VariantSelections.FindRef(ModeVariantName)));
			ASSERT_THAT(AreEqual(static_cast<uint32>(NumChannels), Node.GetDynamicConfiguration().SubInterfaceCounts.FindRef(ChannelsName),
				TEXT("The set keeps the instance count")));

			TArray<FString> Retyped;
			ASSERT_THAT(IsTrue(FindRetypedVertices(Before, After.Get(), Retyped), TEXT("The returned interface adds and removes no vertex")));
			ASSERT_THAT(IsTrue(HaveSameVertices(GetChangedVertices(Changes), Retyped),
				TEXT("The returned interface retypes exactly the change list")));

			for (const FMetaSoundFrontendVertexDataTypeChange& Change : Changes)
			{
				const FString ChangedVertex = DescribeVertex(Change.VertexName, Change.Direction);
				const FMetasoundFrontendClassVertex* ClassVertex = FindClassVertex(After.Get(), Change.VertexName, Change.Direction);
				ASSERT_THAT(IsNotNull(ClassVertex, ChangedVertex));
				ASSERT_THAT(AreEqual(Change.DataType, ClassVertex->TypeName, ChangedVertex));
				ASSERT_THAT(AreEqual(Change.AccessType, ClassVertex->AccessType, ChangedVertex));
			}
		}
	}

	TEST_METHOD(UnsupportedDataTypeLeavesConfigurationUnchanged)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		constexpr int32 NumChannels = 3;
		FTestNode Node = CreateTestNode(NumChannels);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		Node.GetDynamicConfiguration().VariantSelections.Add(TypeVariantName, GetFloatDataTypeName());
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);
		const TMap<FName, FName> SelectionsBefore = Node.GetDynamicConfiguration().VariantSelections;
		const TMap<FName, uint32> CountsBefore = Node.GetDynamicConfiguration().SubInterfaceCounts;

		struct FRefusedCase
		{
			const TCHAR* Description = TEXT("");
			FTestVertex Vertex;
			FName DataType;
		};
		const FRefusedCase RefusedCases[] =
		{
			{ TEXT("A registered data type the variant does not list"), GetInputVertex(GetInstanceName(DataInName, 2)), GetBoolDataTypeName() },
			{ TEXT("An unregistered data type"), GetOutputVertex(DataOutName), GetUnregisteredDataTypeName() },
			{ TEXT("Another variant's data type"), GetOutputVertex(ModeOutName), GetFloatDataTypeName() },
			{ TEXT("A fixed vertex"), GetInputVertex(GainName), GetFloatDataTypeName() },
			{ TEXT("Unsetting a fixed vertex"), GetInputVertex(GainName), FName() }
		};
		for (const FRefusedCase& Case : RefusedCases)
		{
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsFalse(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode, Case.Vertex.Name, Case.Vertex.Direction,
				Case.DataType, &Changes),
				Case.Description));
			ASSERT_THAT(IsTrue(Changes.IsEmpty(), FString::Printf(TEXT("%s reports no changes"), Case.Description)));

			const TInstancedStruct<FMetasoundFrontendClassInterface> Result =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, CurrentNode, Case.Vertex.Name, Case.Vertex.Direction, Case.DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsFalse(Result.IsValid(), FString::Printf(TEXT("%s returns no interface"), Case.Description)));
			ASSERT_THAT(IsTrue(SelectionsBefore.OrderIndependentCompareEqual(Node.GetDynamicConfiguration().VariantSelections),
				FString::Printf(TEXT("%s leaves the selections unchanged"), Case.Description)));
			ASSERT_THAT(IsTrue(CountsBefore.OrderIndependentCompareEqual(Node.GetDynamicConfiguration().SubInterfaceCounts),
				FString::Printf(TEXT("%s leaves the instance counts unchanged"), Case.Description)));
		}
	}

	TEST_METHOD(NoneUnsetsTheVariant)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		constexpr int32 NumChannels = 2;
		FTestNode Node = CreateTestNode(NumChannels);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		Node.GetDynamicConfiguration().VariantSelections.Add(TypeVariantName, GetInt32DataTypeName());
		Node.GetDynamicConfiguration().VariantSelections.Add(ModeVariantName, GetBoolDataTypeName());
		const FTestVertex Requested = GetOutputVertex(GetInstanceName(DataOutName, 1));
		const TArray<FTestVertex> TypeVariantVertices = GetTypeVariantVertices(NumChannels);

		const FMetasoundFrontendClassInterface Before = Node.CreateClassInterface();
		const FMetasoundFrontendNode BeforeNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, Before);
		TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
		ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, Requested.Name, Requested.Direction, NAME_None,
			&Changes)));
		ASSERT_THAT(IsTrue(HaveSameVertices(DescribeVertices(TypeVariantVertices), GetChangedVertices(Changes)),
			TEXT("Unsetting reports every vertex of the variant")));
		for (const FMetaSoundFrontendVertexDataTypeChange& Change : Changes)
		{
			ASSERT_THAT(IsTrue(Change.DataType.IsNone(),
				FString::Printf(TEXT("%s is unset"), *DescribeVertex(Change.VertexName, Change.Direction))));
		}

		const TInstancedStruct<FMetasoundFrontendClassInterface> After =
			Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, Requested.Name, Requested.Direction, NAME_None)
				? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
		ASSERT_THAT(IsTrue(After.IsValid()));
		ASSERT_THAT(IsFalse(Node.GetDynamicConfiguration().VariantSelections.Contains(TypeVariantName), TEXT("Unsetting removes the selection")));
		ASSERT_THAT(AreEqual(GetBoolDataTypeName(), Node.GetDynamicConfiguration().VariantSelections.FindRef(ModeVariantName),
			TEXT("The other variant keeps its selection")));
		ASSERT_THAT(IsTrue(HaveDataType(After.Get(), TypeVariantVertices, NAME_None), TEXT("Every vertex of the variant is unset")));
		ASSERT_THAT(IsTrue(HaveDataType(After.Get(), { GetOutputVertex(ModeOutName) }, GetBoolDataTypeName()), TEXT("The other variant keeps its data type")));
		ASSERT_THAT(IsTrue(HaveDataType(After.Get(), { GetInputVertex(GainName) }, GetFloatDataTypeName()), TEXT("The fixed vertex keeps its data type")));

		TArray<FString> Retyped;
		ASSERT_THAT(IsTrue(FindRetypedVertices(Before, After.Get(), Retyped), TEXT("Unsetting adds and removes no vertex")));
		ASSERT_THAT(IsTrue(HaveSameVertices(DescribeVertices(TypeVariantVertices), Retyped), TEXT("Unsetting retypes exactly the variant")));

		// Unsetting an unset variant succeeds and stores nothing.
		const FMetasoundFrontendClassInterface Unset = Node.CreateClassInterface();
		const FMetasoundFrontendNode UnsetNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, Unset);
		const TInstancedStruct<FMetasoundFrontendClassInterface> UnsetAgain =
			Node.GetConfiguration().TrySetVertexDataType(Node.Class, UnsetNode, Requested.Name, Requested.Direction, NAME_None)
				? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
		ASSERT_THAT(IsFalse(Node.GetDynamicConfiguration().VariantSelections.Contains(TypeVariantName)));
		ASSERT_THAT(IsTrue(UnsetAgain.IsValid() && HaveDataType(UnsetAgain.Get(), TypeVariantVertices, NAME_None)));
	}

	TEST_METHOD(SubInterfaceInstancesShareOneSelection)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		constexpr int32 NumChannels = 4;
		FTestNode Node = CreateTestNode(NumChannels);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const TArray<FTestVertex> TypeVariantVertices = GetTypeVariantVertices(NumChannels);

		// Set through the last input instance, then through a middle output instance.
		struct FSetCase
		{
			FTestVertex Vertex;
			FName DataType;
		};
		const FSetCase SetCases[] =
		{
			{ GetInputVertex(GetInstanceName(DataInName, NumChannels - 1)), GetInt32DataTypeName() },
			{ GetOutputVertex(GetInstanceName(DataOutName, 2)), GetFloatDataTypeName() }
		};
		for (const FSetCase& Case : SetCases)
		{
			const FMetasoundFrontendClassInterface Before = Node.CreateClassInterface();
			const FMetasoundFrontendNode BeforeNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, Before);
			const TInstancedStruct<FMetasoundFrontendClassInterface> After =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, Case.Vertex.Name, Case.Vertex.Direction, Case.DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsTrue(After.IsValid(), DescribeVertex(Case.Vertex)));

			const TMap<FName, FName>& Selections = Node.GetDynamicConfiguration().VariantSelections;
			ASSERT_THAT(AreEqual(1, Selections.Num(), TEXT("All instances share one selection")));
			ASSERT_THAT(AreEqual(Case.DataType, Selections.FindRef(TypeVariantName), TEXT("The selection is keyed by variant name")));
			ASSERT_THAT(IsTrue(HaveDataType(After.Get(), TypeVariantVertices, Case.DataType), TEXT("Every instance takes the data type")));
		}
	}

	// The setter keeps the configured instance counts, so it cannot set a vertex the configured interface lacks.
	TEST_METHOD(RefusesAVertexTheConfiguredInterfaceDoesNotHave)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		constexpr int32 NumChannels = 2;
		FTestNode Node = CreateTestNode(NumChannels);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

		const FTestVertex MissingVertices[] =
		{
			// The sub-interface allows this instance, but the configuration has only NumChannels of them.
			GetInputVertex(GetInstanceName(DataInName, NumChannels)),
			GetOutputVertex(GetInstanceName(ModeOutName, 1)),
			GetOutputVertex(DataInName),
			GetInputVertex(MissingName)
		};
		for (const FTestVertex& Vertex : MissingVertices)
		{
			for (const FName DataType : { GetFloatDataTypeName(), FName() })
			{
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				Changes.AddDefaulted();
				ASSERT_THAT(IsFalse(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode, Vertex.Name, Vertex.Direction,
					DataType, &Changes),
					DescribeVertex(Vertex)));
				ASSERT_THAT(IsTrue(Changes.IsEmpty(), DescribeVertex(Vertex)));

				const TInstancedStruct<FMetasoundFrontendClassInterface> Result =
					Node.GetConfiguration().TrySetVertexDataType(Node.Class, CurrentNode, Vertex.Name, Vertex.Direction, DataType)
						? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				ASSERT_THAT(IsFalse(Result.IsValid(), DescribeVertex(Vertex)));
				ASSERT_THAT(IsTrue(Node.GetDynamicConfiguration().VariantSelections.IsEmpty(), DescribeVertex(Vertex)));
			}
		}
	}

	// A class the registry does not hold has no class interface to answer from.
	TEST_METHOD(UnregisteredClassIsFixed)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		FTestNode Node = CreateTestNode(ChannelsDefault);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

		FMetasoundFrontendClass UnregisteredClass = Node.Class;
		UnregisteredClass.Metadata.SetClassName(FMetasoundFrontendClassName{ "Test", "DynamicInterfaceDataTypeApiUnregistered", "" });
		const FTestVertex Vertex = GetInputVertex(DataInName);

		// A node built from the unregistered class would log the failed interface lookup, so the query uses the node built above.
		const FMetaSoundFrontendSettableDataTypes Support =
			Node.GetConfiguration().GetSettableVertexDataTypes(UnregisteredClass, CurrentNode, Vertex.Name, Vertex.Direction);
		ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, Support.Kind));
		ASSERT_THAT(IsTrue(Support.ListedDataTypes.IsEmpty()));
		ASSERT_THAT(IsFalse(Node.GetConfiguration().CanSetVertexDataType(UnregisteredClass, CurrentNode, Vertex.Name, Vertex.Direction,
			GetFloatDataTypeName())));

		ASSERT_THAT(IsFalse(Node.GetConfiguration().TrySetVertexDataType(UnregisteredClass, CurrentNode, Vertex.Name, Vertex.Direction,
			GetFloatDataTypeName())));
		ASSERT_THAT(IsTrue(Node.GetDynamicConfiguration().VariantSelections.IsEmpty()));
	}

	// The builder picks the data type to set through FindSettableVertexDataType. It asks the configuration about the vertex
	// the edge lands on. A later sub-interface instance must resolve through it.
	TEST_METHOD(FindSettableVertexDataTypeResolvesAnInstanceVertex)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		constexpr int32 NumChannels = 3;
		FTestNode Node = CreateTestNode(NumChannels);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

		struct FFindCase
		{
			FTestVertex Vertex;
			FName ConnectedDataType;
			FName Expected;
		};
		const FFindCase FindCases[] =
		{
			{ GetInputVertex(GetInstanceName(DataInName, 1)), GetInt32DataTypeName(), GetInt32DataTypeName() },
			{ GetOutputVertex(GetInstanceName(DataOutName, NumChannels - 1)), GetFloatDataTypeName(), GetFloatDataTypeName() },
			// Neither listed nor castable to a listed data type.
			{ GetInputVertex(GetInstanceName(DataInName, 1)), GetBoolDataTypeName(), NAME_None },
			{ GetInputVertex(GainName), GetFloatDataTypeName(), NAME_None }
		};
		for (const FFindCase& Case : FindCases)
		{
			const FName Found = Node.GetConfiguration().FindSettableVertexDataType(Node.Class, CurrentNode, Case.Vertex.Name, Case.Vertex.Direction,
				Case.ConnectedDataType);
			ASSERT_THAT(AreEqual(Case.Expected, Found, DescribeVertex(Case.Vertex)));
			if (!Found.IsNone())
			{
				ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode, Case.Vertex.Name, Case.Vertex.Direction,
					Found),
					FString::Printf(TEXT("The data type found for %s can be set"), *DescribeVertex(Case.Vertex))));
			}
		}
	}

	// A variant with no data types offers nothing to set, so it reports Fixed and cannot be set or unset.
	TEST_METHOD(VariantWithoutDataTypesIsFixed)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		FTestNode Node = CreateRegistryTestNode<FEmptyVariantNodeTraits>();
		ASSERT_THAT(IsTrue(Node.IsValid(), TEXT("The registry creates a dynamic interface configuration for the empty variant node")));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);
		const TMap<FName, FName> SelectionsBefore = Node.GetDynamicConfiguration().VariantSelections;
		const FTestVertex Vertex = GetOutputVertex(EmptyOutName);

		const FMetaSoundFrontendSettableDataTypes ClassLevelSupport =
			Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, Node.CreateClassLevelNode(), Vertex.Name, Vertex.Direction);
		ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, ClassLevelSupport.Kind));
		ASSERT_THAT(IsTrue(ClassLevelSupport.ListedDataTypes.IsEmpty(), TEXT("Fixed reports no data types")));

		const FMetaSoundFrontendSettableDataTypes NodeLevelSupport =
			Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, CurrentNode, Vertex.Name, Vertex.Direction);
		ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, NodeLevelSupport.Kind));
		ASSERT_THAT(IsTrue(NodeLevelSupport.ListedDataTypes.IsEmpty(), TEXT("Fixed reports no data types")));

		for (const FName DataType : { GetFloatDataTypeName(), FName() })
		{
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsFalse(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode, Vertex.Name, Vertex.Direction, DataType,
				&Changes)));
			ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("A refused data type reports no changes")));

			const TInstancedStruct<FMetasoundFrontendClassInterface> Result =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, CurrentNode, Vertex.Name, Vertex.Direction, DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsFalse(Result.IsValid(), TEXT("A refused set returns no interface")));
			ASSERT_THAT(IsTrue(SelectionsBefore.OrderIndependentCompareEqual(Node.GetDynamicConfiguration().VariantSelections),
				TEXT("A refused set leaves the selections unchanged")));
		}
	}

	// The configuration shapes a class only if it declares sub-interfaces or variants. Any other class keeps every
	// vertex data type it declares.
	TEST_METHOD(ClassWithoutVariantsOrSubInterfacesIsFixed)
	{
		using namespace Metasound;
		using namespace Metasound::Test::DynamicInterfaceDataTypeApi;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test nodes registered in BEFORE_EACH")));
		FTestNode Node = CreateRegistryTestNode<FPlainNodeTraits>();
		ASSERT_THAT(IsTrue(Node.IsValid(), TEXT("The registry creates a dynamic interface configuration for the plain node")));
		// The configuration does not override the class's interface, so the node presents it.
		const FMetasoundFrontendClassInterface& CurrentInterface = Node.Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

		for (const FTestVertex& Vertex : { GetInputVertex(GainName), GetOutputVertex(PlainOutName) })
		{
			const FMetaSoundFrontendSettableDataTypes ClassLevelSupport =
				Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, Node.CreateClassLevelNode(), Vertex.Name, Vertex.Direction);
			ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, ClassLevelSupport.Kind, DescribeVertex(Vertex)));
			ASSERT_THAT(IsTrue(ClassLevelSupport.ListedDataTypes.IsEmpty(), DescribeVertex(Vertex)));

			const FMetaSoundFrontendSettableDataTypes NodeLevelSupport =
				Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, CurrentNode, Vertex.Name, Vertex.Direction);
			ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, NodeLevelSupport.Kind, DescribeVertex(Vertex)));
			ASSERT_THAT(IsTrue(NodeLevelSupport.ListedDataTypes.IsEmpty(), DescribeVertex(Vertex)));

			for (const FName DataType : { GetFloatDataTypeName(), FName() })
			{
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				Changes.AddDefaulted();
				ASSERT_THAT(IsFalse(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode, Vertex.Name, Vertex.Direction,
					DataType, &Changes),
					DescribeVertex(Vertex)));
				ASSERT_THAT(IsTrue(Changes.IsEmpty(), DescribeVertex(Vertex)));

				const TInstancedStruct<FMetasoundFrontendClassInterface> Result =
					Node.GetConfiguration().TrySetVertexDataType(Node.Class, CurrentNode, Vertex.Name, Vertex.Direction, DataType)
						? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				ASSERT_THAT(IsFalse(Result.IsValid(), DescribeVertex(Vertex)));
				ASSERT_THAT(IsTrue(Node.GetDynamicConfiguration().VariantSelections.IsEmpty(), DescribeVertex(Vertex)));
			}
		}
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
