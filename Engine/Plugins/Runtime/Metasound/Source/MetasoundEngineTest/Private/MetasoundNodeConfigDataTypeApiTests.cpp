// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundFrontendDocument.h"
#include "MetasoundNodeConfigDataTypeApiTestChecks.h"
#include "MetasoundPolymorphic.h"
#include "MetaSoundPolyTestNode.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"
#include "StructUtils/InstancedStruct.h"

// Covers the base defaults of the node configuration data type API and the FindSettable rule of the support value.
// Implementers of the API are covered with their configurations.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::NodeConfigDataTypeApi
{
	static const FName InputName = "In";
	static const FName OutputName = "Out";
	static const FName SharedName = "Shared";
	static const FName MissingName = "Missing";

	static FName GetVertexName(EVertexDirection InDirection)
	{
		return (InDirection == EVertexDirection::Input) ? InputName : OutputName;
	}

	static constexpr EVertexDirection BothDirections[] = { EVertexDirection::Input, EVertexDirection::Output };

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetInt32DataTypeName()
	{
		return GetMetasoundDataTypeName<int32>();
	}

	static FName GetUnregisteredDataTypeName()
	{
		return FName("NodeConfigDataTypeApiUnregisteredDataType");
	}

	static FName GetPolyDataTypeName(EMetaSoundPolyTestType InPolyDataType)
	{
		return PolyTestNode::GetDataTypeName(InPolyDataType);
	}

	// A class declaring one float input and one float output with the given names and access types.
	static FMetasoundFrontendClass MakeClass(FName InInputName, EMetasoundFrontendVertexAccessType InInputAccessType,
		FName InOutputName, EMetasoundFrontendVertexAccessType InOutputAccessType)
	{
		FMetasoundFrontendClassInterface Interface;

		FMetasoundFrontendClassInput Input;
		Input.Name = InInputName;
		Input.TypeName = GetFloatDataTypeName();
		Input.AccessType = InInputAccessType;
		Interface.Inputs.Add(MoveTemp(Input));

		FMetasoundFrontendClassOutput Output;
		Output.Name = InOutputName;
		Output.TypeName = GetFloatDataTypeName();
		Output.AccessType = InOutputAccessType;
		Interface.Outputs.Add(MoveTemp(Output));

		FMetasoundFrontendClass Class;
		Class.Metadata.SetType(EMetasoundFrontendClassType::External);
		Class.SetDefaultInterface(Interface);
		return Class;
	}

	// A class declaring a float input named InputName and a float output named OutputName.
	static FMetasoundFrontendClass MakeClass(EMetasoundFrontendVertexAccessType InInputAccessType,
		EMetasoundFrontendVertexAccessType InOutputAccessType)
	{
		return MakeClass(InputName, InInputAccessType, OutputName, InOutputAccessType);
	}

	static FMetasoundFrontendClass MakeClass(EMetasoundFrontendVertexAccessType InAccessType)
	{
		return MakeClass(InAccessType, InAccessType);
	}

	// Sets the fields directly, so a Fixed answer can carry a stray list.
	static FMetaSoundFrontendSettableDataTypes MakeSupport(EMetaSoundFrontendSettableDataTypeKind InSupport, TArray<FName> InDataTypes,
		bool bInAllowsUnset = false)
	{
		FMetaSoundFrontendSettableDataTypes Support;
		Support.Kind = InSupport;
		Support.ListedDataTypes = MoveTemp(InDataTypes);
		Support.bAllowsUnset = bInAllowsUnset;
		return Support;
	}

	// Resolves with the base ResolveVertexDataType. Tests use it to test the default resolution and to compare FindSettable on the
	// support value with FindSettableVertexDataType.
	struct FSupportAnswerConfiguration : public FMetaSoundFrontendNodeConfiguration
	{
		FSupportAnswerConfiguration(EMetaSoundFrontendSettableDataTypeKind InSupport, TArray<FName> InDataTypes, bool bInAllowsUnset = false)
			: Answer(MakeSupport(InSupport, MoveTemp(InDataTypes), bInAllowsUnset))
		{
		}

		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
			const FMetasoundFrontendNode& InNode, FName InVertexName, EVertexDirection InDirection) const override
		{
			return Answer;
		}

		FMetaSoundFrontendSettableDataTypes Answer;
	};

	using ESupport = EMetaSoundFrontendSettableDataTypeKind;

	struct FFindCase
	{
		const TCHAR* Description = TEXT("");
		ESupport Support = ESupport::Fixed;
		TArray<FName> ListedDataTypes;
		EVertexDirection Direction = EVertexDirection::Input;
		FName ConnectedDataType;
		FName Expected;
	};

	static TArray<FFindCase> GetAnyCases()
	{
		const FName FloatDataType = GetFloatDataTypeName();
		const FName PolyDerivedA = GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA);
		return
		{
			{ TEXT("Any input adopts the connected data type"), ESupport::Any, {}, EVertexDirection::Input, FloatDataType, FloatDataType },
			{ TEXT("Any output adopts the connected data type"), ESupport::Any, {}, EVertexDirection::Output, PolyDerivedA, PolyDerivedA },
			{ TEXT("Any has nothing to adopt from an unset connected vertex"), ESupport::Any, {}, EVertexDirection::Input, NAME_None, NAME_None }
		};
	}

	// Each list places a castable data type ahead of the exact match, so only an exact-match-first rule passes.
	static TArray<FFindCase> GetExactMatchCases()
	{
		const FName PolyBase = GetPolyDataTypeName(EMetaSoundPolyTestType::Base);
		const FName PolyDerivedA = GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA);
		return
		{
			{ TEXT("Listed input prefers the exact match"),
				ESupport::Listed, { PolyBase, PolyDerivedA }, EVertexDirection::Input, PolyDerivedA, PolyDerivedA },
			{ TEXT("Listed output prefers the exact match"),
				ESupport::Listed, { PolyDerivedA, PolyBase }, EVertexDirection::Output, PolyBase, PolyBase }
		};
	}

	static TArray<FFindCase> GetCastableCases()
	{
		const FName FloatDataType = GetFloatDataTypeName();
		const FName PolyBase = GetPolyDataTypeName(EMetaSoundPolyTestType::Base);
		const FName PolyDerivedA = GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA);
		const FName PolyDerivedB = GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedB);
		return
		{
			{ TEXT("Listed input takes a base the connected data type casts to"),
				ESupport::Listed, { FloatDataType, PolyBase }, EVertexDirection::Input, PolyDerivedA, PolyBase },
			{ TEXT("Listed output takes the first child that casts to the connected data type"),
				ESupport::Listed, { FloatDataType, PolyDerivedA, PolyDerivedB }, EVertexDirection::Output, PolyBase, PolyDerivedA },
			{ TEXT("Listed output follows list order among castable children"),
				ESupport::Listed, { PolyDerivedB, PolyDerivedA }, EVertexDirection::Output, PolyBase, PolyDerivedB }
		};
	}

	// Castability runs from output to input, so the same pair of data types fits one direction and not the other.
	static TArray<FFindCase> GetDirectionCases()
	{
		const FName PolyBase = GetPolyDataTypeName(EMetaSoundPolyTestType::Base);
		const FName PolyDerivedA = GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA);
		return
		{
			{ TEXT("Listed input refuses a child the base connected data type cannot cast to"),
				ESupport::Listed, { PolyDerivedA }, EVertexDirection::Input, PolyBase, NAME_None },
			{ TEXT("Listed output refuses a base that cannot cast to the child connected data type"),
				ESupport::Listed, { PolyBase }, EVertexDirection::Output, PolyDerivedA, NAME_None }
		};
	}

	static TArray<FFindCase> GetNoFitCases()
	{
		const FName FloatDataType = GetFloatDataTypeName();
		const FName Int32DataType = GetInt32DataTypeName();
		const FName PolyDerivedA = GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA);
		return
		{
			{ TEXT("Listed input with no compatible data type"),
				ESupport::Listed, { FloatDataType, Int32DataType }, EVertexDirection::Input, PolyDerivedA, NAME_None },
			{ TEXT("Listed output with no compatible data type"),
				ESupport::Listed, { FloatDataType, Int32DataType }, EVertexDirection::Output, PolyDerivedA, NAME_None },
			{ TEXT("Listed with an empty list"), ESupport::Listed, {}, EVertexDirection::Input, FloatDataType, NAME_None },
			{ TEXT("Listed has nothing to match against an unset connected vertex"),
				ESupport::Listed, { FloatDataType }, EVertexDirection::Input, NAME_None, NAME_None }
		};
	}

	// A Fixed answer carries no list by contract. The populated list here shows Fixed ignores one anyway.
	static TArray<FFindCase> GetFixedCases()
	{
		const FName FloatDataType = GetFloatDataTypeName();
		return
		{
			{ TEXT("Fixed input"), ESupport::Fixed, {}, EVertexDirection::Input, FloatDataType, NAME_None },
			{ TEXT("Fixed output"), ESupport::Fixed, {}, EVertexDirection::Output, FloatDataType, NAME_None },
			{ TEXT("Fixed ignores a stray list"), ESupport::Fixed, { FloatDataType }, EVertexDirection::Input, FloatDataType, NAME_None }
		};
	}

	static TArray<FFindCase> GetAllCases()
	{
		TArray<FFindCase> Cases;
		Cases.Append(GetAnyCases());
		Cases.Append(GetExactMatchCases());
		Cases.Append(GetCastableCases());
		Cases.Append(GetDirectionCases());
		Cases.Append(GetNoFitCases());
		Cases.Append(GetFixedCases());
		return Cases;
	}

	static FName FindFromAnswer(const FFindCase& InCase)
	{
		return MakeSupport(InCase.Support, InCase.ListedDataTypes).FindSettable(InCase.Direction, InCase.ConnectedDataType);
	}

	static FName FindFromConfiguration(const FFindCase& InCase)
	{
		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		const FSupportAnswerConfiguration Configuration(InCase.Support, InCase.ListedDataTypes);
		return Configuration.FindSettableVertexDataType(Class, CurrentNode, GetVertexName(InCase.Direction), InCase.Direction,
			InCase.ConnectedDataType);
	}

	static FMetasoundFrontendClass MakeClassWithClassType(EMetasoundFrontendClassType InClassType, const FMetasoundFrontendClassInterface& InDefaultInterface)
	{
		FMetasoundFrontendClass Class;
		Class.Metadata.SetClassName(FMetasoundFrontendClassName{ "Test", "InterfaceForNode", "" });
		Class.Metadata.SetType(InClassType);
		Class.SetDefaultInterface(InDefaultInterface);
		return Class;
	}

	// One line per way the interface's vertices in one direction differ from the expected names, data types, and access types.
	template<typename ClassVertexType>
	static TArray<FString> FindVertexDifferences(const TArray<ClassVertexType>& InVertices, const TArray<ClassVertexType>& InExpected,
		const TCHAR* InDirection)
	{
		TArray<FString> Differences;
		if (InVertices.Num() != InExpected.Num())
		{
			Differences.Add(FString::Printf(TEXT("%d %s vertices, expected %d"), InVertices.Num(), InDirection, InExpected.Num()));
			return Differences;
		}

		for (int32 Index = 0; Index < InVertices.Num(); ++Index)
		{
			const ClassVertexType& Vertex = InVertices[Index];
			const ClassVertexType& Expected = InExpected[Index];
			if ((Vertex.Name != Expected.Name) || (Vertex.TypeName != Expected.TypeName) || (Vertex.AccessType != Expected.AccessType))
			{
				Differences.Add(FString::Printf(TEXT("The %s %s of data type %s differs from %s of data type %s"), InDirection, *Vertex.Name.ToString(),
					*Vertex.TypeName.ToString(), *Expected.Name.ToString(), *Expected.TypeName.ToString()));
			}
		}
		return Differences;
	}

	static FString DescribeInterfaceDifferences(const FMetasoundFrontendClassInterface& InInterface,
		const FMetasoundFrontendClassInterface& InExpected)
	{
		TArray<FString> Differences = FindVertexDifferences(InInterface.Inputs, InExpected.Inputs, TEXT("input"));
		Differences.Append(FindVertexDifferences(InInterface.Outputs, InExpected.Outputs, TEXT("output")));
		return FString::Join(Differences, TEXT("; "));
	}

	// The castable cases use the poly test hierarchy. The hierarchy registers when this module loads.
	static bool IsPolyTestHierarchyRegistered()
	{
		const FName PolyBase = GetPolyDataTypeName(EMetaSoundPolyTestType::Base);
		const FName PolyDerivedA = GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA);
		const FName PolyDerivedB = GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedB);
		return IsCastable(PolyDerivedA, PolyBase)
			&& IsCastable(PolyDerivedB, PolyBase)
			&& !IsCastable(PolyBase, PolyDerivedA)
			&& !IsCastable(PolyDerivedA, PolyDerivedB);
	}
}

