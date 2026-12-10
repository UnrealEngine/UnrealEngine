// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundEnum.h"
#include "MetasoundEnumConverterNode.h"
#include "MetasoundEnumRegistrationMacro.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundNodeConfigDataTypeApiTestChecks.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/PropertyText.h"

// Covers the node configuration data type API on FMetasoundEnumConversion, the configuration of Enum From Int. Its output
// takes any registered enum data type, and its input is always int32.

#define LOCTEXT_NAMESPACE "MetasoundEnumConversionNodeConfigDataTypeApiTests"

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound
{
	// Two concrete enums, so a set can be checked moving the output from one enum to another.
	enum class EEnumConversionDataTypeApiTestA : int32
	{
		First = 1,
		Second = 2
	};

	enum class EEnumConversionDataTypeApiTestB : int32
	{
		Third = 3,
		Fourth = 4
	};

	DECLARE_METASOUND_ENUM(EEnumConversionDataTypeApiTestA, EEnumConversionDataTypeApiTestA::First, METASOUNDENGINETEST_API,
		FEnumConversionDataTypeApiTestAType, FEnumConversionDataTypeApiTestATypeInfo, FEnumConversionDataTypeApiTestAReadRef,
		FEnumConversionDataTypeApiTestAWriteRef)

	DEFINE_METASOUND_ENUM_BEGIN(EEnumConversionDataTypeApiTestA, FEnumConversionDataTypeApiTestAType, "EnumConversionDataTypeApiTestA")
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConversionDataTypeApiTestA::First, "EnumConversionDataTypeApiTestAFirst", "First",
			"EnumConversionDataTypeApiTestAFirstTT", "First"),
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConversionDataTypeApiTestA::Second, "EnumConversionDataTypeApiTestASecond", "Second",
			"EnumConversionDataTypeApiTestASecondTT", "Second")
	DEFINE_METASOUND_ENUM_END()

	DECLARE_METASOUND_ENUM(EEnumConversionDataTypeApiTestB, EEnumConversionDataTypeApiTestB::Third, METASOUNDENGINETEST_API,
		FEnumConversionDataTypeApiTestBType, FEnumConversionDataTypeApiTestBTypeInfo, FEnumConversionDataTypeApiTestBReadRef,
		FEnumConversionDataTypeApiTestBWriteRef)

	DEFINE_METASOUND_ENUM_BEGIN(EEnumConversionDataTypeApiTestB, FEnumConversionDataTypeApiTestBType, "EnumConversionDataTypeApiTestB")
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConversionDataTypeApiTestB::Third, "EnumConversionDataTypeApiTestBThird", "Third",
			"EnumConversionDataTypeApiTestBThirdTT", "Third"),
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConversionDataTypeApiTestB::Fourth, "EnumConversionDataTypeApiTestBFourth", "Fourth",
			"EnumConversionDataTypeApiTestBFourthTT", "Fourth")
	DEFINE_METASOUND_ENUM_END()
}

namespace Metasound::Test::EnumConversionDataTypeApi
{
	static FName GetEnumADataTypeName()
	{
		return GetMetasoundDataTypeName<FEnumConversionDataTypeApiTestAType>();
	}

	static FName GetEnumBDataTypeName()
	{
		return GetMetasoundDataTypeName<FEnumConversionDataTypeApiTestBType>();
	}

	static FName GetEnumBaseDataTypeName()
	{
		return GetMetasoundDataTypeName<FEnumBase>();
	}

	static FName GetInt32DataTypeName()
	{
		return GetMetasoundDataTypeName<int32>();
	}

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetUnregisteredDataTypeName()
	{
		return FName("Enum:EnumConversionDataTypeApiUnregistered");
	}

	static FName GetInputName()
	{
		return EnumConversion::GetInputVertexName();
	}

	static FName GetOutputName()
	{
		return EnumConversion::GetOutputVertexName();
	}

