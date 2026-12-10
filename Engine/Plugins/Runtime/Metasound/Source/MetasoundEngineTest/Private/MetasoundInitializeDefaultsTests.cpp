// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDataReference.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetaSoundPolyTestNode.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"

// Covers InitializeDefaults on node configurations, the creation paths that run it, the unset state a new node starts in, and the
// node literal a configuration change drops when it retypes an input.

namespace Metasound::Test::InitializeDefaults
{
	static const FName ChannelsName = "Channels";
	static const FName BelowMinName = "Below Min";
	static const FName AboveMaxName = "Above Max";
	static const FName TypeVariantName = "Type";
	static const FName AbstractFirstVariantName = "Abstract First";
	static const FVertexName GainName = "Gain";
	static const FVertexName DataInName = "Data In";
	static const FVertexName DataOutName = "Data Out";
	static const FVertexName BelowMinInName = "Below Min In";
	static const FVertexName AboveMaxOutName = "Above Max Out";
	static const FVertexName AbstractFirstOutName = "Abstract First Out";

	// The counts InitializeDefaults gives the test node. They are stated apart from the declarations, so the tests check the clamp
	// rather than repeat it.
	static constexpr uint32 ChannelsDefaultCount = 3;
	static constexpr uint32 BelowMinDefaultCount = 4;
	static constexpr uint32 AboveMaxDefaultCount = 2;

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetInt32DataTypeName()
	{
		return GetMetasoundDataTypeName<int32>();
	}

	static FName GetTimeDataTypeName()
	{
		return GetMetasoundDataTypeName<FTime>();
	}

	static FName GetUnsetDataTypeName()
	{
		return GVariantDataTypeName;
	}

	static FName GetAbstractDataTypeName()
	{
		return PolyTestNode::GetDataTypeName(EMetaSoundPolyTestType::Base);
	}

	// A list led by an abstract data type. An abstract data type cannot be instantiated.
	static TArray<FName> GetAbstractFirstDataTypes()
	{
		return { GetAbstractDataTypeName(), GetInt32DataTypeName(), GetFloatDataTypeName() };
	}

	// A fixed Gain input; a Channels sub-interface with a default count inside its range, and a Data In input and a Data Out
	// output sharing the Type variant; a Below Min sub-interface with a default count below its minimum; an Above Max
	// sub-interface with a default count above its maximum; and an Abstract First Out output with a variant listing an
	// abstract data type first.
	static FClassInterface MakeTestClassInterface()
	{
		return CreateClassInterface(
			TInputDataVertex<float>(GainName, FDataVertexMetadata{ INVTEXT("Gain") }),
			FSubInterfaceDescription{ ChannelsName, 1, 8, 3 },
			FSubInterfaceDescription{ BelowMinName, 4, 6, 1 },
			FSubInterfaceDescription{ AboveMaxName, 1, 2, 5 },
			FSubInterface(FLazyName(ChannelsName),
				TInputVariantVertex<float, FTime, int32>(DataInName, TypeVariantName, FDataVertexMetadata{ INVTEXT("Data input") })
			),
			FSubInterface(FLazyName(ChannelsName),
				TOutputVariantVertex<float, FTime, int32>(DataOutName, TypeVariantName, FDataVertexMetadata{ INVTEXT("Data output") })
			),
			FSubInterface(FLazyName(BelowMinName),
				TInputDataVertex<float>(BelowMinInName, FDataVertexMetadata{ INVTEXT("Below min input") })
			),
			FSubInterface(FLazyName(AboveMaxName),
				TOutputDataVertex<float>(AboveMaxOutName, FDataVertexMetadata{ INVTEXT("Above max output") })
			),
			FOutputVariantVertex(AbstractFirstOutName, AbstractFirstVariantName, GetAbstractFirstDataTypes(),
				FDataVertexMetadata{ INVTEXT("Abstract first output") }, EVertexAccessType::Reference)
		);
	}

	class FOperator : public FNoOpOperator
	{
	public:
		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto Create = []() -> FNodeClassMetadata
			{
				return FNodeClassMetadata
				{
					FNodeClassName{ "Test", "InitializeDefaults", "" },
					1, // Major Version
					0, // Minor Version
					INVTEXT("Initialize Defaults Test"),
					INVTEXT("Test node for InitializeDefaults on a dynamic interface configuration"),
					{}, // Author
					{}, // Prompt if missing
					MakeTestClassInterface(),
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
			return MakeUnique<FOperator>();
		}
	};