TEST_CLASS(MetasoundNodeConfigDataTypeApiDefaultsTests, "Audio.Metasound.NodeConfig.DataTypeApi")
{
	TEST_METHOD(GetSettableVertexDataTypesReportsFixed)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		const FMetaSoundFrontendNodeConfiguration Configuration{};
		const FMetasoundFrontendNode ClassLevelNode(Class, TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::Make(Configuration));

		for (const EVertexDirection Direction : BothDirections)
		{
			const FName VertexName = GetVertexName(Direction);
			const FMetaSoundFrontendSettableDataTypes ClassLevelSupport =
				Configuration.GetSettableVertexDataTypes(Class, ClassLevelNode, VertexName, Direction);
			ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, ClassLevelSupport.Kind, TEXT("Class-level query reports Fixed")));
			ASSERT_THAT(IsTrue(ClassLevelSupport.ListedDataTypes.IsEmpty(), TEXT("Fixed reports no data types for a class-level query")));

			const FMetaSoundFrontendSettableDataTypes NodeLevelSupport =
				Configuration.GetSettableVertexDataTypes(Class, CurrentNode, VertexName, Direction);
			ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, NodeLevelSupport.Kind, TEXT("Node-level query reports Fixed")));
			ASSERT_THAT(IsTrue(NodeLevelSupport.ListedDataTypes.IsEmpty(), TEXT("Fixed reports no data types for a node-level query")));
		}
	}

	TEST_METHOD(CanSetVertexDataTypeRefuses)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		const FMetaSoundFrontendNodeConfiguration Configuration{};

		for (const EVertexDirection Direction : BothDirections)
		{
			// The vertex's own declared data type and unsetting are refused too: the base class cannot set any data type.
			for (const FName DataType : { GetFloatDataTypeName(), GetInt32DataTypeName(), FName() })
			{
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				Changes.AddDefaulted();
				const FName VertexName = GetVertexName(Direction);
				ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction, DataType, &Changes)));
				ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("A refused data type reports no changes")));
				ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction, DataType)));
			}
		}
	}

	// The default ResolveVertexDataType resolves through the support answer and retypes only the requested vertex. The default
	// ApplyVertexDataType ensures and refuses, so a configuration answering Listed or Any must override it.
	TEST_METHOD(DefaultResolveRetypesOnlyTheRequestedVertex)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		struct FSupportWithoutSetterConfiguration : public FMetaSoundFrontendNodeConfiguration
		{
			ESupport Support = ESupport::Fixed;

			UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
			virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
				const FMetasoundFrontendNode& InNode, FName InVertexName, EVertexDirection InDirection) const override
			{
				return MakeSupport(Support, { GetFloatDataTypeName(), GetInt32DataTypeName() });
			}
		};

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		for (const ESupport Support : { ESupport::Listed, ESupport::Any })
		{
			FSupportWithoutSetterConfiguration Configuration;
			Configuration.Support = Support;
			for (const EVertexDirection Direction : BothDirections)
			{
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				const FName VertexName = GetVertexName(Direction);
				ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction, GetInt32DataTypeName(), &Changes),
					TEXT("The default Resolve accepts what the support answer resolves")));
				ASSERT_THAT(AreEqual(1, Changes.Num(), TEXT("The default Resolve reports only the requested vertex")));
				ASSERT_THAT(AreEqual(GetInt32DataTypeName(), Changes[0].DataType));
				ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Changes[0].Kind));
			}
		}
	}

	TEST_METHOD(TrySetVertexDataTypeRefuses)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		FMetaSoundFrontendNodeConfiguration Configuration;

		// The vertex's own declared data type and unsetting are refused too: the base class cannot set any data type.
		for (const EVertexDirection Direction : BothDirections)
		{
			for (const FName DataType : { GetFloatDataTypeName(), GetInt32DataTypeName(), FName() })
			{
				const TInstancedStruct<FMetasoundFrontendClassInterface> Result =
					Configuration.TrySetVertexDataType(Class, CurrentNode, GetVertexName(Direction), Direction, DataType)
						? Configuration.OverrideDefaultInterface(Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				ASSERT_THAT(IsFalse(Result.IsValid(), TEXT("A refused set returns an invalid interface")));
			}
		}
	}
};