	// A description identifies a vertex, so sorted descriptions compare vertex sets.
	static FString DescribeVertex(FName InVertexName, EVertexDirection InDirection)
	{
		const TCHAR* Direction = (InDirection == EVertexDirection::Input) ? TEXT("input") : TEXT("output");
		return FString::Printf(TEXT("%s %s"), Direction, *InVertexName.ToString());
	}

	// Built from the data type registry, not through the configuration. The test can then see the configuration list
	// every enum the registry holds and nothing else.
	static TArray<FName> GetExpectedEnumDataTypeNames()
	{
		TArray<FName> AllNames;
		Frontend::IDataTypeRegistry::Get().GetRegisteredDataTypeNames(AllNames);

		TArray<FName> EnumNames;
		for (const FName Name : AllNames)
		{
			if (Frontend::IDataTypeRegistry::Get().GetEnumInterfaceForDataType(Name).IsValid())
			{
				EnumNames.Add(Name);
			}
		}
		EnumNames.Sort(FNameLexicalLess());
		return EnumNames;
	}

	static TArray<FName> SortedLexically(TArray<FName> InNames)
	{
		InNames.Sort(FNameLexicalLess());
		return InNames;
	}

	// The registered Enum From Int class and a configuration the registry created for it.
	struct FTestNode
	{
		FMetasoundFrontendClass Class;
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration;

		bool IsValid() const
		{
			return Configuration.GetPtr<FMetasoundEnumConversion>() != nullptr;
		}

		// The API is called through the base class, as the builder calls it.
		FMetaSoundFrontendNodeConfiguration& GetConfiguration()
		{
			return Configuration.GetMutable();
		}

		FMetasoundEnumConversion& GetEnumConfiguration()
		{
			return Configuration.GetMutable<FMetasoundEnumConversion>();
		}

		// The interface a node presents with the current configuration.
		FMetasoundFrontendClassInterface CreateClassInterface() const
		{
			const TInstancedStruct<FMetasoundFrontendClassInterface> Override = Configuration.Get().OverrideDefaultInterface(Class);
			return Override.IsValid() ? Override.Get() : Class.GetDefaultInterface();
		}
	};