	using FNode = TNodeFacade<FOperator>;

	// Registered only while a test runs: the operator binds no vertex, so the automated node sweep would fail the node.
	static bool RegisterTestNode()
	{
		return Frontend::RegisterNode<FNode, FMetaSoundDynamicInterfaceNodeConfiguration>(
			FOperator::GetNodeInfo(), Frontend::FModuleInfo{ TEXT("Metasound"), TEXT("MetasoundEngineTest") });
	}

	static void UnregisterTestNode()
	{
		Frontend::UnregisterNode(FOperator::GetNodeInfo(), Frontend::FModuleInfo{ TEXT("Metasound"), TEXT("MetasoundEngineTest") });
	}

	static Frontend::FNodeClassRegistryKey GetTestNodeKey()
	{
		return Frontend::FNodeClassRegistryKey(FOperator::GetNodeInfo());
	}

	static FMetasoundFrontendClassName GetTestNodeClassName()
	{
		return FMetasoundFrontendClassName(FOperator::GetNodeInfo().ClassName);
	}

	static Frontend::FNodeClassRegistryKey GetPolyTestNodeKey()
	{
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, PolyTestNode::NodeClassName, 1, 0);
	}

	static bool FindTestNodeClass(FMetasoundFrontendClass& OutClass)
	{
		return Frontend::INodeClassRegistry::GetChecked().FindFrontendClassFromRegistered(GetTestNodeKey(), OutClass);
	}

	static const FSubInterfaceDescription* FindSubInterface(const FClassInterface& InClassInterface, FName InName)
	{
		return InClassInterface.GetSubInterfaceDescriptions().FindByPredicate([InName](const FSubInterfaceDescription& InDescription)
		{
			return InDescription.SubInterfaceName == InName;
		});
	}

	static TMap<FName, uint32> GetDefaultCounts()
	{
		return { { ChannelsName, ChannelsDefaultCount }, { BelowMinName, BelowMinDefaultCount }, { AboveMaxName, AboveMaxDefaultCount } };
	}

	static FString DescribeSelections(const TMap<FName, FName>& InSelections)
	{
		TArray<FString> Entries;
		for (const TPair<FName, FName>& Selection : InSelections)
		{
			Entries.Add(FString::Printf(TEXT("%s=%s"), *Selection.Key.ToString(), *Selection.Value.ToString()));
		}
		Entries.Sort();
		return FString::Join(Entries, TEXT(", "));
	}

	static FString DescribeCounts(const TMap<FName, uint32>& InCounts)
	{
		TArray<FString> Entries;
		for (const TPair<FName, uint32>& Count : InCounts)
		{
			Entries.Add(FString::Printf(TEXT("%s=%u"), *Count.Key.ToString(), Count.Value));
		}
		Entries.Sort();
		return FString::Join(Entries, TEXT(", "));
	}

	// Empty if InConfiguration is a dynamic interface configuration holding exactly the test node's defaults: no selection and
	// the clamped counts. Otherwise the first difference.
	static FString FindDefaultsMismatch(const TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InConfiguration)
	{
		const FMetaSoundDynamicInterfaceNodeConfiguration* Configuration = InConfiguration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		if (!Configuration)
		{
			return TEXT("The configuration is not a dynamic interface configuration");
		}

		if (!Configuration->VariantSelections.IsEmpty())
		{
			return FString::Printf(TEXT("The selections are {%s}, expected none"), *DescribeSelections(Configuration->VariantSelections));
		}

		if (!GetDefaultCounts().OrderIndependentCompareEqual(Configuration->SubInterfaceCounts))
		{
			return FString::Printf(TEXT("The counts are {%s}, expected {%s}"),
				*DescribeCounts(Configuration->SubInterfaceCounts), *DescribeCounts(GetDefaultCounts()));
		}

		return FString();
	}

	struct FExpectedVertices
	{
		FVertexName DeclaredName;
		int32 Num = 0;
		FName DataType;
	};