TEST_CLASS(MetasoundFindSettableVertexDataTypeTests, "Audio.Metasound.NodeConfig.DataTypeApi")
{
	TEST_METHOD(AnyReturnsConnectedDataType)
	{
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		for (const FFindCase& Case : GetAnyCases())
		{
			ASSERT_THAT(AreEqual(Case.Expected, FindFromAnswer(Case), Case.Description));
		}
	}

	TEST_METHOD(ListedPrefersExactMatch)
	{
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		ASSERT_THAT(IsTrue(IsPolyTestHierarchyRegistered(), TEXT("Poly test hierarchy is registered")));
		for (const FFindCase& Case : GetExactMatchCases())
		{
			ASSERT_THAT(AreEqual(Case.Expected, FindFromAnswer(Case), Case.Description));
		}
	}

	TEST_METHOD(ListedFallsBackToFirstCastableDataType)
	{
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		ASSERT_THAT(IsTrue(IsPolyTestHierarchyRegistered(), TEXT("Poly test hierarchy is registered")));
		for (const FFindCase& Case : GetCastableCases())
		{
			ASSERT_THAT(AreEqual(Case.Expected, FindFromAnswer(Case), Case.Description));
		}
	}

	TEST_METHOD(ListedCastabilityFollowsDirection)
	{
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		ASSERT_THAT(IsTrue(IsPolyTestHierarchyRegistered(), TEXT("Poly test hierarchy is registered")));
		for (const FFindCase& Case : GetDirectionCases())
		{
			ASSERT_THAT(AreEqual(Case.Expected, FindFromAnswer(Case), Case.Description));
		}
	}

	TEST_METHOD(ListedReturnsNoneWhenNothingFits)
	{
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		ASSERT_THAT(IsTrue(IsPolyTestHierarchyRegistered(), TEXT("Poly test hierarchy is registered")));
		for (const FFindCase& Case : GetNoFitCases())
		{
			ASSERT_THAT(AreEqual(Case.Expected, FindFromAnswer(Case), Case.Description));
		}
	}

	TEST_METHOD(FixedReturnsNone)
	{
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		for (const FFindCase& Case : GetFixedCases())
		{
			ASSERT_THAT(AreEqual(Case.Expected, FindFromAnswer(Case), Case.Description));
		}
	}

	TEST_METHOD(OverloadsAgree)
	{
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		ASSERT_THAT(IsTrue(IsPolyTestHierarchyRegistered(), TEXT("Poly test hierarchy is registered")));
		for (const FFindCase& Case : GetAllCases())
		{
			const FName FromAnswer = FindFromAnswer(Case);
			ASSERT_THAT(AreEqual(Case.Expected, FromAnswer, Case.Description));
			ASSERT_THAT(AreEqual(FromAnswer, FindFromConfiguration(Case), Case.Description));
		}
	}

	// The rule reads only the support answer, so its result still has to pass CanSetVertexDataType. A support answer only finds
	// data types it contains, so Any refuses an unregistered one. The configuration also refuses a vertex the node lacks.
	TEST_METHOD(ResultStillNeedsCanSetVertexDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		const FSupportAnswerConfiguration Configuration(EMetaSoundFrontendSettableDataTypeKind::Any, {});
		const FName Unregistered = GetUnregisteredDataTypeName();

		ASSERT_THAT(AreEqual(FName(), Configuration.FindSettableVertexDataType(Class, CurrentNode, InputName, EVertexDirection::Input, Unregistered),
			TEXT("Any does not adopt an unregistered connected data type")));
		ASSERT_THAT(AreEqual(FName(), FMetaSoundFrontendSettableDataTypes::MakeAny().FindSettable(EVertexDirection::Input, Unregistered),
			TEXT("Any does not adopt an unregistered connected data type")));

		const FName FromConfiguration = Configuration.FindSettableVertexDataType(Class, CurrentNode, MissingName, EVertexDirection::Input,
			GetFloatDataTypeName());
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), FromConfiguration, TEXT("The support answer alone adopts float for a vertex the node lacks")));

		TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
		Changes.AddDefaulted();
		ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, CurrentNode, MissingName, EVertexDirection::Input, FromConfiguration,
			&Changes)));
		ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("The refused data type reports no changes")));
	}
};

