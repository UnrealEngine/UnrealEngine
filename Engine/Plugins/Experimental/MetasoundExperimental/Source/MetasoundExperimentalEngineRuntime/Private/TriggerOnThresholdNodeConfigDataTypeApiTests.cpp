// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CatNodeConfigTestUtils.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertex.h"
#include "Misc/AutomationTest.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

// Covers the node configuration data type API on the Trigger On Threshold configuration. Setting In retypes Threshold with it.
// The configuration is private to MetasoundExperimentalRuntime. Tests reach it through the node class registry and the base
// configuration, as the builder does, and read the stored data type through reflection.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::TriggerOnThresholdDataTypeApi
{
	using Metasound::Test::CatNodeConfig::MakeNodePresenting;

	static const FMetasoundFrontendClassName TriggerOnThresholdClassName{ "UE", "Trigger On Threshold", "" };
	static const FName DataTypePropertyName = "DataType";
	static const FName UnregisteredDataType = "NotARegisteredDataType";

	// A vertex a test case names.
	struct FTestVertex
	{
		FName Name;
		EVertexDirection Direction = EVertexDirection::Input;
	};

	static const FTestVertex InputValueVertex{ "In", EVertexDirection::Input };
	static const FTestVertex InputThresholdVertex{ "Threshold", EVertexDirection::Input };

	// The data types In takes.
	static TArray<FName> GetListedDataTypes()
	{
		return { GetMetasoundDataTypeName<float>(), GetMetasoundDataTypeName<int32>(), GetMetasoundDataTypeName<FAudioBuffer>() };
	}

	// An audio In compares against a float Threshold.
	static FName GetExpectedThresholdDataType(const FName InInputDataType)
	{
		return (InInputDataType == GetMetasoundDataTypeName<FAudioBuffer>()) ? GetMetasoundDataTypeName<float>() : InInputDataType;
	}

	static bool IsSameVertex(const FTestVertex& InLHS, const FTestVertex& InRHS)
	{
		return (InLHS.Name == InRHS.Name) && (InLHS.Direction == InRHS.Direction);
	}

	static FTestVertex GetChangedVertex(const FMetaSoundFrontendVertexDataTypeChange& InChange)
	{
		return FTestVertex{ InChange.VertexName, InChange.Direction };
	}

	// A description identifies a vertex, so sorted descriptions compare vertex sets.
	static FString DescribeVertex(const FTestVertex& InVertex)
	{
		const TCHAR* Direction = (InVertex.Direction == EVertexDirection::Input) ? TEXT("input") : TEXT("output");
		return FString::Printf(TEXT("%s %s"), Direction, *InVertex.Name.ToString());
	}

	static TArray<FString> GetSortedDescriptions(const TArray<FTestVertex>& InVertices)
	{
		TArray<FString> Descriptions;
		for (const FTestVertex& Vertex : InVertices)
		{
			Descriptions.Add(DescribeVertex(Vertex));
		}
		Descriptions.Sort();
		return Descriptions;
	}

	static FString DescribeVertices(const TArray<FTestVertex>& InVertices)
	{
		return FString::Printf(TEXT("[%s]"), *FString::Join(GetSortedDescriptions(InVertices), TEXT(", ")));
	}

	static bool HaveSameVertices(const TArray<FTestVertex>& InLHS, const TArray<FTestVertex>& InRHS)
	{
		return GetSortedDescriptions(InLHS) == GetSortedDescriptions(InRHS);
	}

	static bool HaveSameNames(TArray<FName> InLHS, TArray<FName> InRHS)
	{
		InLHS.Sort(FNameLexicalLess());
		InRHS.Sort(FNameLexicalLess());
		return InLHS == InRHS;
	}

	static TArray<FTestVertex> GetChangedVertices(const TArray<FMetaSoundFrontendVertexDataTypeChange>& InChanges,
		const EMetaSoundFrontendVertexChangeKind InKind)
	{
		TArray<FTestVertex> Vertices;
		for (const FMetaSoundFrontendVertexDataTypeChange& Change : InChanges)
		{
			if (Change.Kind == InKind)
			{
				Vertices.Add(GetChangedVertex(Change));
			}
		}
		return Vertices;
	}

	static const FMetaSoundFrontendVertexDataTypeChange* FindChange(const TArray<FMetaSoundFrontendVertexDataTypeChange>& InChanges,
		const FTestVertex& InVertex)
	{
		return InChanges.FindByPredicate([&InVertex](const FMetaSoundFrontendVertexDataTypeChange& InChange)
		{
			return IsSameVertex(GetChangedVertex(InChange), InVertex);
		});
	}

	static const FMetasoundFrontendClassVertex* FindClassVertex(const FMetasoundFrontendClassInterface& InInterface, const FTestVertex& InVertex)
	{
		auto HasName = [&InVertex](const FMetasoundFrontendClassVertex& InClassVertex)
		{
			return InClassVertex.Name == InVertex.Name;
		};

		if (InVertex.Direction == EVertexDirection::Input)
		{
			return InInterface.Inputs.FindByPredicate(HasName);
		}
		return InInterface.Outputs.FindByPredicate(HasName);
	}

	static FName GetVertexDataType(const FMetasoundFrontendClassInterface& InInterface, const FTestVertex& InVertex)
	{
		const FMetasoundFrontendClassVertex* Vertex = FindClassVertex(InInterface, InVertex);
		return Vertex ? Vertex->TypeName : NAME_None;
	}

	// Every vertex the configuration cannot set a data type on. These are the node's other vertices, In as an output, and a
	// vertex the node lacks.
	static TArray<FTestVertex> GetFixedVertices(const FMetasoundFrontendClassInterface& InInterface)
	{
		TArray<FTestVertex> Vertices;
		for (const FMetasoundFrontendClassInput& Input : InInterface.Inputs)
		{
			Vertices.Add(FTestVertex{ Input.Name, EVertexDirection::Input });
		}

		for (const FMetasoundFrontendClassOutput& Output : InInterface.Outputs)
		{
			Vertices.Add(FTestVertex{ Output.Name, EVertexDirection::Output });
		}

		Vertices.RemoveAll([](const FTestVertex& InVertex)
		{
			return IsSameVertex(InVertex, InputValueVertex);
		});
		Vertices.Add(FTestVertex{ InputValueVertex.Name, EVertexDirection::Output });
		Vertices.Add(FTestVertex{ FName("Missing"), EVertexDirection::Input });
		return Vertices;
	}

	// The comparison auto-update and editor validation make when they re-derive a node's interface from its configuration.
	static bool IsFunctionallyEquivalent(const FMetasoundFrontendClassInterface& InLHS, const FMetasoundFrontendClassInterface& InRHS)
	{
		if ((InLHS.Inputs.Num() != InRHS.Inputs.Num()) || (InLHS.Outputs.Num() != InRHS.Outputs.Num()))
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

	// The vertices the builder retypes, adds, and removes when it applies a class interface to a node interface.
	struct FVertexDiff
	{
		TArray<FTestVertex> Retyped;
		TArray<FTestVertex> Added;
		TArray<FTestVertex> Removed;
	};

	// Runs the builder's update as a dry run on a node interface built from InBefore, and records what it changes.
	static FVertexDiff DiffByDryRunUpdate(const FMetasoundFrontendClassInterface& InBefore, const FMetasoundFrontendClassInterface& InAfter)
	{
		const FMetasoundFrontendNodeInterface NodeBefore(InBefore);
		FVertexDiff Diff;
		auto OnInputRemoved = [&Diff](const FMetasoundFrontendVertex& InVertex)
		{
			Diff.Removed.Add(FTestVertex{ InVertex.Name, EVertexDirection::Input });
		};
		auto OnOutputRemoved = [&Diff](const FMetasoundFrontendVertex& InVertex)
		{
			Diff.Removed.Add(FTestVertex{ InVertex.Name, EVertexDirection::Output });
		};
		auto OnInputTypeChanged = [&Diff](const FMetasoundFrontendVertex& InVertex)
		{
			Diff.Retyped.Add(FTestVertex{ InVertex.Name, EVertexDirection::Input });
		};
		auto OnOutputTypeChanged = [&Diff](const FMetasoundFrontendVertex& InVertex)
		{
			Diff.Retyped.Add(FTestVertex{ InVertex.Name, EVertexDirection::Output });
		};

		FMetasoundFrontendNodeInterface DryRun = NodeBefore;
		PRAGMA_DISABLE_INTERNAL_WARNINGS
		DryRun.Update(InAfter, OnInputRemoved, OnOutputRemoved, OnInputTypeChanged, OnOutputTypeChanged);
		PRAGMA_ENABLE_INTERNAL_WARNINGS

		// Update reports no callback for an added vertex, so a name the node did not have before is one.
		auto AddNewVertices = [&Diff](const TArray<FMetasoundFrontendVertex>& InBeforeVertices,
			const TArray<FMetasoundFrontendVertex>& InAfterVertices, const EVertexDirection InDirection)
		{
			for (const FMetasoundFrontendVertex& AfterVertex : InAfterVertices)
			{
				const bool bWasPresent = InBeforeVertices.ContainsByPredicate([&AfterVertex](const FMetasoundFrontendVertex& InBeforeVertex)
				{
					return InBeforeVertex.Name == AfterVertex.Name;
				});
				if (!bWasPresent)
				{
					Diff.Added.Add(FTestVertex{ AfterVertex.Name, InDirection });
				}
			}
		};
		AddNewVertices(NodeBefore.Inputs, DryRun.Inputs, EVertexDirection::Input);
		AddNewVertices(NodeBefore.Outputs, DryRun.Outputs, EVertexDirection::Output);
		return Diff;
	}

	// The registered Trigger On Threshold class and a configuration the registry created for it.
	struct FTestNode
	{
		FMetasoundFrontendClass Class;
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration;

		const FNameProperty* FindDataTypeProperty() const
		{
			const UScriptStruct* ScriptStruct = Configuration.GetScriptStruct();
			return ScriptStruct ? CastField<FNameProperty>(ScriptStruct->FindPropertyByName(DataTypePropertyName)) : nullptr;
		}

		bool IsValid() const
		{
			return FindDataTypeProperty() != nullptr;
		}

		// The API is called through the base configuration, as the builder calls it.
		FMetaSoundFrontendNodeConfiguration& GetConfiguration()
		{
			return Configuration.GetMutable();
		}

		FName GetDataType() const
		{
			return FindDataTypeProperty()->GetPropertyValue_InContainer(Configuration.GetMemory());
		}

		void SetDataType(const FName InDataType)
		{
			FindDataTypeProperty()->SetPropertyValue_InContainer(Configuration.GetMutableMemory(), InDataType);
		}

		// The interface a node presents with the current configuration.
		FMetasoundFrontendClassInterface CreateConfiguredInterface() const
		{
			const TInstancedStruct<FMetasoundFrontendClassInterface> Override = Configuration.Get().OverrideDefaultInterface(Class);
			return Override.IsValid() ? Override.Get() : Class.GetDefaultInterface();
		}
	};

	static FTestNode CreateRegisteredTestNode()
	{
		FTestNode Node;
		Frontend::INodeClassRegistry& Registry = Frontend::INodeClassRegistry::GetChecked();
		const Frontend::FNodeClassRegistryKey Key(EMetasoundFrontendClassType::External, TriggerOnThresholdClassName, 1, 0);
		if (Registry.FindFrontendClassFromRegistered(Key, Node.Class))
		{
			Node.Configuration = Registry.CreateFrontendNodeConfiguration(Key);
		}
		return Node;
	}

	static FTestNode CreateTestNode(const FName InDataType)
	{
		FTestNode Node = CreateRegisteredTestNode();
		if (Node.IsValid())
		{
			Node.SetDataType(InDataType);
		}
		return Node;
	}

	// The change list names exactly the vertices the returned interface changes against InBefore, plus In, which it always reports.
	// Each entry carries the vertex's data type and access type after the change, or before it for a removed vertex. The returned
	// interface must match the one the mutated configuration derives.
	static void TestSetMatchesChangeList(FAutomationTestBase& InTest, const FString& InContext, const FTestNode& InNode,
		const FMetasoundFrontendClassInterface& InBefore, const TArray<FMetaSoundFrontendVertexDataTypeChange>& InChanges,
		const FMetasoundFrontendClassInterface& InAfter)
	{
		const FVertexDiff Diff = DiffByDryRunUpdate(InBefore, InAfter);

		TArray<FTestVertex> ExpectedRetyped = Diff.Retyped;
		const bool bUpdateRetypesInput = ExpectedRetyped.ContainsByPredicate([](const FTestVertex& InVertex)
		{
			return IsSameVertex(InVertex, InputValueVertex);
		});
		if (!bUpdateRetypesInput)
		{
			ExpectedRetyped.Add(InputValueVertex);
		}

		struct FKindCheck
		{
			const TCHAR* Description = TEXT("");
			EMetaSoundFrontendVertexChangeKind Kind = EMetaSoundFrontendVertexChangeKind::Retyped;
			const TArray<FTestVertex>* Updated = nullptr;
		};
		const FKindCheck KindChecks[] =
		{
			{ TEXT("retypes"), EMetaSoundFrontendVertexChangeKind::Retyped, &ExpectedRetyped },
			{ TEXT("adds"), EMetaSoundFrontendVertexChangeKind::Added, &Diff.Added },
			{ TEXT("removes"), EMetaSoundFrontendVertexChangeKind::Removed, &Diff.Removed }
		};
		for (const FKindCheck& KindCheck : KindChecks)
		{
			const TArray<FTestVertex> Reported = GetChangedVertices(InChanges, KindCheck.Kind);
			InTest.TestTrue(FString::Printf(TEXT("%s: the update %s exactly the vertices the change list names (change list %s, update %s)"),
				*InContext, KindCheck.Description, *DescribeVertices(Reported), *DescribeVertices(*KindCheck.Updated)),
				HaveSameVertices(Reported, *KindCheck.Updated));
		}

		for (const FMetaSoundFrontendVertexDataTypeChange& Change : InChanges)
		{
			const FString Vertex = FString::Printf(TEXT("%s: %s"), *InContext, *DescribeVertex(GetChangedVertex(Change)));
			if (Change.Kind == EMetaSoundFrontendVertexChangeKind::Removed)
			{
				const FMetasoundFrontendClassVertex* BeforeVertex = FindClassVertex(InBefore, GetChangedVertex(Change));
				InTest.TestTrue(FString::Printf(TEXT("%s is removed with the data type it had"), *Vertex),
					BeforeVertex && (BeforeVertex->TypeName == Change.DataType));
				InTest.TestTrue(FString::Printf(TEXT("%s is removed with the access type it was declared with"), *Vertex),
					BeforeVertex && (BeforeVertex->AccessType == Change.AccessType));
			}
			else
			{
				const FMetasoundFrontendClassVertex* AfterVertex = FindClassVertex(InAfter, GetChangedVertex(Change));
				InTest.TestTrue(FString::Printf(TEXT("%s carries the data type the returned interface gives it"), *Vertex),
					AfterVertex && (AfterVertex->TypeName == Change.DataType));
				InTest.TestTrue(FString::Printf(TEXT("%s carries the access type the returned interface gives it"), *Vertex),
					AfterVertex && (AfterVertex->AccessType == Change.AccessType));
			}
		}

		// Node construction, auto-update, and editor validation re-derive the interface from the configuration.
		const TInstancedStruct<FMetasoundFrontendClassInterface> Derived = InNode.Configuration.Get().OverrideDefaultInterface(InNode.Class);
		InTest.TestTrue(FString::Printf(TEXT("%s: the returned interface is the one the mutated configuration derives"), *InContext),
			Derived.IsValid() && IsFunctionallyEquivalent(Derived.Get(), InAfter));
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTriggerOnThresholdDataTypeApiInputIsListedAndOthersAreFixed,
		"Audio.Metasound.NodeConfig.DataTypeApi.TriggerOnThreshold.InputIsListedAndOthersAreFixed",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTriggerOnThresholdDataTypeApiInputIsListedAndOthersAreFixed::RunTest(const FString&)
	{
		FTestNode Node = CreateTestNode(GetMetasoundDataTypeName<int32>());
		if (!TestTrue(TEXT("The registry creates a configuration that stores a data type"), Node.IsValid()))
		{
			return false;
		}

		const FMetasoundFrontendClassInterface NodeInterface = Node.CreateConfiguredInterface();
		const FMetasoundFrontendNode InterfaceNode = MakeNodePresenting(Node.Class, NodeInterface);
		const FMetasoundFrontendNode ClassNode(Node.Class, Node.Configuration);
		const FMetasoundFrontendNode* const CurrentNodes[] = { &ClassNode, &InterfaceNode };
		for (const FMetasoundFrontendNode* CurrentNode : CurrentNodes)
		{
			const TCHAR* Level = (CurrentNode == &InterfaceNode) ? TEXT("node level") : TEXT("class level");

			const FMetaSoundFrontendSettableDataTypes Support =
				Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, *CurrentNode, InputValueVertex.Name, InputValueVertex.Direction);
			TestTrue(FString::Printf(TEXT("%s: %s is Listed"), Level, *DescribeVertex(InputValueVertex)),
				Support.Kind == EMetaSoundFrontendSettableDataTypeKind::Listed);
			TestTrue(FString::Printf(TEXT("%s: %s lists Float, Int32, and Audio"), Level, *DescribeVertex(InputValueVertex)),
				HaveSameNames(Support.ListedDataTypes, GetListedDataTypes()));
			TestFalse(FString::Printf(TEXT("%s: %s cannot be unset"), Level, *DescribeVertex(InputValueVertex)), Support.bAllowsUnset);

			for (const FTestVertex& Vertex : GetFixedVertices(NodeInterface))
			{
				const FMetaSoundFrontendSettableDataTypes FixedSupport =
					Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, *CurrentNode, Vertex.Name, Vertex.Direction);
				TestTrue(FString::Printf(TEXT("%s: %s is Fixed"), Level, *DescribeVertex(Vertex)),
					FixedSupport.Kind == EMetaSoundFrontendSettableDataTypeKind::Fixed);
				TestTrue(FString::Printf(TEXT("%s: %s lists no data types"), Level, *DescribeVertex(Vertex)),
					FixedSupport.ListedDataTypes.IsEmpty());
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTriggerOnThresholdDataTypeApiCanSetAcceptsExactlyTheListedDataTypes,
		"Audio.Metasound.NodeConfig.DataTypeApi.TriggerOnThreshold.CanSetAcceptsExactlyTheListedDataTypes",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTriggerOnThresholdDataTypeApiCanSetAcceptsExactlyTheListedDataTypes::RunTest(const FString&)
	{
		FTestNode Node = CreateTestNode(GetMetasoundDataTypeName<float>());
		if (!TestTrue(TEXT("The registry creates a configuration that stores a data type"), Node.IsValid()))
		{
			return false;
		}

		const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Unchanged = Node.Configuration;
		const FMetasoundFrontendNode InterfaceNode = MakeNodePresenting(Node.Class, Node.CreateConfiguredInterface());
		const TArray<FName> ListedDataTypes = GetListedDataTypes();

		TArray<FName> DataTypes = ListedDataTypes;
		DataTypes.Append({ GetMetasoundDataTypeName<bool>(), GetMetasoundDataTypeName<FTrigger>(), NAME_None });
		for (const FName DataType : DataTypes)
		{
			const FString Context = DataType.IsNone() ? FString(TEXT("NAME_None")) : DataType.ToString();

			// Seeded so the test sees the call replace the list rather than append to it.
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			const bool bCanSet = Node.GetConfiguration().CanSetVertexDataType(Node.Class, InterfaceNode, InputValueVertex.Name,
				InputValueVertex.Direction, DataType, &Changes);
			TestTrue(FString::Printf(TEXT("%s: accepted exactly when listed"), *Context), bCanSet == ListedDataTypes.Contains(DataType));
			TestTrue(FString::Printf(TEXT("%s: the check answers the same without a change list"), *Context),
				Node.GetConfiguration().CanSetVertexDataType(Node.Class, InterfaceNode, InputValueVertex.Name, InputValueVertex.Direction,
				DataType) == bCanSet);
			if (bCanSet)
			{
				const FMetaSoundFrontendVertexDataTypeChange* InputChange = FindChange(Changes, InputValueVertex);
				TestTrue(FString::Printf(TEXT("%s: the change list retypes In to the requested data type"), *Context),
					InputChange && (InputChange->Kind == EMetaSoundFrontendVertexChangeKind::Retyped) && (InputChange->DataType == DataType));
			}
			else
			{
				TestTrue(FString::Printf(TEXT("%s: a refusal reports no changes"), *Context), Changes.IsEmpty());
			}
		}

		TestTrue(TEXT("The check stores nothing"), Node.Configuration == Unchanged);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTriggerOnThresholdDataTypeApiThresholdFollowsInputDataType,
		"Audio.Metasound.NodeConfig.DataTypeApi.TriggerOnThreshold.ThresholdFollowsInputDataType",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTriggerOnThresholdDataTypeApiThresholdFollowsInputDataType::RunTest(const FString&)
	{
		TestEqual(TEXT("An Int32 In takes an Int32 Threshold"), GetExpectedThresholdDataType(GetMetasoundDataTypeName<int32>()),
			GetMetasoundDataTypeName<int32>());
		TestEqual(TEXT("A Float In takes a Float Threshold"), GetExpectedThresholdDataType(GetMetasoundDataTypeName<float>()),
			GetMetasoundDataTypeName<float>());
		TestEqual(TEXT("An Audio In takes a Float Threshold"), GetExpectedThresholdDataType(GetMetasoundDataTypeName<FAudioBuffer>()),
			GetMetasoundDataTypeName<float>());

		for (const FName From : GetListedDataTypes())
		{
			for (const FName To : GetListedDataTypes())
			{
				const FString Context = FString::Printf(TEXT("%s to %s"), *From.ToString(), *To.ToString());
				FTestNode Node = CreateTestNode(From);
				if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a data type"), *Context), Node.IsValid()))
				{
					return false;
				}

				const FMetasoundFrontendClassInterface Before = Node.CreateConfiguredInterface();
				const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Node.Class, Before);
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				if (!TestTrue(FString::Printf(TEXT("%s: the check accepts the data type"), *Context),
					Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, InputValueVertex.Name, InputValueVertex.Direction, To,
						&Changes)))
				{
					return false;
				}

				const FName ExpectedThreshold = GetExpectedThresholdDataType(To);
				const bool bThresholdChanges = GetExpectedThresholdDataType(From) != ExpectedThreshold;

				const FMetaSoundFrontendVertexDataTypeChange* InputChange = FindChange(Changes, InputValueVertex);
				TestTrue(FString::Printf(TEXT("%s: the change list retypes In"), *Context),
					InputChange && (InputChange->Kind == EMetaSoundFrontendVertexChangeKind::Retyped) && (InputChange->DataType == To));

				const FMetaSoundFrontendVertexDataTypeChange* ThresholdChange = FindChange(Changes, InputThresholdVertex);
				if (bThresholdChanges)
				{
					TestTrue(FString::Printf(TEXT("%s: the change list retypes Threshold to %s"), *Context, *ExpectedThreshold.ToString()),
						ThresholdChange && (ThresholdChange->Kind == EMetaSoundFrontendVertexChangeKind::Retyped)
							&& (ThresholdChange->DataType == ExpectedThreshold));
				}
				else
				{
					TestTrue(FString::Printf(TEXT("%s: the change list leaves out Threshold, whose data type stays"), *Context),
						ThresholdChange == nullptr);
				}

				TArray<FTestVertex> ExpectedChanged = { InputValueVertex };
				if (bThresholdChanges)
				{
					ExpectedChanged.Add(InputThresholdVertex);
				}
				TArray<FTestVertex> Changed;
				for (const FMetaSoundFrontendVertexDataTypeChange& Change : Changes)
				{
					Changed.Add(GetChangedVertex(Change));
				}
				TestTrue(FString::Printf(TEXT("%s: the change list names only In and a retyped Threshold (%s)"), *Context,
					*DescribeVertices(Changed)), HaveSameVertices(Changed, ExpectedChanged));

				const TInstancedStruct<FMetasoundFrontendClassInterface> After =
					Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, InputValueVertex.Name, InputValueVertex.Direction, To)
						? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				if (!TestTrue(FString::Printf(TEXT("%s: the set accepts the data type and returns an interface"), *Context), After.IsValid()))
				{
					return false;
				}

				TestEqual(*FString::Printf(TEXT("%s: the returned interface gives In the set data type"), *Context),
					GetVertexDataType(After.Get(), InputValueVertex), To);
				TestEqual(*FString::Printf(TEXT("%s: the returned interface gives Threshold the paired data type"), *Context),
					GetVertexDataType(After.Get(), InputThresholdVertex), ExpectedThreshold);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTriggerOnThresholdDataTypeApiTrySetReturnsTheInterfaceTheChangeListDescribes,
		"Audio.Metasound.NodeConfig.DataTypeApi.TriggerOnThreshold.TrySetReturnsTheInterfaceTheChangeListDescribes",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTriggerOnThresholdDataTypeApiTrySetReturnsTheInterfaceTheChangeListDescribes::RunTest(const FString&)
	{
		// Starting from Float, the steps visit every ordered pair of distinct listed data types.
		const FName Steps[] =
		{
			GetMetasoundDataTypeName<int32>(),
			GetMetasoundDataTypeName<FAudioBuffer>(),
			GetMetasoundDataTypeName<float>(),
			GetMetasoundDataTypeName<FAudioBuffer>(),
			GetMetasoundDataTypeName<int32>(),
			GetMetasoundDataTypeName<float>()
		};

		FTestNode Node = CreateTestNode(GetMetasoundDataTypeName<float>());
		if (!TestTrue(TEXT("The registry creates a configuration that stores a data type"), Node.IsValid()))
		{
			return false;
		}

		for (const FName DataType : Steps)
		{
			const FString Context = FString::Printf(TEXT("%s to %s"), *Node.GetDataType().ToString(), *DataType.ToString());
			const FMetasoundFrontendClassInterface Before = Node.CreateConfiguredInterface();
			const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Node.Class, Before);

			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			if (!TestTrue(FString::Printf(TEXT("%s: the check accepts the data type"), *Context),
				Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, InputValueVertex.Name, InputValueVertex.Direction, DataType,
					&Changes)))
			{
				return false;
			}

			const TInstancedStruct<FMetasoundFrontendClassInterface> After =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, InputValueVertex.Name, InputValueVertex.Direction, DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			if (!TestTrue(FString::Printf(TEXT("%s: the set accepts the data type and returns an interface"), *Context), After.IsValid()))
			{
				return false;
			}

			TestEqual(*FString::Printf(TEXT("%s: the set stores the data type"), *Context), Node.GetDataType(), DataType);
			TestSetMatchesChangeList(*this, Context, Node, Before, Changes, After.Get());
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTriggerOnThresholdDataTypeApiRefusalLeavesTheConfigurationUnchanged,
		"Audio.Metasound.NodeConfig.DataTypeApi.TriggerOnThreshold.RefusalLeavesTheConfigurationUnchanged",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTriggerOnThresholdDataTypeApiRefusalLeavesTheConfigurationUnchanged::RunTest(const FString&)
	{
		// Not the default, so a refusal that resets the configuration shows.
		FTestNode Node = CreateTestNode(GetMetasoundDataTypeName<int32>());
		if (!TestTrue(TEXT("The registry creates a configuration that stores a data type"), Node.IsValid()))
		{
			return false;
		}

		const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Unchanged = Node.Configuration;
		const FMetasoundFrontendClassInterface NodeInterface = Node.CreateConfiguredInterface();
		const FMetasoundFrontendNode InterfaceNode = MakeNodePresenting(Node.Class, NodeInterface);

		struct FRefusedCase
		{
			FString Description;
			FTestVertex Vertex{};
			FName DataType;
		};
		TArray<FRefusedCase> RefusedCases =
		{
			{ TEXT("Bool on In"), InputValueVertex, GetMetasoundDataTypeName<bool>() },
			{ TEXT("Trigger on In"), InputValueVertex, GetMetasoundDataTypeName<FTrigger>() },
			{ TEXT("an unregistered data type on In"), InputValueVertex, UnregisteredDataType },
			// The node has no unset state.
			{ TEXT("NAME_None on In"), InputValueVertex, NAME_None }
		};
		for (const FTestVertex& Vertex : GetFixedVertices(NodeInterface))
		{
			RefusedCases.Add({ FString::Printf(TEXT("a listed data type on %s"), *DescribeVertex(Vertex)), Vertex,
				GetMetasoundDataTypeName<float>() });
			RefusedCases.Add({ FString::Printf(TEXT("NAME_None on %s"), *DescribeVertex(Vertex)), Vertex, NAME_None });
		}

		for (const FRefusedCase& Refused : RefusedCases)
		{
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			TestFalse(FString::Printf(TEXT("%s: the check refuses it"), *Refused.Description),
				Node.GetConfiguration().CanSetVertexDataType(Node.Class, InterfaceNode, Refused.Vertex.Name, Refused.Vertex.Direction,
				Refused.DataType, &Changes));
			TestTrue(FString::Printf(TEXT("%s: the refusal reports no changes"), *Refused.Description), Changes.IsEmpty());

			TestFalse(FString::Printf(TEXT("%s: the set refuses it"), *Refused.Description),
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, InterfaceNode, Refused.Vertex.Name, Refused.Vertex.Direction,
				Refused.DataType));
			TestTrue(FString::Printf(TEXT("%s: the configuration is unchanged"), *Refused.Description), Node.Configuration == Unchanged);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTriggerOnThresholdDataTypeApiReturnedInterfaceMatchesOverrideDefaultInterface,
		"Audio.Metasound.NodeConfig.DataTypeApi.TriggerOnThreshold.ReturnedInterfaceMatchesOverrideDefaultInterface",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTriggerOnThresholdDataTypeApiReturnedInterfaceMatchesOverrideDefaultInterface::RunTest(const FString&)
	{
		FTestNode Node = CreateTestNode(GetMetasoundDataTypeName<float>());
		if (!TestTrue(TEXT("The registry creates a configuration that stores a data type"), Node.IsValid()))
		{
			return false;
		}

		for (const FName DataType : GetListedDataTypes())
		{
			const FString Context = DataType.ToString();
			const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Node.Class, Node.CreateConfiguredInterface());
			const TInstancedStruct<FMetasoundFrontendClassInterface> After =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, InputValueVertex.Name, InputValueVertex.Direction, DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			if (!TestTrue(FString::Printf(TEXT("%s: the set accepts the data type"), *Context), After.IsValid()))
			{
				return false;
			}

			const TInstancedStruct<FMetasoundFrontendClassInterface> Derived = Node.Configuration.Get().OverrideDefaultInterface(Node.Class);
			TestTrue(FString::Printf(TEXT("%s: the returned interface is what OverrideDefaultInterface derives from the mutated configuration"),
				*Context), Derived.IsValid() && IsFunctionallyEquivalent(Derived.Get(), After.Get()));

			// A configuration loaded with the stored data type, as after a save and a reload, derives the same interface.
			const FTestNode Loaded = CreateTestNode(Node.GetDataType());
			TestTrue(FString::Printf(TEXT("%s: the returned interface is what a configuration loaded with the stored data type derives"),
				*Context), Loaded.IsValid() && IsFunctionallyEquivalent(Loaded.CreateConfiguredInterface(), After.Get()));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FTriggerOnThresholdDataTypeApiNewNodeStartsWithFloat,
		"Audio.Metasound.NodeConfig.DataTypeApi.TriggerOnThreshold.NewNodeStartsWithFloat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FTriggerOnThresholdDataTypeApiNewNodeStartsWithFloat::RunTest(const FString&)
	{
		const FTestNode Node = CreateRegisteredTestNode();
		if (!TestTrue(TEXT("The registry creates a configuration that stores a data type"), Node.IsValid()))
		{
			return false;
		}

		const FName FloatDataType = GetMetasoundDataTypeName<float>();
		TestEqual(TEXT("A new node stores Float"), Node.GetDataType(), FloatDataType);

		const FMetasoundFrontendClassInterface Interface = Node.CreateConfiguredInterface();
		TestEqual(TEXT("A new node presents a Float In"), GetVertexDataType(Interface, InputValueVertex), FloatDataType);
		TestEqual(TEXT("A new node presents a Float Threshold"), GetVertexDataType(Interface, InputThresholdVertex), FloatDataType);
		return true;
	}
} // namespace Metasound::Test::TriggerOnThresholdDataTypeApi

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
