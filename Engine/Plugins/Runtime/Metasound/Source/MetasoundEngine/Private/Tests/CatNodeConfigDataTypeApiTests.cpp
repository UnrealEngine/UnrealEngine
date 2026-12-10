// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CatNodeConfigTestUtils.h"
#include "MetasoundAudioBuffer.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundChannelAgnosticType.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "StructUtils/InstancedStruct.h"
#include "TypeFamily/ChannelTypeFamily.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

// Covers the node configuration data type API on the CAT Make, Break, and Casting configurations. Each sets the channel format of one
// vertex. Make and Break present one channel vertex per channel of the format, so changing the format adds and removes vertices.
// The configurations are private to MetasoundStandardNodes. Tests reach them through the node class registry and the base
// data type, as the builder does. Tests read the stored format through reflection.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::CatDataTypeApi
{
	static const FName MonoFormat = "Cat:Mono1Dot0";
	static const FName StereoFormat = "Cat:Stereo2Dot0";
	static const FName SurroundFormat = "Cat:Surround5Dot1";
	static const FName AbstractAmbisonicsFormat = "Cat:Ambisonics";
	static const FName DefaultAmbisonicsFormat = "Cat:AmbisonicsOrder1";
	static const FName CompositePlaceholderFormat = "Cat:CompositePlaceholder";
	static const FName UnregisteredFormat = "Cat:NotARegisteredFormat";
	static const FName CatInputName = "Input";
	static const FName CatOutputName = "Output";

	// A vertex a test case names.
	struct FTestVertex
	{
		FName Name;
		EVertexDirection Direction = EVertexDirection::Input;
	};

	// What sets the three configurations apart under the data type API.
	struct FCatNodeCase
	{
		const TCHAR* Name = TEXT("");
		FMetasoundFrontendClassName ClassName;
		FTestVertex SettableVertex{};

		// The property the configuration stores its format in.
		FName FormatPropertyName;

		// Make and Casting resolve an abstract format to its default concrete child. Break refuses it.
		bool bResolvesAbstractFormats = false;

		// Make and Break present one vertex per channel of their format, opposite the settable vertex.
		bool bHasChannelVertices = false;

		// The format a new node starts with.
		FName DefaultFormat;
	};

	static FCatNodeCase GetMakeCase()
	{
		return FCatNodeCase{ TEXT("Make"), FMetasoundFrontendClassName{ "Experimental", "CatMakeOperator", "" },
			FTestVertex{ CatOutputName, EVertexDirection::Output }, "Format", true, true, MonoFormat };
	}

	static FCatNodeCase GetBreakCase()
	{
		return FCatNodeCase{ TEXT("Break"), FMetasoundFrontendClassName{ "Experimental", "CatBreakOperator", "" },
			FTestVertex{ CatInputName, EVertexDirection::Input }, "Format", false, true, StereoFormat };
	}

	static FCatNodeCase GetCastingCase()
	{
		return FCatNodeCase{ TEXT("Casting"), FMetasoundFrontendClassName{ "Experimental", "CatCastingOperator", "" },
			FTestVertex{ CatOutputName, EVertexDirection::Output }, "ToType", true, false, MonoFormat };
	}

	static TArray<FCatNodeCase> GetCatNodeCases()
	{
		return { GetMakeCase(), GetBreakCase(), GetCastingCase() };
	}

	static EVertexDirection GetOppositeDirection(const EVertexDirection InDirection)
	{
		return (InDirection == EVertexDirection::Input) ? EVertexDirection::Output : EVertexDirection::Input;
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

	// A registered CAT node class and a configuration the registry created for it.
	struct FTestNode
	{
		FCatNodeCase Case;
		FMetasoundFrontendClass Class;
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration;

		const FNameProperty* FindFormatProperty() const
		{
			const UScriptStruct* ScriptStruct = Configuration.GetScriptStruct();
			return ScriptStruct ? CastField<FNameProperty>(ScriptStruct->FindPropertyByName(Case.FormatPropertyName)) : nullptr;
		}

		bool IsValid() const
		{
			return FindFormatProperty() != nullptr;
		}

		// The API is called through the base class, as the builder calls it.
		FMetaSoundFrontendNodeConfiguration& GetConfiguration()
		{
			return Configuration.GetMutable();
		}

		FName GetFormat() const
		{
			return FindFormatProperty()->GetPropertyValue_InContainer(Configuration.GetMemory());
		}

		void SetFormat(const FName InFormat)
		{
			FindFormatProperty()->SetPropertyValue_InContainer(Configuration.GetMutableMemory(), InFormat);
		}

		// The interface a node presents with the current configuration.
		FMetasoundFrontendClassInterface CreateConfiguredInterface() const
		{
			const TInstancedStruct<FMetasoundFrontendClassInterface> Override = Configuration.Get().OverrideDefaultInterface(Class);
			return Override.IsValid() ? Override.Get() : Class.GetDefaultInterface();
		}
	};

	using Metasound::Test::CatNodeConfig::MakeNodePresenting;

	// The format a configuration the registry creates holds before any set.
	static FName GetCreatedFormat(const FCatNodeCase& InCase)
	{
		FTestNode Node;
		Node.Case = InCase;
		const Frontend::FNodeClassRegistryKey Key(EMetasoundFrontendClassType::External, InCase.ClassName, 1, 0);
		Node.Configuration = Frontend::INodeClassRegistry::GetChecked().CreateFrontendNodeConfiguration(Key);
		return Node.IsValid() ? Node.GetFormat() : NAME_None;
	}

	static FTestNode CreateTestNode(const FCatNodeCase& InCase, const FName InFormat)
	{
		FTestNode Node;
		Node.Case = InCase;

		Frontend::INodeClassRegistry& Registry = Frontend::INodeClassRegistry::GetChecked();
		const Frontend::FNodeClassRegistryKey Key(EMetasoundFrontendClassType::External, InCase.ClassName, 1, 0);
		if (Registry.FindFrontendClassFromRegistered(Key, Node.Class))
		{
			Node.Configuration = Registry.CreateFrontendNodeConfiguration(Key);
			if (Node.IsValid())
			{
				Node.SetFormat(InFormat);
			}
		}
		return Node;
	}

	static TArray<FName> GetRegisteredFormats()
	{
		TArray<FName> Formats;
		for (const TSharedRef<const Audio::FChannelTypeFamily>& Format : Audio::GetChannelRegistry().GetAllChannelFormats())
		{
			Formats.Add(Format->GetName());
		}
		return Formats;
	}

	static bool IsAbstractFormat(const FName InFormat)
	{
		const Audio::FChannelTypeFamily* Channel = Audio::GetChannelRegistry().FindChannel(InFormat);
		return Channel && Channel->IsAbstract();
	}

	// Built from the channel registry, not through a configuration. It holds every concrete format. If the configuration
	// resolves abstract formats, it also holds every abstract format with a default concrete child.
	static TArray<FName> GetExpectedFormats(const FCatNodeCase& InCase)
	{
		TArray<FName> Formats;
		for (const FName Format : GetRegisteredFormats())
		{
			const bool bIsSettable = IsAbstractFormat(Format)
				? (InCase.bResolvesAbstractFormats && (Audio::GetChannelRegistry().FindConcreteChannel(Format) != nullptr))
				: true;
			if (bIsSettable)
			{
				Formats.Add(Format);
			}
		}
		return Formats;
	}

	// The channel vertex names a format presents, worked out from the channel registry rather than through a configuration.
	static TArray<FName> GetChannelNames(const FName InFormat)
	{
		TArray<FName> Names;
		if (const Audio::FChannelTypeFamily* Channel = Audio::GetChannelRegistry().FindConcreteChannel(InFormat))
		{
			for (int32 ChannelIndex = 0; ChannelIndex < Channel->NumChannels(); ++ChannelIndex)
			{
				if (const TOptional<Audio::FChannelTypeFamily::FChannelName> ChannelName = Channel->GetChannelName(ChannelIndex); ChannelName.IsSet())
				{
					Names.Add(ChannelName->Name);
				}
			}
		}
		return Names;
	}

	static TArray<FTestVertex> MakeVertices(const TArray<FName>& InNames, const EVertexDirection InDirection)
	{
		TArray<FTestVertex> Vertices;
		for (const FName Name : InNames)
		{
			Vertices.Add(FTestVertex{ Name, InDirection });
		}
		return Vertices;
	}

	static TArray<FName> GetNamesMissingFrom(const TArray<FName>& InNames, const TArray<FName>& InOtherNames)
	{
		TArray<FName> Missing;
		for (const FName Name : InNames)
		{
			if (!InOtherNames.Contains(Name))
			{
				Missing.Add(Name);
			}
		}
		return Missing;
	}

	static bool HaveSameVertices(const TArray<FTestVertex>& InLHS, const TArray<FTestVertex>& InRHS)
	{
		return GetSortedDescriptions(InLHS) == GetSortedDescriptions(InRHS);
	}

	// The channel count of the concrete format InFormat names or resolves to, worked out from the channel registry.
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

	static const FMetasoundFrontendVertex* FindNodeVertex(const FMetasoundFrontendNodeInterface& InInterface, const FTestVertex& InVertex)
	{
		auto HasName = [&InVertex](const FMetasoundFrontendVertex& InNodeVertex)
		{
			return InNodeVertex.Name == InVertex.Name;
		};

		if (InVertex.Direction == EVertexDirection::Input)
		{
			return InInterface.Inputs.FindByPredicate(HasName);
		}
		return InInterface.Outputs.FindByPredicate(HasName);
	}

	// Every vertex the configuration cannot set a data type on. These are the node's other vertices, the settable vertex's name in the
	// other direction, and a vertex the node lacks.
	static TArray<FTestVertex> GetFixedVertices(const FCatNodeCase& InCase, const FMetasoundFrontendClassInterface& InInterface)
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

		Vertices.RemoveAll([&InCase](const FTestVertex& InVertex)
		{
			return IsSameVertex(InVertex, InCase.SettableVertex);
		});
		Vertices.Add(FTestVertex{ InCase.SettableVertex.Name, GetOppositeDirection(InCase.SettableVertex.Direction) });
		Vertices.Add(FTestVertex{ FName("Missing"), InCase.SettableVertex.Direction });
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

	template<typename ClassVertexType>
	static bool HaveSameNamesAndDataTypes(const TArray<FMetasoundFrontendVertex>& InNodeVertices, const TArray<ClassVertexType>& InClassVertices)
	{
		if (InNodeVertices.Num() != InClassVertices.Num())
		{
			return false;
		}

		for (int32 Index = 0; Index < InNodeVertices.Num(); ++Index)
		{
			if ((InNodeVertices[Index].Name != InClassVertices[Index].Name) || (InNodeVertices[Index].TypeName != InClassVertices[Index].TypeName))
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

	// The change list names exactly the vertices the returned interface changes against InBefore. Each entry carries the vertex's
	// data type and access type after the change, or before it for a removed vertex. The returned interface must match the one the
	// mutated configuration derives. Use it only if the set changes the settable vertex's data type. The change list always reports
	// that vertex.
	static void TestSetMatchesChangeList(FAutomationTestBase& InTest, const FString& InContext,
		const FMetaSoundFrontendNodeConfiguration& InMutatedConfiguration, const FMetasoundFrontendClass& InClass,
		const FMetasoundFrontendClassInterface& InBefore, const TArray<FMetaSoundFrontendVertexDataTypeChange>& InChanges,
		const FMetasoundFrontendClassInterface& InAfter)
	{
		const FVertexDiff Diff = DiffByDryRunUpdate(InBefore, InAfter);

		struct FKindCheck
		{
			const TCHAR* Description = TEXT("");
			EMetaSoundFrontendVertexChangeKind Kind = EMetaSoundFrontendVertexChangeKind::Retyped;
			const TArray<FTestVertex>* Updated = nullptr;
		};
		const FKindCheck KindChecks[] =
		{
			{ TEXT("retypes"), EMetaSoundFrontendVertexChangeKind::Retyped, &Diff.Retyped },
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
		const TInstancedStruct<FMetasoundFrontendClassInterface> Derived = InMutatedConfiguration.OverrideDefaultInterface(InClass);
		InTest.TestTrue(FString::Printf(TEXT("%s: the returned interface is the one the mutated configuration derives"), *InContext),
			Derived.IsValid() && IsFunctionallyEquivalent(Derived.Get(), InAfter));
	}

	static void TestSetMatchesChangeList(FAutomationTestBase& InTest, const FString& InContext, const FTestNode& InNode,
		const FMetasoundFrontendClassInterface& InBefore, const TArray<FMetaSoundFrontendVertexDataTypeChange>& InChanges,
		const FMetasoundFrontendClassInterface& InAfter)
	{
		TestSetMatchesChangeList(InTest, InContext, InNode.Configuration.Get(), InNode.Class, InBefore, InChanges, InAfter);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiSettableVertexIsPolymorphicConcreteAndOthersAreFixed,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.SettableVertexIsPolymorphicConcreteAndOthersAreFixed",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiSettableVertexIsPolymorphicConcreteAndOthersAreFixed::RunTest(const FString&)
	{
		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			FTestNode Node = CreateTestNode(Case, StereoFormat);
			if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), Case.Name), Node.IsValid()))
			{
				return false;
			}

			const FName CatBase = GetMetasoundDataTypeName<FChannelAgnosticType>();

			const FMetasoundFrontendClassInterface NodeInterface = Node.CreateConfiguredInterface();
			const FMetasoundFrontendNode InterfaceNode = MakeNodePresenting(Node.Class, NodeInterface);
			const FMetasoundFrontendNode ClassNode(Node.Class, Node.Configuration);
			const FMetasoundFrontendNode* const CurrentNodes[] = { &ClassNode, &InterfaceNode };
			for (const FMetasoundFrontendNode* CurrentNode : CurrentNodes)
			{
				const FString Level = FString::Printf(TEXT("%s, %s"), Case.Name,
					(CurrentNode == &InterfaceNode) ? TEXT("node level") : TEXT("class level"));

				const FMetaSoundFrontendSettableDataTypes Support =
					Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, *CurrentNode, Case.SettableVertex.Name,
						Case.SettableVertex.Direction);
				TestTrue(FString::Printf(TEXT("%s: %s is PolymorphicConcrete"), *Level, *DescribeVertex(Case.SettableVertex)),
					Support.Kind == EMetaSoundFrontendSettableDataTypeKind::PolymorphicConcrete);
				TestEqual(FString::Printf(TEXT("%s: %s reports the Cat base data type"), *Level, *DescribeVertex(Case.SettableVertex)),
					Support.BaseDataType, CatBase);
				TestTrue(FString::Printf(TEXT("%s: %s lists no data types"), *Level, *DescribeVertex(Case.SettableVertex)),
					Support.ListedDataTypes.IsEmpty());

				for (const FTestVertex& Vertex : GetFixedVertices(Case, NodeInterface))
				{
					const FMetaSoundFrontendSettableDataTypes FixedSupport =
						Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, *CurrentNode, Vertex.Name, Vertex.Direction);
					TestTrue(FString::Printf(TEXT("%s: %s is Fixed"), *Level, *DescribeVertex(Vertex)),
						FixedSupport.Kind == EMetaSoundFrontendSettableDataTypeKind::Fixed);
					TestTrue(FString::Printf(TEXT("%s: %s reports no data types"), *Level, *DescribeVertex(Vertex)),
						FixedSupport.ListedDataTypes.IsEmpty() && FixedSupport.BaseDataType.IsNone());
				}
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiCanSetAcceptsExactlyTheSettableFormats,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.CanSetAcceptsExactlyTheSettableFormats",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiCanSetAcceptsExactlyTheSettableFormats::RunTest(const FString&)
	{
		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			FTestNode Node = CreateTestNode(Case, StereoFormat);
			if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), Case.Name), Node.IsValid()))
			{
				return false;
			}

			const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Unchanged = Node.Configuration;
			const FMetasoundFrontendClassInterface NodeInterface = Node.CreateConfiguredInterface();
			const FMetasoundFrontendNode InterfaceNode = MakeNodePresenting(Node.Class, NodeInterface);

			const TArray<FName> SettableFormats = GetExpectedFormats(Case);
			TestTrue(FString::Printf(TEXT("%s: a concrete format is settable"), Case.Name), SettableFormats.Contains(StereoFormat));
			TestTrue(FString::Printf(TEXT("%s: an abstract format is settable only if the setter resolves it"), Case.Name),
				SettableFormats.Contains(AbstractAmbisonicsFormat) == Case.bResolvesAbstractFormats);

			// Every registered format, then registered data types outside the CAT family and names nothing registers.
			TArray<FName> DataTypes = GetRegisteredFormats();
			DataTypes.Append({ AbstractAmbisonicsFormat, GetMetasoundDataTypeName<int32>(), GetMetasoundDataTypeName<float>(),
				GetMetasoundDataTypeName<FAudioBuffer>(), UnregisteredFormat, NAME_None });
			for (const FName DataType : DataTypes)
			{
				const FString Context = FString::Printf(TEXT("%s, %s"), Case.Name, *DataType.ToString());

				// Seeded so the test sees the call replace the list rather than append to it.
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				Changes.AddDefaulted();
				const bool bCanSet = Node.GetConfiguration().CanSetVertexDataType(Node.Class, InterfaceNode, Case.SettableVertex.Name,
					Case.SettableVertex.Direction, DataType, &Changes);
				TestTrue(FString::Printf(TEXT("%s: accepted exactly when settable"), *Context), bCanSet == SettableFormats.Contains(DataType));
				TestTrue(FString::Printf(TEXT("%s: the check answers the same without a change list"), *Context),
					Node.GetConfiguration().CanSetVertexDataType(Node.Class, InterfaceNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
					DataType) == bCanSet);
				if (bCanSet)
				{
					const FMetaSoundFrontendVertexDataTypeChange* SettableChange = FindChange(Changes, Case.SettableVertex);
					TestTrue(FString::Printf(TEXT("%s: the change list retypes the settable vertex"), *Context),
						SettableChange && (SettableChange->Kind == EMetaSoundFrontendVertexChangeKind::Retyped));
				}
				else
				{
					TestTrue(FString::Printf(TEXT("%s: a refusal reports no changes"), *Context), Changes.IsEmpty());
				}
			}

			TestTrue(FString::Printf(TEXT("%s: a registered concrete format is accepted"), Case.Name),
				Node.GetConfiguration().CanSetVertexDataType(Node.Class, InterfaceNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
				SurroundFormat));
			TestFalse(FString::Printf(TEXT("%s: a registered data type outside the CAT family is refused"), Case.Name),
				Node.GetConfiguration().CanSetVertexDataType(Node.Class, InterfaceNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
				GetMetasoundDataTypeName<int32>()));
			TestTrue(FString::Printf(TEXT("%s: the check stores nothing"), Case.Name), Node.Configuration == Unchanged);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiTrySetReturnsTheInterfaceTheChangeListDescribes,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.TrySetReturnsTheInterfaceTheChangeListDescribes",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiTrySetReturnsTheInterfaceTheChangeListDescribes::RunTest(const FString&)
	{
		// Starting from mono, each step changes the format, widening, then widening again, then narrowing twice.
		const FName Steps[] = { StereoFormat, SurroundFormat, MonoFormat, StereoFormat };

		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			FTestNode Node = CreateTestNode(Case, MonoFormat);
			if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), Case.Name), Node.IsValid()))
			{
				return false;
			}

			for (const FName DataType : Steps)
			{
				const FString Context = FString::Printf(TEXT("%s, %s to %s"), Case.Name, *Node.GetFormat().ToString(), *DataType.ToString());
				const FMetasoundFrontendClassInterface Before = Node.CreateConfiguredInterface();
				const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Node.Class, Before);

				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				if (!TestTrue(FString::Printf(TEXT("%s: the check accepts the format"), *Context),
					Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
					DataType, &Changes)))
				{
					return false;
				}

				const TInstancedStruct<FMetasoundFrontendClassInterface> After =
					Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
						DataType)
						? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				if (!TestTrue(FString::Printf(TEXT("%s: the set accepts the format and returns an interface"), *Context), After.IsValid()))
				{
					return false;
				}

				TestEqual(*FString::Printf(TEXT("%s: the set writes the format"), *Context), Node.GetFormat(), DataType);
				TestSetMatchesChangeList(*this, Context, Node, Before, Changes, After.Get());
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiFormatChangeAddsAndRemovesChannelVertices,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.FormatChangeAddsAndRemovesChannelVertices",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiFormatChangeAddsAndRemovesChannelVertices::RunTest(const FString&)
	{
		// The expectations come from the channel registry, so the test first pins the formats they come from.
		const TArray<FName> MonoChannels = GetChannelNames(MonoFormat);
		const TArray<FName> StereoChannels = GetChannelNames(StereoFormat);
		const TArray<FName> SurroundChannels = GetChannelNames(SurroundFormat);
		TestTrue(TEXT("Mono has the single channel FC"), MonoChannels == TArray<FName>{ "FC" });
		TestTrue(TEXT("Stereo has the channels FL and FR"), StereoChannels == TArray<FName>{ "FL", "FR" });
		const bool bSurroundWidensStereo = (SurroundChannels.Num() > StereoChannels.Num())
			&& GetNamesMissingFrom(StereoChannels, SurroundChannels).IsEmpty();
		if (!TestTrue(TEXT("5.1 widens stereo"), bSurroundWidensStereo))
		{
			return false;
		}

		struct FStep
		{
			FName From;
			FName To;
		};
		const FStep Steps[] =
		{
			{ MonoFormat, StereoFormat },
			{ StereoFormat, SurroundFormat },
			{ SurroundFormat, StereoFormat },
			{ StereoFormat, MonoFormat }
		};

		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			const EVertexDirection ChannelDirection = GetOppositeDirection(Case.SettableVertex.Direction);
			for (const FStep& Step : Steps)
			{
				const FString Context = FString::Printf(TEXT("%s, %s to %s"), Case.Name, *Step.From.ToString(), *Step.To.ToString());
				FTestNode Node = CreateTestNode(Case, Step.From);
				if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), *Context), Node.IsValid()))
				{
					return false;
				}

				const FMetasoundFrontendClassInterface Before = Node.CreateConfiguredInterface();
				const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Node.Class, Before);
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				if (!TestTrue(FString::Printf(TEXT("%s: the check accepts the format"), *Context),
					Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
					Step.To, &Changes)))
				{
					return false;
				}

				const TArray<FTestVertex> Retyped = GetChangedVertices(Changes, EMetaSoundFrontendVertexChangeKind::Retyped);
				const TArray<FTestVertex> Added = GetChangedVertices(Changes, EMetaSoundFrontendVertexChangeKind::Added);
				const TArray<FTestVertex> Removed = GetChangedVertices(Changes, EMetaSoundFrontendVertexChangeKind::Removed);
				TestTrue(FString::Printf(TEXT("%s: only the settable vertex is retyped (%s)"), *Context, *DescribeVertices(Retyped)),
					HaveSameVertices(Retyped, { Case.SettableVertex }));

				TArray<FTestVertex> ExpectedAdded;
				TArray<FTestVertex> ExpectedRemoved;
				if (Case.bHasChannelVertices)
				{
					const TArray<FName> FromChannels = GetChannelNames(Step.From);
					const TArray<FName> ToChannels = GetChannelNames(Step.To);
					ExpectedAdded = MakeVertices(GetNamesMissingFrom(ToChannels, FromChannels), ChannelDirection);
					ExpectedRemoved = MakeVertices(GetNamesMissingFrom(FromChannels, ToChannels), ChannelDirection);
				}

				TestTrue(FString::Printf(TEXT("%s: the channel vertices the new format adds are Added (%s, expected %s)"), *Context,
					*DescribeVertices(Added), *DescribeVertices(ExpectedAdded)), HaveSameVertices(Added, ExpectedAdded));
				TestTrue(FString::Printf(TEXT("%s: the channel vertices the new format drops are Removed (%s, expected %s)"), *Context,
					*DescribeVertices(Removed), *DescribeVertices(ExpectedRemoved)), HaveSameVertices(Removed, ExpectedRemoved));

				for (const FMetaSoundFrontendVertexDataTypeChange& Change : Changes)
				{
					if (Change.Kind != EMetaSoundFrontendVertexChangeKind::Retyped)
					{
						TestEqual(*FString::Printf(TEXT("%s: %s is an audio channel"), *Context, *DescribeVertex(GetChangedVertex(Change))),
							Change.DataType,
							GetMetasoundDataTypeName<FAudioBuffer>());
						TestTrue(FString::Printf(TEXT("%s: %s is a reference"), *Context, *DescribeVertex(GetChangedVertex(Change))),
							Change.AccessType == EMetasoundFrontendVertexAccessType::Reference);
					}
				}

				const TInstancedStruct<FMetasoundFrontendClassInterface> After =
					Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
						Step.To)
						? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				if (!TestTrue(FString::Printf(TEXT("%s: the set accepts the format"), *Context), After.IsValid()))
				{
					return false;
				}

				TestSetMatchesChangeList(*this, Context, Node, Before, Changes, After.Get());
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiAbstractFormatResolvesOnMakeAndCastingAndIsRefusedOnBreak,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.AbstractFormatResolvesOnMakeAndCastingAndIsRefusedOnBreak",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiAbstractFormatResolvesOnMakeAndCastingAndIsRefusedOnBreak::RunTest(const FString&)
	{
		const Audio::FChannelTypeFamily* DefaultChild = Audio::GetChannelRegistry().FindConcreteChannel(AbstractAmbisonicsFormat);
		if (!TestTrue(TEXT("Ambisonics is an abstract format whose default concrete child is Ambisonics Order 1"),
			IsAbstractFormat(AbstractAmbisonicsFormat) && DefaultChild && (DefaultChild->GetName() == DefaultAmbisonicsFormat)))
		{
			return false;
		}

		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			FTestNode Node = CreateTestNode(Case, MonoFormat);
			if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), Case.Name), Node.IsValid()))
			{
				return false;
			}

			const FMetasoundFrontendClassInterface Before = Node.CreateConfiguredInterface();
			const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Node.Class, Before);
			if (Case.bResolvesAbstractFormats)
			{
				// The settable output produces the abstract pin's default concrete child, which casts to the abstract pin.
				TestEqual(*FString::Printf(TEXT("%s: the data type to set for an abstract pin is its default concrete child"), Case.Name),
					Node.GetConfiguration().FindSettableVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name,
					Case.SettableVertex.Direction, AbstractAmbisonicsFormat),
					DefaultAmbisonicsFormat);

				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				if (!TestTrue(FString::Printf(TEXT("%s: the check accepts the abstract format"), Case.Name),
					Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
					AbstractAmbisonicsFormat, &Changes)))
				{
					return false;
				}

				const FMetaSoundFrontendVertexDataTypeChange* SettableChange = FindChange(Changes, Case.SettableVertex);
				TestTrue(FString::Printf(TEXT("%s: the change list reports the default concrete child, not the requested data type"), Case.Name),
					SettableChange && (SettableChange->DataType == DefaultAmbisonicsFormat));

				const TInstancedStruct<FMetasoundFrontendClassInterface> After = Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode,
					Case.SettableVertex.Name, Case.SettableVertex.Direction, AbstractAmbisonicsFormat)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				if (!TestTrue(FString::Printf(TEXT("%s: the set accepts the abstract format"), Case.Name), After.IsValid()))
				{
					return false;
				}

				TestEqual(*FString::Printf(TEXT("%s: the set stores the default concrete child"), Case.Name), Node.GetFormat(), DefaultAmbisonicsFormat);
				const FMetasoundFrontendClassVertex* SettableVertex = FindClassVertex(After.Get(), Case.SettableVertex);
				TestTrue(FString::Printf(TEXT("%s: the returned interface sets the settable vertex with the default concrete child"), Case.Name),
					SettableVertex && (SettableVertex->TypeName == DefaultAmbisonicsFormat));
				TestSetMatchesChangeList(*this, FString::Printf(TEXT("%s, abstract ambisonics"), Case.Name), Node, Before, Changes, After.Get());
			}
			else
			{
				// A concrete input cannot take an abstract source.
				TestTrue(FString::Printf(TEXT("%s: no data type is settable for an abstract pin"), Case.Name),
					Node.GetConfiguration().FindSettableVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name,
					Case.SettableVertex.Direction, AbstractAmbisonicsFormat).IsNone());

				const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Unchanged = Node.Configuration;
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				Changes.AddDefaulted();
				TestFalse(FString::Printf(TEXT("%s: the check refuses the abstract format"), Case.Name),
					Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
					AbstractAmbisonicsFormat, &Changes));
				TestTrue(FString::Printf(TEXT("%s: the refusal reports no changes"), Case.Name), Changes.IsEmpty());

				const TInstancedStruct<FMetasoundFrontendClassInterface> Result = Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode,
					Case.SettableVertex.Name, Case.SettableVertex.Direction, AbstractAmbisonicsFormat)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				TestFalse(FString::Printf(TEXT("%s: the set refuses the abstract format and returns no interface"), Case.Name), Result.IsValid());
				TestTrue(FString::Printf(TEXT("%s: the refused set leaves the configuration unchanged"), Case.Name), Node.Configuration == Unchanged);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiReturnedInterfaceMatchesOverrideDefaultInterface,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.ReturnedInterfaceMatchesOverrideDefaultInterface",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiReturnedInterfaceMatchesOverrideDefaultInterface::RunTest(const FString&)
	{
		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			FTestNode Node = CreateTestNode(Case, MonoFormat);
			if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), Case.Name), Node.IsValid()))
			{
				return false;
			}

			TArray<FName> DataTypes = { StereoFormat, SurroundFormat, MonoFormat };
			if (Case.bResolvesAbstractFormats)
			{
				DataTypes.Add(AbstractAmbisonicsFormat);
			}

			for (const FName DataType : DataTypes)
			{
				const FString Context = FString::Printf(TEXT("%s, %s"), Case.Name, *DataType.ToString());
				const FMetasoundFrontendClassInterface Before = Node.CreateConfiguredInterface();
				const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Node.Class, Before);
				const TInstancedStruct<FMetasoundFrontendClassInterface> After =
					Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
						DataType)
						? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				if (!TestTrue(FString::Printf(TEXT("%s: the set accepts the format"), *Context), After.IsValid()))
				{
					return false;
				}

				const TInstancedStruct<FMetasoundFrontendClassInterface> Derived = Node.Configuration.Get().OverrideDefaultInterface(Node.Class);
				TestTrue(FString::Printf(TEXT("%s: the returned interface is what OverrideDefaultInterface derives from the mutated configuration"),
					*Context), Derived.IsValid() && IsFunctionallyEquivalent(Derived.Get(), After.Get()));

				// A configuration loaded with the stored format, as after a save and a reload, derives the same interface.
				const FTestNode Loaded = CreateTestNode(Case, Node.GetFormat());
				TestTrue(FString::Printf(TEXT("%s: the returned interface is what a configuration loaded with the stored format derives"),
					*Context), Loaded.IsValid() && IsFunctionallyEquivalent(Loaded.CreateConfiguredInterface(), After.Get()));
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiRefusalLeavesTheConfigurationUnchanged,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.RefusalLeavesTheConfigurationUnchanged",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiRefusalLeavesTheConfigurationUnchanged::RunTest(const FString&)
	{
		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			FTestNode Node = CreateTestNode(Case, StereoFormat);
			if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), Case.Name), Node.IsValid()))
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
				{ TEXT("a registered data type outside the CAT family"), Case.SettableVertex, GetMetasoundDataTypeName<int32>() },
				{ TEXT("another registered data type outside the CAT family"), Case.SettableVertex, GetMetasoundDataTypeName<float>() },
				{ TEXT("the data type of a channel vertex"), Case.SettableVertex, GetMetasoundDataTypeName<FAudioBuffer>() },
				{ TEXT("an unregistered format"), Case.SettableVertex, UnregisteredFormat },
				// The node has no unset state.
				{ TEXT("NAME_None"), Case.SettableVertex, NAME_None }
			};
			if (!Case.bResolvesAbstractFormats)
			{
				RefusedCases.Add({ TEXT("an abstract format"), Case.SettableVertex, AbstractAmbisonicsFormat });
			}
			for (const FTestVertex& Vertex : GetFixedVertices(Case, NodeInterface))
			{
				RefusedCases.Add({ FString::Printf(TEXT("a listed format on %s"), *DescribeVertex(Vertex)), Vertex, SurroundFormat });
				RefusedCases.Add({ FString::Printf(TEXT("NAME_None on %s"), *DescribeVertex(Vertex)), Vertex, NAME_None });
			}

			for (const FRefusedCase& Refused : RefusedCases)
			{
				const FString Context = FString::Printf(TEXT("%s, %s"), Case.Name, *Refused.Description);

				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				Changes.AddDefaulted();
				TestFalse(FString::Printf(TEXT("%s: the check refuses it"), *Context),
					Node.GetConfiguration().CanSetVertexDataType(Node.Class, InterfaceNode, Refused.Vertex.Name, Refused.Vertex.Direction,
					Refused.DataType, &Changes));
				TestTrue(FString::Printf(TEXT("%s: the refusal reports no changes"), *Context), Changes.IsEmpty());

				const TInstancedStruct<FMetasoundFrontendClassInterface> Result = Node.GetConfiguration().TrySetVertexDataType(Node.Class,
					InterfaceNode, Refused.Vertex.Name, Refused.Vertex.Direction, Refused.DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				TestFalse(FString::Printf(TEXT("%s: the set refuses it and returns no interface"), *Context), Result.IsValid());

				TestTrue(FString::Printf(TEXT("%s: the configuration is unchanged"), *Context), Node.Configuration == Unchanged);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiCurrentFormatReportsOnlyTheSettableVertex, "Audio.Metasound.NodeConfig.DataTypeApi.Cat.CurrentFormatReportsOnlyTheSettableVertex",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiCurrentFormatReportsOnlyTheSettableVertex::RunTest(const FString&)
	{
		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			TArray<TPair<FName, FName>> Requests = { { StereoFormat, StereoFormat } };
			if (Case.bResolvesAbstractFormats)
			{
				// Resolves to the format the node already has.
				Requests.Add({ AbstractAmbisonicsFormat, DefaultAmbisonicsFormat });
			}

			for (const TPair<FName, FName>& RequestAndCurrent : Requests)
			{
				const FName Request = RequestAndCurrent.Key;
				const FName Current = RequestAndCurrent.Value;
				const FString Context = FString::Printf(TEXT("%s, %s to %s"), Case.Name, *Current.ToString(), *Request.ToString());
				FTestNode Node = CreateTestNode(Case, Current);
				if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), *Context), Node.IsValid()))
				{
					return false;
				}

				const FMetasoundFrontendClassInterface Before = Node.CreateConfiguredInterface();
				const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Node.Class, Before);
				TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
				if (!TestTrue(FString::Printf(TEXT("%s: the check accepts the format"), *Context),
					Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
					Request, &Changes)))
				{
					return false;
				}

				// The settable vertex is reported, as the base configuration reports it, although nothing about it changes.
				TestTrue(FString::Printf(TEXT("%s: the change list holds only the settable vertex, retyped to its current data type"), *Context),
					(Changes.Num() == 1) && IsSameVertex(GetChangedVertex(Changes[0]), Case.SettableVertex) && (Changes[0].DataType == Current)
					&& (Changes[0].Kind == EMetaSoundFrontendVertexChangeKind::Retyped));

				const TInstancedStruct<FMetasoundFrontendClassInterface> After =
					Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
						Request)
						? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
				if (!TestTrue(FString::Printf(TEXT("%s: the set accepts the format"), *Context), After.IsValid()))
				{
					return false;
				}

				const FVertexDiff Diff = DiffByDryRunUpdate(Before, After.Get());
				TestTrue(FString::Printf(TEXT("%s: the returned interface changes no vertex"), *Context),
					Diff.Retyped.IsEmpty() && Diff.Added.IsEmpty() && Diff.Removed.IsEmpty());
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiTrySetAcceptsExactlyTheExpectedFormatsAndStoresTheConcreteFormat,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.TrySetAcceptsExactlyTheExpectedFormatsAndStoresTheConcreteFormat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiTrySetAcceptsExactlyTheExpectedFormatsAndStoresTheConcreteFormat::RunTest(const FString&)
	{
		// The setter accepts exactly the formats built from the channel registry. It stores the concrete format each one names or
		// resolves to. A refused data type leaves the configuration unchanged.
		TArray<FName> DataTypes = GetRegisteredFormats();
		DataTypes.Append({ AbstractAmbisonicsFormat, GetMetasoundDataTypeName<int32>(), UnregisteredFormat, NAME_None });

		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			const TArray<FName> ExpectedFormats = GetExpectedFormats(Case);
			for (const FName DataType : DataTypes)
			{
				const FString Context = FString::Printf(TEXT("%s, %s"), Case.Name, *DataType.ToString());
				FTestNode Node = CreateTestNode(Case, MonoFormat);
				if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), *Context), Node.IsValid()))
				{
					return false;
				}

				const TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Unchanged = Node.Configuration;
				const bool bAccepted = Node.GetConfiguration().TrySetVertexDataType(Node.Class,
					MakeNodePresenting(Node.Class, Node.CreateConfiguredInterface()), Case.SettableVertex.Name, Case.SettableVertex.Direction,
					DataType);

				TestTrue(FString::Printf(TEXT("%s: accepted exactly when expected"), *Context), bAccepted == ExpectedFormats.Contains(DataType));
				if (bAccepted)
				{
					const Audio::FChannelTypeFamily* Concrete = Audio::GetChannelRegistry().FindConcreteChannel(DataType);
					TestTrue(FString::Printf(TEXT("%s: the set stores the concrete format"), *Context),
						Concrete && (Node.GetFormat() == Concrete->GetName()));
				}
				else
				{
					TestTrue(FString::Printf(TEXT("%s: the refusal leaves the configuration unchanged"), *Context), Node.Configuration == Unchanged);
				}
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiFindSettableVertexDataTypeFindsCatFormats,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.FindSettableVertexDataTypeFindsCatFormats",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiFindSettableVertexDataTypeFindsCatFormats::RunTest(const FString&)
	{
		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			FTestNode Node = CreateTestNode(Case, MonoFormat);
			if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), Case.Name), Node.IsValid()))
			{
				return false;
			}

			const FMetasoundFrontendClassInterface NodeInterface = Node.CreateConfiguredInterface();
			const FMetasoundFrontendNode InterfaceNode = MakeNodePresenting(Node.Class, NodeInterface);
			const FTestVertex OppositeVertex{ Case.SettableVertex.Name, GetOppositeDirection(Case.SettableVertex.Direction) };

			struct FFindCase
			{
				FTestVertex Vertex{};
				FName ConnectedDataType;
				FName Expected;
			};
			TArray<FFindCase> FindCases =
			{
				{ Case.SettableVertex, StereoFormat, StereoFormat },
				{ Case.SettableVertex, SurroundFormat, SurroundFormat },
				// No CAT format casts to or from int32.
				{ Case.SettableVertex, GetMetasoundDataTypeName<int32>(), NAME_None },
				{ OppositeVertex, StereoFormat, NAME_None }
			};
			if (Case.bResolvesAbstractFormats)
			{
				FindCases.Add({ Case.SettableVertex, AbstractAmbisonicsFormat, DefaultAmbisonicsFormat });
			}

			for (const FFindCase& FindCase : FindCases)
			{
				const FString Context = FString::Printf(TEXT("%s, %s to %s"), Case.Name, *DescribeVertex(FindCase.Vertex),
					*FindCase.ConnectedDataType.ToString());
				const FName Found = Node.GetConfiguration().FindSettableVertexDataType(Node.Class, InterfaceNode, FindCase.Vertex.Name,
					FindCase.Vertex.Direction,
					FindCase.ConnectedDataType);
				TestEqual(*FString::Printf(TEXT("%s: the data type to set"), *Context), Found, FindCase.Expected);
				if (!Found.IsNone())
				{
					TestTrue(FString::Printf(TEXT("%s: the data type found can be set"), *Context),
						Node.GetConfiguration().CanSetVertexDataType(Node.Class, InterfaceNode, FindCase.Vertex.Name, FindCase.Vertex.Direction,
						Found));
				}
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiNewNodeStartsWithTheDefaultFormat,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.NewNodeStartsWithTheDefaultFormat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiNewNodeStartsWithTheDefaultFormat::RunTest(const FString&)
	{
		for (const FCatNodeCase& Case : GetCatNodeCases())
		{
			TestEqual(*FString::Printf(TEXT("%s: a new node starts with the expected default format"), Case.Name), GetCreatedFormat(Case),
				Case.DefaultFormat);
		}
		return true;
	}

	// A generic Cat input connects to the output of Make and Casting, so a caller connects it without asking for a data type. If asked
	// anyway, the generic Cat base resolves to its default concrete data type, mono.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiFindSettableVertexDataTypeForTheCatBaseTakesMono,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.FindSettableVertexDataTypeForTheCatBaseTakesMono",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiFindSettableVertexDataTypeForTheCatBaseTakesMono::RunTest(const FString&)
	{
		const FName CatBase = GetMetasoundDataTypeName<FChannelAgnosticType>();
		for (const FCatNodeCase& Case : { GetMakeCase(), GetCastingCase() })
		{
			FTestNode Node = CreateTestNode(Case, SurroundFormat);
			if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), Case.Name), Node.IsValid()))
			{
				return false;
			}

			const FMetasoundFrontendClassInterface NodeInterface = Node.CreateConfiguredInterface();
			const FMetasoundFrontendNode InterfaceNode = MakeNodePresenting(Node.Class, NodeInterface);
			TestTrue(FString::Printf(TEXT("%s: mono casts to the generic Cat data type"), Case.Name), IsCastable(MonoFormat, CatBase));

			const FName Found =
				Node.GetConfiguration().FindSettableVertexDataType(Node.Class, InterfaceNode, Case.SettableVertex.Name, Case.SettableVertex.Direction,
					CatBase);
			TestEqual(*FString::Printf(TEXT("%s: the data type found for a generic Cat pin is mono"), Case.Name), Found, MonoFormat);
		}
		return true;
	}

	// The composite placeholder has one unnamed channel. Make names it "In", with the channel index as the name number. The change
	// list must name that input as the update does.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiMakeCompositePlaceholderReportsItsUnnamedChannel,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.MakeCompositePlaceholderReportsItsUnnamedChannel",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiMakeCompositePlaceholderReportsItsUnnamedChannel::RunTest(const FString&)
	{
		const Audio::FChannelTypeFamily* Placeholder = Audio::GetChannelRegistry().FindChannel(CompositePlaceholderFormat);
		if (!TestTrue(TEXT("The composite placeholder is a concrete format with one unnamed channel"),
			Placeholder && !Placeholder->IsAbstract() && (Placeholder->NumChannels() == 1) && !Placeholder->GetChannelName(0).IsSet()))
		{
			return false;
		}

		const FCatNodeCase MakeCase = GetMakeCase();
		const FName UnnamedChannelInput("In", 0);

		struct FStep
		{
			FName From;
			FName To;
			TArray<FName> Added;
			TArray<FName> Removed;
		};
		const FStep Steps[] =
		{
			{ MonoFormat, CompositePlaceholderFormat, { UnnamedChannelInput }, GetChannelNames(MonoFormat) },
			{ CompositePlaceholderFormat, StereoFormat, GetChannelNames(StereoFormat), { UnnamedChannelInput } }
		};

		for (const FStep& Step : Steps)
		{
			const FString Context = FString::Printf(TEXT("Make, %s to %s"), *Step.From.ToString(), *Step.To.ToString());
			FTestNode Node = CreateTestNode(MakeCase, Step.From);
			if (!TestTrue(FString::Printf(TEXT("%s: the registry creates a configuration that stores a format"), *Context), Node.IsValid()))
			{
				return false;
			}

			const FMetasoundFrontendClassInterface Before = Node.CreateConfiguredInterface();
			const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Node.Class, Before);
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			if (!TestTrue(FString::Printf(TEXT("%s: the check accepts the format"), *Context),
				Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode, MakeCase.SettableVertex.Name, MakeCase.SettableVertex.Direction,
				Step.To, &Changes)))
			{
				return false;
			}

			const TArray<FTestVertex> Added = GetChangedVertices(Changes, EMetaSoundFrontendVertexChangeKind::Added);
			const TArray<FTestVertex> Removed = GetChangedVertices(Changes, EMetaSoundFrontendVertexChangeKind::Removed);
			const TArray<FTestVertex> ExpectedAdded = MakeVertices(Step.Added, EVertexDirection::Input);
			const TArray<FTestVertex> ExpectedRemoved = MakeVertices(Step.Removed, EVertexDirection::Input);
			TestTrue(FString::Printf(TEXT("%s: the inputs the format adds are Added (%s, expected %s)"), *Context, *DescribeVertices(Added),
				*DescribeVertices(ExpectedAdded)), HaveSameVertices(Added, ExpectedAdded));
			TestTrue(FString::Printf(TEXT("%s: the inputs the format drops are Removed (%s, expected %s)"), *Context, *DescribeVertices(Removed),
				*DescribeVertices(ExpectedRemoved)), HaveSameVertices(Removed, ExpectedRemoved));

			const TInstancedStruct<FMetasoundFrontendClassInterface> After =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, MakeCase.SettableVertex.Name, MakeCase.SettableVertex.Direction,
					Step.To)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			if (!TestTrue(FString::Printf(TEXT("%s: the set accepts the format"), *Context), After.IsValid()))
			{
				return false;
			}

			TestSetMatchesChangeList(*this, Context, Node, Before, Changes, After.Get());
		}
		return true;
	}

	// Places a CAT Make from an abstract-typed pin as the builder does. It picks the data type, checks it, sets it, and applies the
	// configuration to a node in a document.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FCatDataTypeApiBuilderMakeFromAbstractDataTypeTakesTheDefaultChild,
		"Audio.Metasound.NodeConfig.DataTypeApi.Cat.Builder.MakeFromAbstractDataTypeTakesTheDefaultChild",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FCatDataTypeApiBuilderMakeFromAbstractDataTypeTakesTheDefaultChild::RunTest(const FString&)
	{
		const FCatNodeCase MakeCase = GetMakeCase();

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder("CatDataTypeApiMakeFromAbstractDataType", Result);
		if (!TestNotNull(TEXT("A patch builder is created"), PatchBuilder)
			|| !TestTrue(TEXT("The patch builder reports success"), Result == EMetaSoundBuilderResult::Succeeded))
		{
			return false;
		}

		// The builder registry holds a transient builder, and its document, until it finishes building. The subsystem's
		// UnregisterBuilder only forgets builders registered by name, and CreatePatchBuilder does not register by name.
		const FMetasoundFrontendClassName BuilderClassName =
			PatchBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
		ON_SCOPE_EXIT
		{
			Frontend::IDocumentBuilderRegistry::GetChecked().FinishBuilding(BuilderClassName);
		};

		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder->GetBuilder();
		const FMetasoundFrontendNode* AddedNode = Builder.AddNodeByClassName(MakeCase.ClassName);
		if (!TestNotNull(TEXT("The builder adds a CAT Make node"), AddedNode))
		{
			return false;
		}

		// Copied out, because editing the document can move the node and its class.
		const FGuid NodeID = AddedNode->GetID();
		const FMetasoundFrontendNodeInterface NodeBefore = AddedNode->Interface;
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration = AddedNode->Configuration;
		const FMetasoundFrontendClass* FoundClass = Builder.FindDependency(AddedNode->ClassID);
		if (!TestNotNull(TEXT("The node has a class"), FoundClass) || !TestTrue(TEXT("The node has a configuration"), Configuration.IsValid()))
		{
			return false;
		}
		const FMetasoundFrontendClass Class = *FoundClass;
		const FMetasoundFrontendClassInterface Before = Class.GetInterfaceForNode(*AddedNode);
		const FMetasoundFrontendNode BeforeNode = MakeNodePresenting(Class, Before);

		const FMetasoundFrontendVertex* OutputBefore = FindNodeVertex(NodeBefore, MakeCase.SettableVertex);
		if (!TestNotNull(TEXT("The node has the settable output"), OutputBefore)
			|| !TestTrue(TEXT("The node starts with an output in a format other than first-order ambisonics"), OutputBefore->TypeName != DefaultAmbisonicsFormat))
		{
			return false;
		}
		const FGuid OutputVertexID = OutputBefore->VertexID;

		const FName DataTypeToSet =
			Configuration.Get().FindSettableVertexDataType(Class, BeforeNode, MakeCase.SettableVertex.Name, MakeCase.SettableVertex.Direction,
				AbstractAmbisonicsFormat);
		TestEqual(TEXT("The data type to set for the abstract pin is its default concrete child"), DataTypeToSet, DefaultAmbisonicsFormat);

		TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
		if (!TestTrue(TEXT("The check accepts the data type"),
			Configuration.GetMutable().CanSetVertexDataType(Class, BeforeNode, MakeCase.SettableVertex.Name, MakeCase.SettableVertex.Direction,
			DataTypeToSet, &Changes)))
		{
			return false;
		}

		const TInstancedStruct<FMetasoundFrontendClassInterface> After =
			Configuration.GetMutable().TrySetVertexDataType(Class, BeforeNode, MakeCase.SettableVertex.Name, MakeCase.SettableVertex.Direction,
				DataTypeToSet)
				? Configuration.GetMutable().OverrideDefaultInterface(Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
		if (!TestTrue(TEXT("The set accepts the data type"), After.IsValid()))
		{
			return false;
		}

		TestSetMatchesChangeList(*this, TEXT("Make placed from an abstract pin"), Configuration.Get(), Class, Before, Changes, After.Get());

		if (!TestTrue(TEXT("The builder applies the configuration"), Builder.SetNodeConfiguration(NodeID, Configuration)))
		{
			return false;
		}

		const FMetasoundFrontendNode* Node = Builder.FindNode(NodeID);
		if (!TestNotNull(TEXT("The node is still in the document"), Node))
		{
			return false;
		}

		const FMetasoundFrontendVertex* Output = FindNodeVertex(Node->Interface, MakeCase.SettableVertex);
		TestTrue(TEXT("The node's output takes the default concrete child of the abstract data type"), Output && (Output->TypeName == DefaultAmbisonicsFormat));
		TestTrue(TEXT("The node's output keeps its vertex ID"), Output && (Output->VertexID == OutputVertexID));

		TArray<FName> InputNames;
		for (const FMetasoundFrontendVertex& Input : Node->Interface.Inputs)
		{
			InputNames.Add(Input.Name);
		}
		TestTrue(TEXT("The node has one input per ambisonic channel"), InputNames == GetChannelNames(DefaultAmbisonicsFormat));

		TestTrue(TEXT("The node presents the interface the set returned"),
			HaveSameNamesAndDataTypes(Node->Interface.Inputs, After.Get().Inputs) && HaveSameNamesAndDataTypes(Node->Interface.Outputs, After.Get().Outputs));

		FTestNode AppliedNode;
		AppliedNode.Case = MakeCase;
		AppliedNode.Class = Class;
		AppliedNode.Configuration = Node->Configuration;
		TestTrue(TEXT("The node's configuration stores the default concrete child"),
			AppliedNode.IsValid() && (AppliedNode.GetFormat() == DefaultAmbisonicsFormat));
		return true;
	}
} // namespace Metasound::Test::CatDataTypeApi

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