	// Empty if InVertices are exactly the instances InExpected lists, each with its listed data type, otherwise the first difference.
	static FString FindVertexMismatch(const TArray<FMetasoundFrontendVertex>& InVertices, TConstArrayView<FExpectedVertices> InExpected,
		const TCHAR* InDirection)
	{
		int32 NumExpected = 0;
		for (const FExpectedVertices& Expected : InExpected)
		{
			NumExpected += Expected.Num;

			int32 NumFound = 0;
			for (const FMetasoundFrontendVertex& Vertex : InVertices)
			{
				// Sub-interface instances share the declared name and differ by name number.
				if (FName(Vertex.Name, NAME_NO_NUMBER_INTERNAL) == Expected.DeclaredName)
				{
					++NumFound;
					if (Vertex.TypeName != Expected.DataType)
					{
						return FString::Printf(TEXT("The %s %s has data type %s, expected %s"), InDirection, *Vertex.Name.ToString(),
							*Vertex.TypeName.ToString(), *Expected.DataType.ToString());
					}
				}
			}

			if (NumFound != Expected.Num)
			{
				return FString::Printf(TEXT("Found %d instances of the %s %s, expected %d"), NumFound, InDirection,
					*Expected.DeclaredName.ToString(), Expected.Num);
			}
		}

		if (InVertices.Num() != NumExpected)
		{
			return FString::Printf(TEXT("Found %d %s vertices, expected %d"), InVertices.Num(), InDirection, NumExpected);
		}

		return FString();
	}

	// Empty if InInterface has the vertices and data types the test node's defaults give it, otherwise the first difference. Every
	// variant vertex has the unset data type and every other vertex keeps its declared data type. InTypeVariantDataType is the data
	// type expected on the vertices of the Type variant.
	static FString FindDefaultInterfaceMismatch(const FMetasoundFrontendNodeInterface& InInterface,
		FName InTypeVariantDataType = GetUnsetDataTypeName())
	{
		const FExpectedVertices ExpectedInputs[] =
		{
			{ GainName, 1, GetFloatDataTypeName() },
			{ DataInName, static_cast<int32>(ChannelsDefaultCount), InTypeVariantDataType },
			{ BelowMinInName, static_cast<int32>(BelowMinDefaultCount), GetFloatDataTypeName() }
		};
		const FExpectedVertices ExpectedOutputs[] =
		{
			{ DataOutName, static_cast<int32>(ChannelsDefaultCount), InTypeVariantDataType },
			{ AboveMaxOutName, static_cast<int32>(AboveMaxDefaultCount), GetFloatDataTypeName() },
			{ AbstractFirstOutName, 1, GetUnsetDataTypeName() }
		};

		const FString InputMismatch = FindVertexMismatch(InInterface.Inputs, ExpectedInputs, TEXT("input"));
		if (!InputMismatch.IsEmpty())
		{
			return InputMismatch;
		}
		return FindVertexMismatch(InInterface.Outputs, ExpectedOutputs, TEXT("output"));
	}

	// Selects InDataType for the Type variant through the builder. The builder applies the configuration to the node's interface.
	static bool SetDataTypeSelection(FMetaSoundFrontendDocumentBuilder& InBuilder, const FGuid& InNodeID, FName InDataType)
	{
		const FMetasoundFrontendNode* Node = InBuilder.FindNode(InNodeID);
		if (!Node || !Node->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>())
		{
			return false;
		}

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = Node->Configuration;
		Configuration.GetMutable<FMetaSoundDynamicInterfaceNodeConfiguration>().VariantSelections.Add(TypeVariantName, InDataType);
		return InBuilder.SetNodeConfiguration(InNodeID, MoveTemp(Configuration));
	}
}