	static FTestNode CreateTestNode(FName InEnumDataType = NAME_None)
	{
		FTestNode Node;
		Frontend::INodeClassRegistry& Registry = Frontend::INodeClassRegistry::GetChecked();
		const Frontend::FNodeClassRegistryKey Key = EnumConversion::GetIntToEnumNodeClassKey();
		if (Registry.FindFrontendClassFromRegistered(Key, Node.Class))
		{
			Node.Configuration = Registry.CreateFrontendNodeConfiguration(Key);
			if (Node.IsValid())
			{
				Node.GetEnumConfiguration().EnumType = InEnumDataType;
			}
		}
		return Node;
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

	// The comparison auto-update and editor validation make when they re-derive a node's interface from its configuration.
	static bool IsFunctionallyEquivalent(const FMetasoundFrontendClassInterface& InLHS, const FMetasoundFrontendClassInterface& InRHS)
	{
		if (InLHS.Inputs.Num() != InRHS.Inputs.Num() || InLHS.Outputs.Num() != InRHS.Outputs.Num())
		{
			return false;
		}

		for (int32 Index = 0; Index < InLHS.Inputs.Num(); ++Index)
		{
			if (!FMetasoundFrontendClassInput::IsFunctionalEquivalent(InLHS.Inputs[Index], InRHS.Inputs[Index]))
			{
				return false;
			}
		}

		for (int32 Index = 0; Index < InLHS.Outputs.Num(); ++Index)
		{
			if (!FMetasoundFrontendClassVertex::IsFunctionalEquivalent(InLHS.Outputs[Index], InRHS.Outputs[Index]))
			{
				return false;
			}
		}

		return true;
	}

	// The interface a fresh configuration with InEnumDataType presents. The node is rebuilt with this interface after a
	// load.
	static FMetasoundFrontendClassInterface CreateFreshInterface(const FMetasoundFrontendClass& InClass, FName InEnumDataType)
	{
		FMetasoundEnumConversion Fresh;
		Fresh.EnumType = InEnumDataType;
		const TInstancedStruct<FMetasoundFrontendClassInterface> Override = Fresh.OverrideDefaultInterface(InClass);
		return Override.IsValid() ? Override.Get() : FMetasoundFrontendClassInterface();
	}
}

TEST_CLASS(MetasoundEnumConversionDataTypeApiTests, "Audio.Metasound.NodeConfig.DataTypeApi.Enum")
{
	// The output lists every enum the registry holds, with or without a node, and nothing else is settable.
	TEST_METHOD(OutputListsRegisteredEnumDataTypesAndInputIsFixed)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConversionDataTypeApi;

		FTestNode Node = CreateTestNode(GetEnumADataTypeName());
		ASSERT_THAT(IsTrue(Node.IsValid(), TEXT("The registry creates an enum conversion configuration for Enum From Int")));
		const FMetasoundFrontendClassInterface NodeLevelInterface = Node.CreateClassInterface();
		const FMetaSoundFrontendNodeConfiguration& Configuration = Node.GetConfiguration();

		const TArray<FName> ExpectedDataTypes = GetExpectedEnumDataTypeNames();
		ASSERT_THAT(IsTrue(ExpectedDataTypes.Contains(GetEnumADataTypeName()) && ExpectedDataTypes.Contains(GetEnumBDataTypeName()),
			TEXT("The test enums are registered")));

		// The dropdown offers the same enums, so the data type API and the details panel agree on the node's output data types.
		TArray<FName> DropdownDataTypes;
		for (const FPropertyTextFName& Option : UMetasoundEnumOptionsHelper::GetCastingOptions())
		{
			DropdownDataTypes.Add(Option.ValueString);
		}

		const FMetasoundFrontendNode NodeLevelNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, NodeLevelInterface);
		const FMetasoundFrontendNode ClassLevelNode(Node.Class, Node.Configuration);
		const FMetasoundFrontendNode* const CurrentNodes[] = { &ClassLevelNode, &NodeLevelNode };
		for (const FMetasoundFrontendNode* CurrentNode : CurrentNodes)
		{
			const TCHAR* Level = (CurrentNode == &NodeLevelNode) ? TEXT("node level") : TEXT("class level");

			const FMetaSoundFrontendSettableDataTypes Support =
				Configuration.GetSettableVertexDataTypes(Node.Class, *CurrentNode, GetOutputName(), EVertexDirection::Output);
			const TArray<FName>& DataTypes = Support.ListedDataTypes;
			ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Listed, Support.Kind, Level));
			ASSERT_THAT(AreEqual(ExpectedDataTypes, SortedLexically(DataTypes), Level));
			ASSERT_THAT(AreEqual(DropdownDataTypes, DataTypes, Level));
			ASSERT_THAT(IsFalse(DataTypes.Contains(GetEnumBaseDataTypeName()),
				FString::Printf(TEXT("The abstract enum base carries no entries, so it is not listed (%s)"), Level)));

			struct FFixedVertex
			{
				FName VertexName;
				EVertexDirection Direction = EVertexDirection::Input;
			};
			const FFixedVertex FixedVertices[] =
			{
				{ GetInputName(), EVertexDirection::Input },
				// The settable name in the other direction, and the fixed name in the other direction.
				{ GetOutputName(), EVertexDirection::Input },
				{ GetInputName(), EVertexDirection::Output },
				{ FName("Missing"), EVertexDirection::Output }
			};
			for (const FFixedVertex& Fixed : FixedVertices)
			{
				const FMetaSoundFrontendSettableDataTypes FixedSupport =
					Configuration.GetSettableVertexDataTypes(Node.Class, *CurrentNode, Fixed.VertexName, Fixed.Direction);
				const FString Description = FString::Printf(TEXT("%s (%s)"), *DescribeVertex(Fixed.VertexName, Fixed.Direction), Level);
				ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, FixedSupport.Kind, Description));
				ASSERT_THAT(IsTrue(FixedSupport.ListedDataTypes.IsEmpty(), FString::Printf(TEXT("Fixed reports no data types for %s"), *Description)));
			}
		}
	}

	TEST_METHOD(CanSetReportsOnlyTheOutputWithItsDeclaredAccessType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConversionDataTypeApi;

		FTestNode Node = CreateTestNode();
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

		const FMetasoundFrontendClassVertex* DeclaredOutput =
			FindClassVertex(Node.Class.GetDefaultInterface(), GetOutputName(), EVertexDirection::Output);
		ASSERT_THAT(IsNotNull(DeclaredOutput, TEXT("The class declares the output vertex")));
		ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Reference, DeclaredOutput->AccessType,
			TEXT("The class declares the output as Reference")));

		for (const FName DataType : { GetEnumADataTypeName(), GetEnumBDataTypeName() })
		{
			// Seeded so the test sees the call replace the list rather than append to it.
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode,
				GetOutputName(), EVertexDirection::Output, DataType, &Changes),
				DataType.ToString()));
			ASSERT_THAT(AreEqual(1, Changes.Num(), TEXT("The input is fixed, so only the output changes")));
			ASSERT_THAT(AreEqual(GetOutputName(), Changes[0].VertexName, TEXT("The change names the output vertex")));
			ASSERT_THAT(AreEqual(EVertexDirection::Output, Changes[0].Direction, TEXT("The change names an output")));
			ASSERT_THAT(AreEqual(DataType, Changes[0].DataType));
			ASSERT_THAT(AreEqual(DeclaredOutput->AccessType, Changes[0].AccessType));
			ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Changes[0].Kind));

			ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode,
				GetOutputName(), EVertexDirection::Output, DataType),
				TEXT("The check answers without a change list")));
		}

		// The check stores nothing.
		ASSERT_THAT(IsTrue(Node.GetEnumConfiguration().EnumType.IsNone(), TEXT("CanSetVertexDataType writes no EnumType")));
	}

	TEST_METHOD(TrySetWritesEnumDataTypeAndReturnsTheMatchingInterface)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConversionDataTypeApi;

		FTestNode Node = CreateTestNode();
		ASSERT_THAT(IsTrue(Node.IsValid()));

		// Unconfigured to A, then A to B: each step retypes the output and nothing else.
		for (const FName DataType : { GetEnumADataTypeName(), GetEnumBDataTypeName() })
		{
			const FMetasoundFrontendClassInterface Before = Node.CreateClassInterface();
			const FMetasoundFrontendNode BeforeNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, Before);

			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode,
				GetOutputName(), EVertexDirection::Output, DataType, &Changes),
				DataType.ToString()));

			const TInstancedStruct<FMetasoundFrontendClassInterface> After =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, GetOutputName(), EVertexDirection::Output,
					DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsTrue(After.IsValid(), FString::Printf(TEXT("Setting %s returns an interface"), *DataType.ToString())));
			ASSERT_THAT(AreEqual(DataType, Node.GetEnumConfiguration().EnumType, TEXT("The set writes EnumType")));

			const FMetasoundFrontendClassVertex* Output = FindClassVertex(After.Get(), GetOutputName(), EVertexDirection::Output);
			const FMetasoundFrontendClassVertex* Input = FindClassVertex(After.Get(), GetInputName(), EVertexDirection::Input);
			ASSERT_THAT(IsNotNull(Output));
			ASSERT_THAT(IsNotNull(Input));
			ASSERT_THAT(AreEqual(DataType, Output->TypeName, TEXT("The returned output takes the enum data type")));
			ASSERT_THAT(AreEqual(GetInt32DataTypeName(), Input->TypeName, TEXT("The returned input stays int32")));

			TArray<FString> Retyped;
			ASSERT_THAT(IsTrue(FindRetypedVertices(Before, After.Get(), Retyped), TEXT("The returned interface adds and removes no vertex")));
			ASSERT_THAT(IsTrue(HaveSameVertices(GetChangedVertices(Changes), Retyped),
				TEXT("The returned interface retypes exactly the change list")));

			for (const FMetaSoundFrontendVertexDataTypeChange& Change : Changes)
			{
				const FString ChangedVertex = DescribeVertex(Change.VertexName, Change.Direction);
				ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Change.Kind, ChangedVertex));
				const FMetasoundFrontendClassVertex* ClassVertex = FindClassVertex(After.Get(), Change.VertexName, Change.Direction);
				ASSERT_THAT(IsNotNull(ClassVertex, ChangedVertex));
				ASSERT_THAT(AreEqual(Change.DataType, ClassVertex->TypeName, ChangedVertex));
				ASSERT_THAT(AreEqual(Change.AccessType, ClassVertex->AccessType, ChangedVertex));
			}
		}
	}

	// Auto-update, node construction, and editor validation re-derive the interface from the configuration. The
	// interface the setter returns must match the one they derive.
	TEST_METHOD(ReturnedInterfaceMatchesOverrideDefaultInterface)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConversionDataTypeApi;

		FTestNode Node = CreateTestNode(GetEnumADataTypeName());
		ASSERT_THAT(IsTrue(Node.IsValid()));

		for (const FName DataType : { GetEnumBDataTypeName(), GetEnumADataTypeName() })
		{
			const FMetasoundFrontendClassInterface Before = Node.CreateClassInterface();
			const FMetasoundFrontendNode BeforeNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, Before);
			const TInstancedStruct<FMetasoundFrontendClassInterface> After =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, GetOutputName(), EVertexDirection::Output,
					DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsTrue(After.IsValid(), DataType.ToString()));

			const TInstancedStruct<FMetasoundFrontendClassInterface> Derived = Node.GetConfiguration().OverrideDefaultInterface(Node.Class);
			ASSERT_THAT(IsTrue(Derived.IsValid()));
			ASSERT_THAT(IsTrue(IsFunctionallyEquivalent(Derived.Get(), After.Get()), FString::Printf(
				TEXT("Setting %s returns what OverrideDefaultInterface derives from the mutated configuration"), *DataType.ToString())));
			ASSERT_THAT(IsTrue(IsFunctionallyEquivalent(CreateFreshInterface(Node.Class, DataType), After.Get()),
				FString::Printf(TEXT("Setting %s returns what a configuration loaded with that EnumType derives"), *DataType.ToString())));
		}
	}

	TEST_METHOD(NonEnumDataTypeIsRefusedAndLeavesEnumDataTypeUnchanged)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConversionDataTypeApi;

		FTestNode Node = CreateTestNode(GetEnumADataTypeName());
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

		struct FRefusedCase
		{
			const TCHAR* Description = TEXT("");
			FName VertexName;
			EVertexDirection Direction = EVertexDirection::Input;
			FName DataType;
		};
		const FRefusedCase RefusedCases[] =
		{
			{ TEXT("A registered data type that is not an enum"), GetOutputName(), EVertexDirection::Output, GetInt32DataTypeName() },
			{ TEXT("Another registered data type that is not an enum"), GetOutputName(), EVertexDirection::Output, GetFloatDataTypeName() },
			{ TEXT("The abstract enum base"), GetOutputName(), EVertexDirection::Output, GetEnumBaseDataTypeName() },
			{ TEXT("An unregistered data type"), GetOutputName(), EVertexDirection::Output, GetUnregisteredDataTypeName() },
			{ TEXT("An enum on the fixed input"), GetInputName(), EVertexDirection::Input, GetEnumBDataTypeName() },
			{ TEXT("The input's own data type on the fixed input"), GetInputName(), EVertexDirection::Input, GetInt32DataTypeName() },
			{ TEXT("Unsetting the fixed input"), GetInputName(), EVertexDirection::Input, FName() },
			{ TEXT("An enum on the output name in the input direction"), GetOutputName(), EVertexDirection::Input,
				GetEnumBDataTypeName() },
			{ TEXT("An enum on a vertex the node does not have"), FName("Missing"), EVertexDirection::Output, GetEnumBDataTypeName() }
		};
		for (const FRefusedCase& Case : RefusedCases)
		{
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsFalse(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode, Case.VertexName, Case.Direction,
				Case.DataType, &Changes),
				Case.Description));
			ASSERT_THAT(IsTrue(Changes.IsEmpty(), FString::Printf(TEXT("%s reports no changes"), Case.Description)));

			const TInstancedStruct<FMetasoundFrontendClassInterface> Result =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, CurrentNode, Case.VertexName, Case.Direction, Case.DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsFalse(Result.IsValid(), FString::Printf(TEXT("%s returns no interface"), Case.Description)));

			ASSERT_THAT(AreEqual(GetEnumADataTypeName(), Node.GetEnumConfiguration().EnumType,
				FString::Printf(TEXT("%s leaves EnumType unchanged"), Case.Description)));
		}
	}

	// The output's support value does not allow unset, so NAME_None is refused on a configured and on an unconfigured node.
	TEST_METHOD(NoneIsRefused)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConversionDataTypeApi;

		for (const FName EnumType : { GetEnumADataTypeName(), FName() })
		{
			FTestNode Node = CreateTestNode(EnumType);
			ASSERT_THAT(IsTrue(Node.IsValid()));
			const FMetasoundFrontendClassInterface Before = Node.CreateClassInterface();
			const FMetasoundFrontendNode BeforeNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, Before);

			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsFalse(Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, GetOutputName(), EVertexDirection::Output,
				NAME_None, &Changes),
				EnumType.ToString()));
			ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("A refused unset reports no changes")));

			ASSERT_THAT(IsFalse(Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, GetOutputName(), EVertexDirection::Output,
				NAME_None), EnumType.ToString()));
			ASSERT_THAT(AreEqual(EnumType, Node.GetEnumConfiguration().EnumType, TEXT("A refused unset leaves EnumType unchanged")));
		}
	}

	// The setter accepts exactly the registered enum data types and writes the accepted data type to EnumType. A refused data type leaves
	// EnumType unchanged.
	TEST_METHOD(TrySetAcceptsExactlyTheRegisteredEnumDataTypes)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConversionDataTypeApi;

		const TArray<FName> ExpectedDataTypes = GetExpectedEnumDataTypeNames();
		TArray<FName> DataTypes = ExpectedDataTypes;
		DataTypes.Append({ GetEnumBaseDataTypeName(), GetInt32DataTypeName(), GetFloatDataTypeName() });
		// The framework fails a test that logs an Error, so this case proves no lookup logs one. Do not silence it with AddExpectedError.
		DataTypes.Add(GetUnregisteredDataTypeName());

		for (const FName DataType : DataTypes)
		{
			FTestNode Node = CreateTestNode(GetEnumADataTypeName());
			ASSERT_THAT(IsTrue(Node.IsValid()));
			const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
			const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

			const bool bAccepted =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, CurrentNode, GetOutputName(), EVertexDirection::Output,
					DataType);
			ASSERT_THAT(IsTrue(bAccepted == ExpectedDataTypes.Contains(DataType),
				FString::Printf(TEXT("The setter accepts %s only if it is a registered enum"), *DataType.ToString())));
			const FName ExpectedEnumDataType = bAccepted ? DataType : GetEnumADataTypeName();
			ASSERT_THAT(AreEqual(ExpectedEnumDataType, Node.GetEnumConfiguration().EnumType, DataType.ToString()));
		}
	}

	// The builder picks the data type to set through FindSettableVertexDataType. The rule reads the support answer.
	TEST_METHOD(FindSettableVertexDataTypeFindsEnumDataTypes)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConversionDataTypeApi;

		FTestNode Node = CreateTestNode();
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);

		struct FFindCase
		{
			FName VertexName;
			EVertexDirection Direction = EVertexDirection::Input;
			FName ConnectedDataType;
			FName Expected;
		};
		const FFindCase FindCases[] =
		{
			{ GetOutputName(), EVertexDirection::Output, GetEnumADataTypeName(), GetEnumADataTypeName() },
			{ GetOutputName(), EVertexDirection::Output, GetEnumBDataTypeName(), GetEnumBDataTypeName() },
			// No enum casts to float.
			{ GetOutputName(), EVertexDirection::Output, GetFloatDataTypeName(), NAME_None },
			{ GetInputName(), EVertexDirection::Input, GetInt32DataTypeName(), NAME_None }
		};
		for (const FFindCase& Case : FindCases)
		{
			const FName Found = Node.GetConfiguration().FindSettableVertexDataType(Node.Class, CurrentNode,
				Case.VertexName, Case.Direction, Case.ConnectedDataType);
			const FString Description = FString::Printf(TEXT("%s to %s"), *DescribeVertex(Case.VertexName, Case.Direction),
				*Case.ConnectedDataType.ToString());
			ASSERT_THAT(AreEqual(Case.Expected, Found, Description));
			if (!Found.IsNone())
			{
				ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, CurrentNode,
					Case.VertexName, Case.Direction, Found),
					FString::Printf(TEXT("The data type found for %s can be set"), *DescribeVertex(Case.VertexName, Case.Direction))));
			}
		}
	}

	// The enum base is not listed, and every listed enum casts to it. The rule falls through to its castable pass and
	// returns the first listed enum. The test pins only that the result is a listed data type castable to the base.
	TEST_METHOD(FindSettableVertexDataTypeForTheEnumBaseReturnsAListedCastableDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConversionDataTypeApi;

		FTestNode Node = CreateTestNode();
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface CurrentInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Node.Class, CurrentInterface);
		const FName EnumBase = GetEnumBaseDataTypeName();

		const FMetaSoundFrontendSettableDataTypes Support = Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, CurrentNode,
			GetOutputName(), EVertexDirection::Output);
		const TArray<FName>& ListedDataTypes = Support.ListedDataTypes;
		ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Listed, Support.Kind));
		ASSERT_THAT(IsFalse(ListedDataTypes.Contains(EnumBase), TEXT("The enum base is not listed, so no exact match exists")));

		const FName Found = Node.GetConfiguration().FindSettableVertexDataType(Node.Class, CurrentNode, GetOutputName(), EVertexDirection::Output,
			EnumBase);
		ASSERT_THAT(IsFalse(Found.IsNone(), TEXT("A listed enum casts to the enum base")));
		ASSERT_THAT(IsTrue(ListedDataTypes.Contains(Found), FString::Printf(TEXT("%s is a listed data type"), *Found.ToString())));
		ASSERT_THAT(IsTrue(IsCastable(Found, EnumBase), FString::Printf(TEXT("%s casts to the enum base"), *Found.ToString())));

		const FName FoundFromAnswer =
			FMetaSoundFrontendSettableDataTypes::MakeListed(ListedDataTypes).FindSettable(EVertexDirection::Output, EnumBase);
		ASSERT_THAT(AreEqual(Found, FoundFromAnswer, TEXT("The configuration and the support value apply the same rule")));
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#undef LOCTEXT_NAMESPACE

#endif // WITH_DEV_AUTOMATION_TESTS