TEST_CLASS(MetasoundInterfaceForNodeTests, "Audio.Metasound.NodeConfig.DataTypeApi")
{
	TEST_METHOD(ExternalNodePresentsItsOverrideOrTheClassDefault)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class =
			MakeClassWithClassType(EMetasoundFrontendClassType::External, MakeClass(EMetasoundFrontendVertexAccessType::Reference).GetDefaultInterface());
		FMetasoundFrontendNode Node(Class, TInstancedStruct<FMetaSoundFrontendNodeConfiguration>());
		ASSERT_THAT(IsFalse(Node.ClassInterfaceOverride.IsValid(), TEXT("A node built with no configuration stores no override")));
		ASSERT_THAT(IsTrue(&Class.GetInterfaceForNode(Node) == &Class.GetDefaultInterface(),
			TEXT("A node with no override presents the class default")));

		const FMetasoundFrontendClassInterface Override = MakeClass(EMetasoundFrontendVertexAccessType::Value).GetDefaultInterface();
		Node.ClassInterfaceOverride = TInstancedStruct<FMetasoundFrontendClassInterface>::Make(Override);
		ASSERT_THAT(IsTrue(&Class.GetInterfaceForNode(Node) == Node.ClassInterfaceOverride.GetPtr(), TEXT("A node with an override presents it")));
		const FString Differences = DescribeInterfaceDifferences(Class.GetInterfaceForNode(Node), Override);
		ASSERT_THAT(IsTrue(Differences.IsEmpty(), FString::Printf(TEXT("The presented override is the stored one: %s"), *Differences)));
	}
};