TEST_CLASS(MetasoundNodeConfigInitializeDefaultsTests, "Audio.Metasound.DynamicInterfaceNodeConfig.InitializeDefaults")
{
	bool bTestNodeRegistered = false;
	bool bPolyTestNodeRegistered = false;

	BEFORE_EACH()
	{
		bTestNodeRegistered = Metasound::Test::InitializeDefaults::RegisterTestNode();
		bPolyTestNodeRegistered = Metasound::Test::PolyTestNode::RegisterTestNode();
	}

	AFTER_EACH()
	{
		Metasound::Test::PolyTestNode::UnregisterTestNode();
		Metasound::Test::InitializeDefaults::UnregisterTestNode();
	}

	TEST_METHOD(BaseLeavesNonDynamicConfigurationUnchanged)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bPolyTestNodeRegistered, TEXT("PolyTestNode registered in BEFORE_EACH")));
		Frontend::INodeClassRegistry& Registry = Frontend::INodeClassRegistry::GetChecked();

		// The registry runs InitializeDefaults on every configuration it creates.
		const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Created = Registry.CreateFrontendNodeConfiguration(GetPolyTestNodeKey());
		ASSERT_THAT(IsNotNull(Created.GetPtr<FMetaSoundPolyTestNodeConfiguration>(), TEXT("The registry creates the poly test configuration")));
		ASSERT_THAT(IsTrue(Created == TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundPolyTestNodeConfiguration>(),
			TEXT("The registry-created configuration equals a default-constructed one")));

		FMetasoundFrontendClass PolyClass;
		ASSERT_THAT(IsTrue(Registry.FindFrontendClassFromRegistered(GetPolyTestNodeKey(), PolyClass)));

		// Not the default value, so a call that reset the configuration would show.
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration =
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundPolyTestNodeConfiguration>();
		Configuration.GetMutable<FMetaSoundPolyTestNodeConfiguration>().SelectedType = EMetaSoundPolyTestType::DerivedB;
		const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Before = Configuration;

		Configuration.GetMutable().InitializeDefaults(PolyClass);
		ASSERT_THAT(IsTrue(Configuration == Before, TEXT("InitializeDefaults leaves a configuration without an override unchanged")));
	}

	// The dynamic override calls the base before applying its own defaults. The base does nothing, so no test can observe that call.
	TEST_METHOD(BaseAppliesNoDynamicDefaults)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));
		FMetasoundFrontendClass Class;
		ASSERT_THAT(IsTrue(FindTestNodeClass(Class), TEXT("The registry holds the test node class")));

		// The class declares sub-interfaces, so the dynamic defaults would fill the counts if the base applied them.
		FMetaSoundDynamicInterfaceNodeConfiguration Empty;
		Empty.FMetaSoundFrontendNodeConfiguration::InitializeDefaults(Class);
		ASSERT_THAT(IsTrue(Empty.VariantSelections.IsEmpty(), FString::Printf(TEXT("The base selects nothing, found {%s}"),
			*DescribeSelections(Empty.VariantSelections))));
		ASSERT_THAT(IsTrue(Empty.SubInterfaceCounts.IsEmpty(), FString::Printf(TEXT("The base sets no count, found {%s}"),
			*DescribeCounts(Empty.SubInterfaceCounts))));

		FMetaSoundDynamicInterfaceNodeConfiguration Filled;
		Filled.VariantSelections.Add(TypeVariantName, GetTimeDataTypeName());
		Filled.SubInterfaceCounts.Add(ChannelsName, 5);
		const TMap<FName, FName> SelectionsBefore = Filled.VariantSelections;
		const TMap<FName, uint32> CountsBefore = Filled.SubInterfaceCounts;
		Filled.FMetaSoundFrontendNodeConfiguration::InitializeDefaults(Class);
		ASSERT_THAT(IsTrue(SelectionsBefore.OrderIndependentCompareEqual(Filled.VariantSelections),
			TEXT("The base leaves the selections unchanged")));
		ASSERT_THAT(IsTrue(CountsBefore.OrderIndependentCompareEqual(Filled.SubInterfaceCounts), TEXT("The base leaves the counts unchanged")));
	}

	TEST_METHOD(CountsDefaultToClampedNumDefault)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));
		FMetasoundFrontendClass Class;
		ASSERT_THAT(IsTrue(FindTestNodeClass(Class), TEXT("The registry holds the test node class")));

		// The clamp shows only for a default count outside its range, so the class must declare one on each side.
		FClassInterface ClassInterface;
		ASSERT_THAT(IsTrue(Frontend::INodeClassRegistry::GetChecked().FindClassInterface(GetTestNodeKey(), ClassInterface)));
		const FSubInterfaceDescription* BelowMin = FindSubInterface(ClassInterface, BelowMinName);
		const FSubInterfaceDescription* AboveMax = FindSubInterface(ClassInterface, AboveMaxName);
		ASSERT_THAT(IsNotNull(BelowMin));
		ASSERT_THAT(IsNotNull(AboveMax));
		ASSERT_THAT(IsTrue(BelowMin->NumDefault < BelowMin->Min, TEXT("Below Min declares a default count below its minimum")));
		ASSERT_THAT(IsTrue(AboveMax->NumDefault > AboveMax->Max, TEXT("Above Max declares a default count above its maximum")));

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration =
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundDynamicInterfaceNodeConfiguration>();
		Configuration.GetMutable().InitializeDefaults(Class);

		const TMap<FName, uint32>& Counts = Configuration.Get<FMetaSoundDynamicInterfaceNodeConfiguration>().SubInterfaceCounts;
		ASSERT_THAT(AreEqual(3, Counts.Num(), FString::Printf(TEXT("Every sub-interface gets a count, found {%s}"), *DescribeCounts(Counts))));
		ASSERT_THAT(AreEqual(ChannelsDefaultCount, Counts.FindRef(ChannelsName), TEXT("A default inside the range is kept")));
		ASSERT_THAT(AreEqual(BelowMinDefaultCount, Counts.FindRef(BelowMinName), TEXT("A default below the range is raised to the minimum")));
		ASSERT_THAT(AreEqual(AboveMaxDefaultCount, Counts.FindRef(AboveMaxName), TEXT("A default above the range is lowered to the maximum")));
	}

	TEST_METHOD(VariantsAreLeftUnset)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));
		FMetasoundFrontendClass Class;
		ASSERT_THAT(IsTrue(FindTestNodeClass(Class), TEXT("The registry holds the test node class")));

		// One variant lists a concrete data type first and the other an abstract data type, so neither kind of list may lead to a selection.
		FClassInterface ClassInterface;
		ASSERT_THAT(IsTrue(Frontend::INodeClassRegistry::GetChecked().FindClassInterface(GetTestNodeKey(), ClassInterface)));
		ASSERT_THAT(AreEqual(2, ClassInterface.GetVariantDescriptions().Num(), TEXT("The class declares two variants")));
		const FVariantDescription* AbstractFirst = ClassInterface.FindVariantDescriptionForOutput(AbstractFirstOutName);
		ASSERT_THAT(IsNotNull(AbstractFirst));
		ASSERT_THAT(AreEqual(GetAbstractFirstDataTypes(), AbstractFirst->DataTypes));
		Frontend::FDataTypeRegistryInfo AbstractInfo;
		ASSERT_THAT(IsTrue(Frontend::IDataTypeRegistry::Get().GetDataTypeInfo(GetAbstractDataTypeName(), AbstractInfo),
			TEXT("The abstract data type is registered")));
		ASSERT_THAT(IsTrue(AbstractInfo.bIsAbstract, TEXT("The first listed data type is abstract")));

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration =
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundDynamicInterfaceNodeConfiguration>();
		Configuration.GetMutable().InitializeDefaults(Class);

		const TMap<FName, FName>& Selections = Configuration.Get<FMetaSoundDynamicInterfaceNodeConfiguration>().VariantSelections;
		ASSERT_THAT(IsTrue(Selections.IsEmpty(), FString::Printf(TEXT("No variant gets a selection, found {%s}"), *DescribeSelections(Selections))));
	}

	TEST_METHOD(ExistingSelectionsAndCountsAreKept)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));
		FMetasoundFrontendClass Class;
		ASSERT_THAT(IsTrue(FindTestNodeClass(Class), TEXT("The registry holds the test node class")));

		// Neither value is a default, so an overwrite would show.
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration =
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundDynamicInterfaceNodeConfiguration>();
		FMetaSoundDynamicInterfaceNodeConfiguration& Dynamic = Configuration.GetMutable<FMetaSoundDynamicInterfaceNodeConfiguration>();
		Dynamic.VariantSelections.Add(TypeVariantName, GetTimeDataTypeName());
		Dynamic.SubInterfaceCounts.Add(ChannelsName, 5);

		Configuration.GetMutable().InitializeDefaults(Class);

		ASSERT_THAT(AreEqual(GetTimeDataTypeName(), Dynamic.VariantSelections.FindRef(TypeVariantName), TEXT("An existing selection is kept")));
		ASSERT_THAT(AreEqual(5u, Dynamic.SubInterfaceCounts.FindRef(ChannelsName), TEXT("An existing count is kept")));

		// Keeping the existing entries must not stop the missing counts from getting their defaults, and the variant without a
		// selection stays unset.
		ASSERT_THAT(AreEqual(1, Dynamic.VariantSelections.Num(), DescribeSelections(Dynamic.VariantSelections)));
		ASSERT_THAT(IsFalse(Dynamic.VariantSelections.Contains(AbstractFirstVariantName), TEXT("The variant without a selection stays unset")));
		ASSERT_THAT(AreEqual(3, Dynamic.SubInterfaceCounts.Num(), DescribeCounts(Dynamic.SubInterfaceCounts)));
		ASSERT_THAT(AreEqual(BelowMinDefaultCount, Dynamic.SubInterfaceCounts.FindRef(BelowMinName)));
		ASSERT_THAT(AreEqual(AboveMaxDefaultCount, Dynamic.SubInterfaceCounts.FindRef(AboveMaxName)));
	}

	TEST_METHOD(RegistryCreatesInitializedConfiguration)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));
		const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration =
			Frontend::INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(GetTestNodeKey());

		const FString Mismatch = FindDefaultsMismatch(Configuration);
		ASSERT_THAT(IsTrue(Mismatch.IsEmpty(), Mismatch));
	}

	TEST_METHOD(DocumentBuilderAddsInitializedNode)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder =
			UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder("InitializeDefaultsDocumentBuilder", Result);
		ASSERT_THAT(IsNotNull(PatchBuilder, TEXT("CreatePatchBuilder succeeded: returns a builder")));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("CreatePatchBuilder succeeded")));

		const FMetasoundFrontendNode* Node = PatchBuilder->GetBuilder().AddNodeByClassName(GetTestNodeClassName(), 1);
		ASSERT_THAT(IsNotNull(Node, TEXT("The document builder adds the test node")));

		const FString ConfigurationMismatch = FindDefaultsMismatch(Node->Configuration);
		ASSERT_THAT(IsTrue(ConfigurationMismatch.IsEmpty(), ConfigurationMismatch));
		const FString InterfaceMismatch = FindDefaultInterfaceMismatch(Node->Interface);
		ASSERT_THAT(IsTrue(InterfaceMismatch.IsEmpty(), InterfaceMismatch));
	}

	TEST_METHOD(SourceBuilderAddsInitializedNode)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));
		FMetaSoundBuilderNodeOutputHandle OnPlay;
		FMetaSoundBuilderNodeInputHandle OnFinished;
		TArray<FMetaSoundBuilderNodeInputHandle> AudioOuts;
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundSourceBuilder* SourceBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreateSourceBuilder("InitializeDefaultsSourceBuilder",
			OnPlay, OnFinished, AudioOuts, Result, EMetaSoundOutputAudioFormat::Mono, true);
		ASSERT_THAT(IsNotNull(SourceBuilder, TEXT("CreateSourceBuilder returns a builder")));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("CreateSourceBuilder succeeded")));

		const FMetaSoundNodeHandle NodeHandle = SourceBuilder->AddNodeByClassName(GetTestNodeClassName(), Result);
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("The source builder adds the test node")));
		const FMetasoundFrontendNode* Node = SourceBuilder->GetConstBuilder().FindNode(NodeHandle.NodeID);
		ASSERT_THAT(IsNotNull(Node));

		const FString ConfigurationMismatch = FindDefaultsMismatch(Node->Configuration);
		ASSERT_THAT(IsTrue(ConfigurationMismatch.IsEmpty(), ConfigurationMismatch));
		const FString InterfaceMismatch = FindDefaultInterfaceMismatch(Node->Interface);
		ASSERT_THAT(IsTrue(InterfaceMismatch.IsEmpty(), InterfaceMismatch));
	}

	TEST_METHOD(RetypeKeepsOnlyNodeLiteralsOfThePreferredLiteralType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));

		// Time prefers float's literal type and int32 does not, so retyping float to Time and then Time to int32 covers both
		// outcomes.
		const Frontend::IDataTypeRegistry& DataTypeRegistry = Frontend::IDataTypeRegistry::Get();
		const ELiteralType FloatLiteralType = DataTypeRegistry.GetDesiredLiteralType(GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(DataTypeRegistry.GetDesiredLiteralType(GetTimeDataTypeName()) == FloatLiteralType,
			TEXT("Time and float prefer the same literal type")));
		ASSERT_THAT(IsTrue(DataTypeRegistry.GetDesiredLiteralType(GetInt32DataTypeName()) != FloatLiteralType,
			TEXT("int32 and float prefer different literal types")));

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder("InitializeDefaultsLiteralDrop", Result);
		ASSERT_THAT(IsNotNull(PatchBuilder, TEXT("CreatePatchBuilder succeeded: returns a builder")));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder->GetBuilder();

		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetTestNodeClassName(), 1);
		ASSERT_THAT(IsNotNull(Node, TEXT("The document builder adds the test node")));
		const FGuid NodeID = Node->GetID();

		// A new node starts unset, and a literal needs a data type, so the Type variant is set to float before any literal.
		ASSERT_THAT(IsTrue(SetDataTypeSelection(Builder, NodeID, GetFloatDataTypeName()), TEXT("The builder applies the float selection")));
		const FMetasoundFrontendVertex* DataIn = Builder.FindNodeInput(NodeID, DataInName);
		const FMetasoundFrontendVertex* Gain = Builder.FindNodeInput(NodeID, GainName);
		ASSERT_THAT(IsNotNull(DataIn));
		ASSERT_THAT(IsNotNull(Gain));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), DataIn->TypeName, TEXT("The Type variant is set to float")));
		const FGuid DataInID = DataIn->VertexID;
		const FGuid GainID = Gain->VertexID;

		// Gain keeps its data type throughout, so its literal shows that only a retyped input loses one.
		FMetasoundFrontendLiteral DataInLiteral;
		DataInLiteral.Set(0.5f);
		FMetasoundFrontendLiteral GainLiteral;
		GainLiteral.Set(0.25f);
		ASSERT_THAT(IsTrue(DataInLiteral.GetType() == Frontend::GetMetasoundFrontendLiteralType(FloatLiteralType),
			TEXT("The literal is float's preferred literal type")));
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(NodeID, DataInID, DataInLiteral)));
		ASSERT_THAT(IsTrue(Builder.SetNodeInputDefault(NodeID, GainID, GainLiteral)));

		ASSERT_THAT(IsTrue(SetDataTypeSelection(Builder, NodeID, GetTimeDataTypeName()), TEXT("The builder applies the Time selection")));
		DataIn = Builder.FindNodeInput(NodeID, DataInName);
		ASSERT_THAT(IsNotNull(DataIn));
		ASSERT_THAT(AreEqual(GetTimeDataTypeName(), DataIn->TypeName, TEXT("Data In is retyped to Time")));
		ASSERT_THAT(AreEqual(DataInID, DataIn->VertexID, TEXT("The retype keeps the vertex")));
		const FMetasoundFrontendVertexLiteral* KeptLiteral = Builder.FindNodeInputDefault(NodeID, DataInID);
		ASSERT_THAT(IsNotNull(KeptLiteral, TEXT("A literal of the new data type's preferred literal type is kept")));
		ASSERT_THAT(IsTrue(KeptLiteral->Value.IsEqual(DataInLiteral), TEXT("The kept literal keeps its value")));

		ASSERT_THAT(IsTrue(SetDataTypeSelection(Builder, NodeID, GetInt32DataTypeName()), TEXT("The builder applies the int32 selection")));
		DataIn = Builder.FindNodeInput(NodeID, DataInName);
		ASSERT_THAT(IsNotNull(DataIn));
		ASSERT_THAT(AreEqual(GetInt32DataTypeName(), DataIn->TypeName, TEXT("Data In is retyped to int32")));
		ASSERT_THAT(AreEqual(DataInID, DataIn->VertexID, TEXT("The retype keeps the vertex")));
		ASSERT_THAT(IsNull(Builder.FindNodeInputDefault(NodeID, DataInID), TEXT("A literal of another literal type is dropped")));

		const FMetasoundFrontendVertexLiteral* GainDefault = Builder.FindNodeInputDefault(NodeID, GainID);
		ASSERT_THAT(IsNotNull(GainDefault, TEXT("The literal on an input that kept its data type is kept")));
		ASSERT_THAT(IsTrue(GainDefault->Value.IsEqual(GainLiteral)));
	}
};

TEST_CLASS(MetasoundNodeConfigInitializeDefaultsUnsetTests, "Audio.Metasound.NodeConfig.InitializeDefaults")
{
	bool bTestNodeRegistered = false;

	BEFORE_EACH()
	{
		bTestNodeRegistered = Metasound::Test::InitializeDefaults::RegisterTestNode();
	}

	AFTER_EACH()
	{
		Metasound::Test::InitializeDefaults::UnregisterTestNode();
	}

	TEST_METHOD(UnsetVerticesReportTheUnsetDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));
		FMetasoundFrontendClass Class;
		ASSERT_THAT(IsTrue(FindTestNodeClass(Class), TEXT("The registry holds the test node class")));
		ASSERT_THAT(IsTrue(GetUnsetDataTypeName().IsNone(), TEXT("The unset data type is NAME_None")));

		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration =
			TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make<FMetaSoundDynamicInterfaceNodeConfiguration>();
		Configuration.GetMutable().InitializeDefaults(Class);

		// The interface the configuration gives a node, before any builder applies it.
		const TInstancedStruct<FMetasoundFrontendClassInterface> ClassInterface = Configuration.Get().OverrideDefaultInterface(Class);
		ASSERT_THAT(IsTrue(ClassInterface.IsValid(), TEXT("The configuration overrides the class interface")));
		const FMetasoundFrontendNodeInterface NodeInterface(ClassInterface.Get());
		const FString Mismatch = FindDefaultInterfaceMismatch(NodeInterface);
		ASSERT_THAT(IsTrue(Mismatch.IsEmpty(), Mismatch));
	}

	TEST_METHOD(InferenceSetsTheDataTypeOfAnUnsetNode)
	{
		using namespace Metasound;
		using namespace Metasound::Test::InitializeDefaults;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("Test node registered in BEFORE_EACH")));
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder("InitializeDefaultsInference", Result);
		ASSERT_THAT(IsNotNull(PatchBuilder, TEXT("CreatePatchBuilder succeeded: returns a builder")));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder->GetBuilder();

		// The producer's Above Max Out is a fixed float output, so it is typed although the producer's variants are unset.
		const FMetasoundFrontendNode* Producer = Builder.AddNodeByClassName(GetTestNodeClassName(), 1);
		ASSERT_THAT(IsNotNull(Producer, TEXT("The document builder adds the producer")));
		const FGuid ProducerID = Producer->GetID();
		const FMetasoundFrontendNode* Consumer = Builder.AddNodeByClassName(GetTestNodeClassName(), 1);
		ASSERT_THAT(IsNotNull(Consumer, TEXT("The document builder adds the consumer")));
		const FGuid ConsumerID = Consumer->GetID();

		const FMetasoundFrontendVertex* ProducerOutput = Builder.FindNodeOutput(ProducerID, AboveMaxOutName);
		const FMetasoundFrontendVertex* ConsumerInput = Builder.FindNodeInput(ConsumerID, DataInName);
		ASSERT_THAT(IsNotNull(ProducerOutput));
		ASSERT_THAT(IsNotNull(ConsumerInput));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), ProducerOutput->TypeName, TEXT("The producer's output is float")));
		ASSERT_THAT(AreEqual(GetUnsetDataTypeName(), ConsumerInput->TypeName, TEXT("The consumer's input starts unset")));

		const FMetasoundFrontendEdge Edge{ ProducerID, ProducerOutput->VertexID, ConsumerID, ConsumerInput->VertexID };
		FMetasoundFrontendEdge NewEdge = Edge;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		const bool bAdded = Builder.TryAddEdgeWithDataTypeInference(MoveTemp(NewEdge), true);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsTrue(bAdded, TEXT("The edge is added through inference")));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("The document holds the edge")));

		Consumer = Builder.FindNode(ConsumerID);
		ASSERT_THAT(IsNotNull(Consumer));
		const FMetaSoundDynamicInterfaceNodeConfiguration* ConsumerConfiguration =
			Consumer->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
		ASSERT_THAT(IsNotNull(ConsumerConfiguration));
		ASSERT_THAT(AreEqual(1, ConsumerConfiguration->VariantSelections.Num(), DescribeSelections(ConsumerConfiguration->VariantSelections)));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), ConsumerConfiguration->VariantSelections.FindRef(TypeVariantName),
			TEXT("The consumer's Type variant takes the producer's data type")));

		// Every vertex of the inferred variant follows, and the variant the edge does not touch stays unset.
		const FString InterfaceMismatch = FindDefaultInterfaceMismatch(Consumer->Interface, GetFloatDataTypeName());
		ASSERT_THAT(IsTrue(InterfaceMismatch.IsEmpty(), InterfaceMismatch));

		Producer = Builder.FindNode(ProducerID);
		ASSERT_THAT(IsNotNull(Producer));
		const FString ProducerMismatch = FindDefaultsMismatch(Producer->Configuration);
		ASSERT_THAT(IsTrue(ProducerMismatch.IsEmpty(), ProducerMismatch));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