TEST_CLASS(MetasoundVertexDataTypeChangeTests, "Audio.Metasound.NodeConfig.DataTypeApi")
{
	TEST_METHOD(DefaultEntryIsRetypedReference)
	{
		using namespace Metasound;

		FMetaSoundFrontendVertexDataTypeChange Change;
		ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Change.Kind, TEXT("Default entry is Retyped")));
		ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Reference, Change.AccessType, TEXT("Default entry has Reference access")));
		ASSERT_THAT(IsTrue(Change.DataType.IsNone(), TEXT("Default entry has no data type")));
		ASSERT_THAT(IsTrue(Change.VertexName.IsNone(), TEXT("Default entry names no vertex")));
		ASSERT_THAT(AreEqual(EVertexDirection::Input, Change.Direction, TEXT("Default entry has an initialized direction")));
	}

	TEST_METHOD(ReportsOnlyTheRequestedVertexAsRetyped)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		const FSupportAnswerConfiguration Configuration(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetFloatDataTypeName(), GetInt32DataTypeName() });

		for (const EVertexDirection Direction : BothDirections)
		{
			// Seeded so the test sees the call replace the list rather than append to it.
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			const FName VertexName = GetVertexName(Direction);
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction,
				GetInt32DataTypeName(), &Changes)));
			ASSERT_THAT(AreEqual(1, Changes.Num()));
			ASSERT_THAT(AreEqual(VertexName, Changes[0].VertexName, TEXT("The change names the requested vertex")));
			ASSERT_THAT(AreEqual(Direction, Changes[0].Direction, TEXT("The change names the requested direction")));
			ASSERT_THAT(AreEqual(GetInt32DataTypeName(), Changes[0].DataType));
			ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Changes[0].Kind, TEXT("The requested vertex is Retyped")));

			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction, GetInt32DataTypeName())));
		}
	}

	TEST_METHOD(ReportsARetypeToTheCurrentDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		const FSupportAnswerConfiguration Configuration(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetFloatDataTypeName(), GetInt32DataTypeName() });

		TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
		ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, InputName, EVertexDirection::Input,
			GetFloatDataTypeName(),
			&Changes)));
		ASSERT_THAT(AreEqual(1, Changes.Num()));
		ASSERT_THAT(AreEqual(GetFloatDataTypeName(), Changes[0].DataType));
		ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Changes[0].Kind, TEXT("A no-op retype is still Retyped")));
	}

	TEST_METHOD(AnswersFromTheSupportedDataTypes)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		const FName VertexName = InputName;
		const EVertexDirection Direction = EVertexDirection::Input;
		TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;

		const FSupportAnswerConfiguration ListedAnswer(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetFloatDataTypeName() });
		ASSERT_THAT(IsTrue(ListedAnswer.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction, GetFloatDataTypeName(), &Changes)));
		ASSERT_THAT(IsFalse(ListedAnswer.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction,
			GetInt32DataTypeName(), &Changes)));
		ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("An unlisted data type reports no changes")));

		const FSupportAnswerConfiguration AnyAnswer(EMetaSoundFrontendSettableDataTypeKind::Any, {});
		ASSERT_THAT(IsTrue(AnyAnswer.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction, GetInt32DataTypeName(), &Changes)));
		ASSERT_THAT(IsFalse(AnyAnswer.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction,
			GetUnregisteredDataTypeName(), &Changes)));
		ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("An unregistered data type reports no changes")));

		const FSupportAnswerConfiguration FixedAnswer(EMetaSoundFrontendSettableDataTypeKind::Fixed, { GetFloatDataTypeName() });
		ASSERT_THAT(IsFalse(FixedAnswer.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction, GetFloatDataTypeName(), &Changes)));
		ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("A Fixed vertex reports no changes")));
	}

	// NAME_None unsets a vertex. A Listed or Any vertex allows it only where the support value allows unset, and a Fixed one does not.
	TEST_METHOD(AcceptsUnsettingASettableVertex)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Value);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);

		const FSupportAnswerConfiguration NoUnsetAnswers[] =
		{
			FSupportAnswerConfiguration(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetFloatDataTypeName() }),
			FSupportAnswerConfiguration(EMetaSoundFrontendSettableDataTypeKind::Any, {})
		};
		for (const FSupportAnswerConfiguration& Configuration : NoUnsetAnswers)
		{
			for (const EVertexDirection Direction : BothDirections)
			{
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				Changes.AddDefaulted();
				ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, CurrentNode, GetVertexName(Direction), Direction,
					NAME_None, &Changes)));
				ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("A vertex whose support does not allow unset cannot be unset")));
			}
		}

		const FSupportAnswerConfiguration SettableAnswers[] =
		{
			FSupportAnswerConfiguration(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetFloatDataTypeName() }, true),
			FSupportAnswerConfiguration(EMetaSoundFrontendSettableDataTypeKind::Any, {}, true)
		};
		for (const FSupportAnswerConfiguration& Configuration : SettableAnswers)
		{
			for (const EVertexDirection Direction : BothDirections)
			{
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				const FName VertexName = GetVertexName(Direction);
				ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, VertexName, Direction, NAME_None,
					&Changes)));
				ASSERT_THAT(AreEqual(1, Changes.Num()));
				ASSERT_THAT(AreEqual(VertexName, Changes[0].VertexName, TEXT("The change names the requested vertex")));
				ASSERT_THAT(AreEqual(Direction, Changes[0].Direction, TEXT("The change names the requested direction")));
				ASSERT_THAT(IsTrue(Changes[0].DataType.IsNone(), TEXT("The change unsets the vertex")));
				ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Changes[0].Kind, TEXT("Unsetting is a retype")));
				ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Value, Changes[0].AccessType, TEXT("Unsetting keeps the declared access")));
			}
		}

		const FSupportAnswerConfiguration FixedAnswer(EMetaSoundFrontendSettableDataTypeKind::Fixed, {});
		TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
		Changes.AddDefaulted();
		ASSERT_THAT(IsFalse(FixedAnswer.CanSetVertexDataType(Class, CurrentNode, InputName, EVertexDirection::Input,
			NAME_None, &Changes)));
		ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("A Fixed vertex cannot be unset")));
	}

	TEST_METHOD(RefusesAVertexTheNodeDoesNotHave)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		const FSupportAnswerConfiguration Configuration(EMetaSoundFrontendSettableDataTypeKind::Any, {});

		struct FMissingVertex
		{
			FName VertexName;
			EVertexDirection Direction = EVertexDirection::Input;
		};
		const FMissingVertex MissingVertices[] =
		{
			{ MissingName, EVertexDirection::Input },
			{ MissingName, EVertexDirection::Output },
			{ InputName, EVertexDirection::Output },
			{ OutputName, EVertexDirection::Input }
		};
		for (const FMissingVertex& Missing : MissingVertices)
		{
			for (const FName DataType : { GetFloatDataTypeName(), FName() })
			{
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				Changes.AddDefaulted();
				ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, CurrentNode, Missing.VertexName, Missing.Direction,
					DataType,
					&Changes)));
				ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("A missing vertex reports no changes")));
			}
		}
	}

	// The node's interface decides which vertices exist. A configuration can present vertices the class does not declare, and an
	// override can leave out a vertex the class's default interface declares.
	TEST_METHOD(AcceptsOnlyAVertexTheNodePresents)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FSupportAnswerConfiguration Configuration(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetInt32DataTypeName() });

		{
			const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Value);
			const FMetasoundFrontendClassInterface EmptyInterface{};
			const FMetasoundFrontendNode EmptyNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, EmptyInterface);
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, EmptyNode, InputName, EVertexDirection::Input,
				GetInt32DataTypeName(),
				&Changes),
				TEXT("A vertex only the class's default interface declares cannot be set")));
			ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("A refused vertex reports no changes")));
		}

		{
			const FMetasoundFrontendClass EmptyClass = MakeClassWithClassType(EMetasoundFrontendClassType::External, FMetasoundFrontendClassInterface());
			FMetasoundFrontendClassInterface CurrentInterface;
			FMetasoundFrontendClassOutput& CurrentOutput = CurrentInterface.Outputs.AddDefaulted_GetRef();
			CurrentOutput.Name = OutputName;
			CurrentOutput.TypeName = GetFloatDataTypeName();
			const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(EmptyClass, CurrentInterface);
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(EmptyClass, CurrentNode, OutputName, EVertexDirection::Output,
				GetInt32DataTypeName(), &Changes)));
			ASSERT_THAT(AreEqual(1, Changes.Num()));
			ASSERT_THAT(AreEqual(OutputName, Changes[0].VertexName, TEXT("The change names the vertex only the current interface has")));
			ASSERT_THAT(AreEqual(EVertexDirection::Output, Changes[0].Direction,
				TEXT("The change names the direction of the vertex only the current interface has")));
		}
	}

	// A node's current interface can be an override with other access types than the class's default interface. The node
	// presents the override, so its declaration wins.
	TEST_METHOD(ReportsTheCurrentInterfacesAccessType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FSupportAnswerConfiguration Configuration(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetInt32DataTypeName() });
		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface CurrentInterface = MakeClass(EMetasoundFrontendVertexAccessType::Value).GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
		for (const EVertexDirection Direction : BothDirections)
		{
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, GetVertexName(Direction), Direction,
				GetInt32DataTypeName(),
				&Changes)));
			ASSERT_THAT(AreEqual(1, Changes.Num()));
			ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Value, Changes[0].AccessType,
				TEXT("The change carries the access type the current interface declares")));
		}
	}

	TEST_METHOD(ReportsTheDeclaredAccessType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FSupportAnswerConfiguration Configuration(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetInt32DataTypeName() });

		const EMetasoundFrontendVertexAccessType DeclaredAccessTypes[] =
		{
			EMetasoundFrontendVertexAccessType::Value,
			EMetasoundFrontendVertexAccessType::Reference
		};
		for (const EMetasoundFrontendVertexAccessType AccessType : DeclaredAccessTypes)
		{
			const FMetasoundFrontendClass Class = MakeClass(AccessType);
			const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
			const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
			for (const EVertexDirection Direction : BothDirections)
			{
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, GetVertexName(Direction), Direction,
					GetInt32DataTypeName(), &Changes)));
				ASSERT_THAT(AreEqual(1, Changes.Num()));
				ASSERT_THAT(AreEqual(AccessType, Changes[0].AccessType, TEXT("The change carries the declared access type")));
			}
		}
	}

	TEST_METHOD(ReportsEachVertexsOwnAccessType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FSupportAnswerConfiguration Configuration(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetInt32DataTypeName() });
		const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Value, EMetasoundFrontendVertexAccessType::Reference);
		const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
		const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);

		TArray<FMetaSoundFrontendVertexDataTypeChange> InputChanges;
		ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, InputName, EVertexDirection::Input,
			GetInt32DataTypeName(),
			&InputChanges)));
		ASSERT_THAT(AreEqual(1, InputChanges.Num()));
		ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Value, InputChanges[0].AccessType, TEXT("Input reports Value")));

		TArray<FMetaSoundFrontendVertexDataTypeChange> OutputChanges;
		ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, OutputName, EVertexDirection::Output,
			GetInt32DataTypeName(),
			&OutputChanges)));
		ASSERT_THAT(AreEqual(1, OutputChanges.Num()));
		ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Reference, OutputChanges[0].AccessType, TEXT("Output reports Reference")));
	}

	TEST_METHOD(FallsBackToReferenceWhenNoAccessTypeIsDeclared)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApi;

		const FSupportAnswerConfiguration Configuration(EMetaSoundFrontendSettableDataTypeKind::Listed, { GetInt32DataTypeName() });

		// Declared on the class with an Unset access type.
		{
			const FMetasoundFrontendClass Class = MakeClass(EMetasoundFrontendVertexAccessType::Unset);
			const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
			const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);
			for (const EVertexDirection Direction : BothDirections)
			{
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, GetVertexName(Direction), Direction,
					GetInt32DataTypeName(), &Changes)));
				ASSERT_THAT(AreEqual(1, Changes.Num()));
				ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Reference, Changes[0].AccessType, TEXT("Falls back to Reference")));
			}
		}

		// On the current interface only, with an Unset access type, so no interface declares one for it.
		{
			const FMetasoundFrontendClass EmptyClass = MakeClassWithClassType(EMetasoundFrontendClassType::External, FMetasoundFrontendClassInterface());
			FMetasoundFrontendClassInterface CurrentInterface;
			FMetasoundFrontendClassInput& CurrentInput = CurrentInterface.Inputs.AddDefaulted_GetRef();
			CurrentInput.Name = InputName;
			CurrentInput.TypeName = GetFloatDataTypeName();
			CurrentInput.AccessType = EMetasoundFrontendVertexAccessType::Unset;
			const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(EmptyClass, CurrentInterface);
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(EmptyClass, CurrentNode, InputName, EVertexDirection::Input,
				GetInt32DataTypeName(), &Changes)));
			ASSERT_THAT(AreEqual(1, Changes.Num()));
			ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Reference, Changes[0].AccessType, TEXT("Falls back to Reference")));
		}

		// One name in both directions, Value on the input and Unset on the output, so the lookup must honor direction.
		{
			const FMetasoundFrontendClass Class =
				MakeClass(SharedName, EMetasoundFrontendVertexAccessType::Value, SharedName, EMetasoundFrontendVertexAccessType::Unset);
			const FMetasoundFrontendClassInterface& CurrentInterface = Class.GetDefaultInterface();
			const FMetasoundFrontendNode CurrentNode = Metasound::Test::NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, CurrentInterface);

			TArray<FMetaSoundFrontendVertexDataTypeChange> OutputChanges;
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, SharedName, EVertexDirection::Output,
				GetInt32DataTypeName(),
				&OutputChanges)));
			ASSERT_THAT(AreEqual(1, OutputChanges.Num()));
			ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Reference, OutputChanges[0].AccessType, TEXT("Output falls back to Reference")));

			TArray<FMetaSoundFrontendVertexDataTypeChange> InputChanges;
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, CurrentNode, SharedName, EVertexDirection::Input,
				GetInt32DataTypeName(),
				&InputChanges)));
			ASSERT_THAT(AreEqual(1, InputChanges.Num()));
			ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Value, InputChanges[0].AccessType, TEXT("Input keeps Value")));
		}
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
