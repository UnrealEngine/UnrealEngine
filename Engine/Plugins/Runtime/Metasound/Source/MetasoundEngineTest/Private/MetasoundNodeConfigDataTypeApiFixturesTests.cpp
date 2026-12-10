// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDynamicInterfaceNodeConfiguration.h"
#include "MetasoundEnumConverterNode.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeConfigDataTypeApiTestChecks.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundPolymorphic.h"
#include "MetaSoundPolyTestNode.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"
#include "MetasoundVertex.h"
#include "Misc/ScopeExit.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"

// Covers the node configuration data type API on the polymorphic test configuration and on test-only configurations. It also
// covers the fixture nodes, and the two checks every implementer reachable from this module must pass.

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests
{
	namespace DataTypeApiChecks = Metasound::Test::NodeConfigDataTypeApiChecks;

	static const FName BuilderName = "NodeConfigDataTypeApiFixturesTestBuilder";
	static const FName LeftName = "Left";
	static const FName RightName = "Right";
	static const FName SelectorName = "Selector";
	static const FName ExtraName = "Extra";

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

	static FName GetTriggerDataTypeName()
	{
		return GetMetasoundDataTypeName<FTrigger>();
	}

	static FName GetUnregisteredDataTypeName()
	{
		return FName("NodeConfigDataTypeApiFixturesUnregisteredDataType");
	}

	static FName GetPolyDataTypeName(EMetaSoundPolyTestType InPolyDataType)
	{
		return PolyTestNode::GetDataTypeName(InPolyDataType);
	}

	// The polymorphic test node's vertex names. The test-only configurations reuse them.
	static FVertexName GetPolyInputName()
	{
		return PolyTestNode::InputVertexName;
	}

	static FVertexName GetPolyOutputName()
	{
		return PolyTestNode::OutputVertexName;
	}

	static TArray<FName> GetPolyDataTypeNames()
	{
		return { GetPolyDataTypeName(EMetaSoundPolyTestType::Base), GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA),
			GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedB) };
	}

	// A vertex is named by its direction and name, so a description identifies it, and sorted descriptions compare vertex sets.
	static FString DescribeVertex(FName InVertexName, EVertexDirection InDirection)
	{
		const TCHAR* Direction = (InDirection == EVertexDirection::Input) ? TEXT("input") : TEXT("output");
		return FString::Printf(TEXT("%s %s"), Direction, *InVertexName.ToString());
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

	static const FMetasoundFrontendVertex* FindNodeVertex(const FMetasoundFrontendNodeInterface& InInterface, FName InVertexName,
		EVertexDirection InDirection)
	{
		const TArray<FMetasoundFrontendVertex>& Vertices = (InDirection == EVertexDirection::Input) ? InInterface.Inputs : InInterface.Outputs;
		return Vertices.FindByPredicate([InVertexName](const FMetasoundFrontendVertex& InNodeVertex)
		{
			return InNodeVertex.Name == InVertexName;
		});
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

	static FMetasoundFrontendClassInput MakeClassInput(FName InName, FName InDataType, EMetasoundFrontendVertexAccessType InAccessType)
	{
		FMetasoundFrontendClassInput Input;
		Input.Name = InName;
		Input.TypeName = InDataType;
		Input.AccessType = InAccessType;
		return Input;
	}

	static FMetasoundFrontendClassOutput MakeClassOutput(FName InName, FName InDataType, EMetasoundFrontendVertexAccessType InAccessType)
	{
		FMetasoundFrontendClassOutput Output;
		Output.Name = InName;
		Output.TypeName = InDataType;
		Output.AccessType = InAccessType;
		return Output;
	}

	// An External class built by hand, so a test-only configuration needs no registered node.
	static FMetasoundFrontendClass MakeExternalClass(FName InName, const FMetasoundFrontendClassInterface& InInterface)
	{
		FMetasoundFrontendClass Class;
		Class.Metadata.SetClassName(FMetasoundFrontendClassName{ "Test", InName, "" });
		Class.Metadata.SetType(EMetasoundFrontendClassType::External);
		Class.SetDefaultInterface(InInterface);
		return Class;
	}

	// Two inputs take float or int32 and must match once both are set, and the output is fixed. The rule lives in the
	// configuration, not in an FClassInterface. The configuration reads the other input's data type from the caller's current
	// interface, not from its own data.
	struct FMatchedInputsTestConfiguration : public FMetaSoundFrontendNodeConfiguration
	{
		FName LeftDataType;
		FName RightDataType;

		static TArray<FName> GetSettableDataTypes()
		{
			return { GetFloatDataTypeName(), GetInt32DataTypeName() };
		}

		static bool IsSettableVertex(FName InVertexName, EVertexDirection InDirection)
		{
			return (InDirection == EVertexDirection::Input) && ((InVertexName == LeftName) || (InVertexName == RightName));
		}

		// Left reads by value and Right by reference, so each change entry has to carry its own vertex's access type.
		static EMetasoundFrontendVertexAccessType GetAccessType(FName InInputName)
		{
			return (InInputName == LeftName) ? EMetasoundFrontendVertexAccessType::Value : EMetasoundFrontendVertexAccessType::Reference;
		}

		static FMetasoundFrontendClassInterface CreateInterface(FName InLeftDataType, FName InRightDataType)
		{
			FMetasoundFrontendClassInterface Interface;
			Interface.Inputs.Add(MakeClassInput(LeftName, InLeftDataType, GetAccessType(LeftName)));
			Interface.Inputs.Add(MakeClassInput(RightName, InRightDataType, GetAccessType(RightName)));
			Interface.Outputs.Add(MakeClassOutput(PolyTestNode::OutputVertexName, GetBoolDataTypeName(),
				EMetasoundFrontendVertexAccessType::Reference));
			return Interface;
		}

		virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override
		{
			return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(CreateInterface(LeftDataType, RightDataType));
		}

		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
			const FMetasoundFrontendNode& InNode, FName InVertexName, EVertexDirection InDirection) const override
		{
			if (!IsSettableVertex(InVertexName, InDirection))
			{
				return FMetaSoundFrontendSettableDataTypes::MakeFixed();
			}
			return FMetaSoundFrontendSettableDataTypes::MakeListed(GetSettableDataTypes(), true);
		}

	protected:
		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual bool ResolveVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
			FName InVertexName, EVertexDirection InDirection, FName InDataType,
			FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const override
		{
			if (!IsSettableVertex(InVertexName, InDirection))
			{
				return false;
			}

			// Unsetting conflicts with nothing.
			if (!InDataType.IsNone())
			{
				if (!GetSettableDataTypes().Contains(InDataType))
				{
					return false;
				}

				const FName OtherName = (InVertexName == LeftName) ? RightName : LeftName;
				const FMetasoundFrontendClassVertex* Other = FindClassVertex(InClass.GetInterfaceForNode(InNode), OtherName, EVertexDirection::Input);
				if (Other && !Other->TypeName.IsNone() && (Other->TypeName != InDataType))
				{
					return false;
				}
			}

			OutResolution.DataType = InDataType;
			OutResolution.Changes.Add({ InVertexName, InDirection, InDataType, GetAccessType(InVertexName),
				EMetaSoundFrontendVertexChangeKind::Retyped });
			return true;
		}

		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual bool ApplyVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
			FName InVertexName, EVertexDirection InDirection, const FMetaSoundFrontendVertexDataTypeResolution& InResolution) override
		{
			FName& StoredDataType = (InVertexName == LeftName) ? LeftDataType : RightDataType;
			StoredDataType = InResolution.DataType;
			return true;
		}
	};

	static FMetasoundFrontendClass MakeMatchedInputsClass()
	{
		return MakeExternalClass("DataTypeApiMatchedInputs", FMatchedInputsTestConfiguration::CreateInterface(NAME_None, NAME_None));
	}

	// Overrides GetSettableVertexDataTypes and the setter, and resolves with the base ResolveVertexDataType, so the change list is
	// the default one. Its class declares no access type for either vertex.
	struct FSupportOnlyTestConfiguration : public FMetaSoundFrontendNodeConfiguration
	{
		FName InputDataType;

		static FMetasoundFrontendClassInterface CreateClassInterfaceWithoutAccessTypes()
		{
			FMetasoundFrontendClassInterface Interface;
			Interface.Inputs.Add(MakeClassInput(PolyTestNode::InputVertexName, GetFloatDataTypeName(), EMetasoundFrontendVertexAccessType::Unset));
			Interface.Outputs.Add(MakeClassOutput(PolyTestNode::OutputVertexName, GetFloatDataTypeName(), EMetasoundFrontendVertexAccessType::Unset));
			return Interface;
		}

		static bool IsSettableVertex(FName InVertexName, EVertexDirection InDirection)
		{
			return (InDirection == EVertexDirection::Input) && (InVertexName == PolyTestNode::InputVertexName);
		}

		virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override
		{
			FMetasoundFrontendClassInterface Interface = InNodeClass.GetDefaultInterface();
			for (FMetasoundFrontendClassInput& Input : Interface.Inputs)
			{
				if (Input.Name == PolyTestNode::InputVertexName)
				{
					Input.TypeName = InputDataType;
				}
			}
			return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(MoveTemp(Interface));
		}

		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
			const FMetasoundFrontendNode& InNode, FName InVertexName, EVertexDirection InDirection) const override
		{
			if (!IsSettableVertex(InVertexName, InDirection))
			{
				return FMetaSoundFrontendSettableDataTypes::MakeFixed();
			}
			return FMetaSoundFrontendSettableDataTypes::MakeListed({ GetFloatDataTypeName(), GetInt32DataTypeName() }, true);
		}

	protected:
		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual bool ApplyVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
			FName InVertexName, EVertexDirection InDirection, const FMetaSoundFrontendVertexDataTypeResolution& InResolution) override
		{
			InputDataType = InResolution.DataType;
			return true;
		}
	};

	static FMetasoundFrontendClass MakeSupportOnlyClass()
	{
		return MakeExternalClass("DataTypeApiSupportOnly", FSupportOnlyTestConfiguration::CreateClassInterfaceWithoutAccessTypes());
	}

	enum class EChangeListReporting : uint8
	{
		Complete,
		OmitsAddedAndRemoved,
		AddsUnchangedVertex
	};

	// A Selector input takes float or int32. An Extra output exists only while Selector is float, so a set adds or removes a
	// vertex. Reporting decides whether CanSetVertexDataType reports the change truthfully. A test can then see the change list
	// check catch each kind of error.
	struct FVertexCountTestConfiguration : public FMetaSoundFrontendNodeConfiguration
	{
		explicit FVertexCountTestConfiguration(EChangeListReporting InReporting)
			: Reporting(InReporting)
		{
		}

		EChangeListReporting Reporting = EChangeListReporting::Complete;
		FName SelectorDataType = GetFloatDataTypeName();

		static FMetasoundFrontendClassInterface CreateInterface(FName InSelectorDataType)
		{
			FMetasoundFrontendClassInterface Interface;
			Interface.Inputs.Add(MakeClassInput(SelectorName, InSelectorDataType, EMetasoundFrontendVertexAccessType::Reference));
			Interface.Outputs.Add(MakeClassOutput(PolyTestNode::OutputVertexName, GetFloatDataTypeName(),
				EMetasoundFrontendVertexAccessType::Reference));
			if (InSelectorDataType == GetFloatDataTypeName())
			{
				Interface.Outputs.Add(MakeClassOutput(ExtraName, GetFloatDataTypeName(), EMetasoundFrontendVertexAccessType::Reference));
			}
			return Interface;
		}

		static bool IsSettableVertex(FName InVertexName, EVertexDirection InDirection)
		{
			return (InDirection == EVertexDirection::Input) && (InVertexName == SelectorName);
		}

		static TArray<FName> GetSettableDataTypes()
		{
			return { GetFloatDataTypeName(), GetInt32DataTypeName() };
		}

		virtual TInstancedStruct<FMetasoundFrontendClassInterface> OverrideDefaultInterface(const FMetasoundFrontendClass& InNodeClass) const override
		{
			return TInstancedStruct<FMetasoundFrontendClassInterface>::Make(CreateInterface(SelectorDataType));
		}

		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
			const FMetasoundFrontendNode& InNode, FName InVertexName, EVertexDirection InDirection) const override
		{
			if (!IsSettableVertex(InVertexName, InDirection))
			{
				return FMetaSoundFrontendSettableDataTypes::MakeFixed();
			}
			return FMetaSoundFrontendSettableDataTypes::MakeListed(GetSettableDataTypes());
		}

	protected:
		// Reports the changes as Reporting says, so the change list may be wrong on purpose.
		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual bool ResolveVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
			FName InVertexName, EVertexDirection InDirection, FName InDataType,
			FMetaSoundFrontendVertexDataTypeResolution& OutResolution) const override
		{
			if (!IsSettableVertex(InVertexName, InDirection) || !GetSettableDataTypes().Contains(InDataType))
			{
				return false;
			}

			OutResolution.DataType = InDataType;
			TArray<FMetaSoundFrontendVertexDataTypeChange>& Changes = OutResolution.Changes;
			auto AddChange = [&Changes](FName InChangedName, EVertexDirection InChangedDirection, FName InChangedDataType,
				EMetaSoundFrontendVertexChangeKind InKind)
			{
				FMetaSoundFrontendVertexDataTypeChange& Change = Changes.AddDefaulted_GetRef();
				Change.VertexName = InChangedName;
				Change.Direction = InChangedDirection;
				Change.DataType = InChangedDataType;
				Change.AccessType = EMetasoundFrontendVertexAccessType::Reference;
				Change.Kind = InKind;
			};

			AddChange(InVertexName, InDirection, InDataType, EMetaSoundFrontendVertexChangeKind::Retyped);

			const bool bHasExtraBefore = (FindClassVertex(InClass.GetInterfaceForNode(InNode), ExtraName, EVertexDirection::Output) != nullptr);
			const bool bHasExtraAfter = (InDataType == GetFloatDataTypeName());
			if ((Reporting != EChangeListReporting::OmitsAddedAndRemoved) && (bHasExtraBefore != bHasExtraAfter))
			{
				AddChange(ExtraName, EVertexDirection::Output, GetFloatDataTypeName(),
					bHasExtraAfter ? EMetaSoundFrontendVertexChangeKind::Added : EMetaSoundFrontendVertexChangeKind::Removed);
			}

			if (Reporting == EChangeListReporting::AddsUnchangedVertex)
			{
				AddChange(PolyTestNode::OutputVertexName, EVertexDirection::Output, GetFloatDataTypeName(),
					EMetaSoundFrontendVertexChangeKind::Retyped);
			}
			return true;
		}

		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual bool ApplyVertexDataType(const FMetasoundFrontendClass& InClass, const FMetasoundFrontendNode& InNode,
			FName InVertexName, EVertexDirection InDirection, const FMetaSoundFrontendVertexDataTypeResolution& InResolution) override
		{
			SelectorDataType = InResolution.DataType;
			return true;
		}
	};

	// A registered class and a configuration the registry created for it.
	struct FRegisteredNode
	{
		FMetasoundFrontendClass Class;
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration;

		bool IsValid() const
		{
			return Configuration.IsValid();
		}

		// The API is called through the base class, as the builder calls it.
		FMetaSoundFrontendNodeConfiguration& GetConfiguration()
		{
			return Configuration.GetMutable();
		}

		FMetasoundFrontendClassInterface CreateClassInterface() const
		{
			return DataTypeApiChecks::CreateClassInterface(Configuration.Get(), Class);
		}
	};

	static FRegisteredNode CreateRegisteredNode(const Frontend::FNodeClassRegistryKey& InKey)
	{
		FRegisteredNode Node;
		Frontend::INodeClassRegistry& Registry = Frontend::INodeClassRegistry::GetChecked();
		if (Registry.FindFrontendClassFromRegistered(InKey, Node.Class))
		{
			Node.Configuration = Registry.CreateFrontendNodeConfiguration(InKey);
		}
		return Node;
	}

	static Frontend::FNodeClassRegistryKey GetPolyTestNodeKey()
	{
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, PolyTestNode::NodeClassName, 1, 0);
	}

	static FRegisteredNode CreatePolyTestNode(EMetaSoundPolyTestType InSelectedDataType)
	{
		FRegisteredNode Node = CreateRegisteredNode(GetPolyTestNodeKey());
		if (FMetaSoundPolyTestNodeConfiguration* Configuration = Node.Configuration.GetMutablePtr<FMetaSoundPolyTestNodeConfiguration>())
		{
			Configuration->SelectedType = InSelectedDataType;
		}
		return Node;
	}

	static FMetaSoundPolyTestNodeConfiguration& GetPolyConfiguration(FRegisteredNode& InNode)
	{
		return InNode.Configuration.GetMutable<FMetaSoundPolyTestNodeConfiguration>();
	}

	using FImplementerSetVisitor = TFunctionRef<void(const FString& InName, FMetaSoundFrontendNodeConfiguration& InConfiguration,
		const FMetasoundFrontendClass& InClass, FName InVertexName, EVertexDirection InDirection, FName InDataType,
		const FMetasoundFrontendClassInterface& InExpectedAfter)>;

	// Visits one set per implementer reachable from this module, each on a fresh configuration. Each set changes the requested
	// vertex's data type, as the change list check requires. InExpectedAfter is the interface of a second configuration put in
	// the set's target state directly. Needs the polymorphic test node and the fixture nodes registered.
	// Returns a description of every implementer it could not create.
	static TArray<FString> ForEachImplementerSet(FImplementerSetVisitor InVisit)
	{
		using namespace NodeConfigDataTypeApiFixtures;
		using FConfigurationStruct = TInstancedStruct<FMetaSoundFrontendNodeConfiguration>;

		TArray<FString> SetupFailures;
		auto VisitRegistered = [&InVisit, &SetupFailures](const FString& InName, const Frontend::FNodeClassRegistryKey& InKey,
			TFunctionRef<bool(FConfigurationStruct&)> InPrepare, FName InVertexName, EVertexDirection InDirection, FName InDataType,
			TFunctionRef<bool(FConfigurationStruct&)> InPrepareExpected)
		{
			FRegisteredNode Node = CreateRegisteredNode(InKey);
			FRegisteredNode ExpectedNode = CreateRegisteredNode(InKey);
			if (!Node.IsValid() || !InPrepare(Node.Configuration) || !ExpectedNode.IsValid() || !InPrepareExpected(ExpectedNode.Configuration))
			{
				SetupFailures.Add(FString::Printf(TEXT("%s: the registry creates no configuration of the expected struct"), *InName));
				return;
			}
			InVisit(InName, Node.GetConfiguration(), Node.Class, InVertexName, InDirection, InDataType, ExpectedNode.CreateClassInterface());
		};

		auto SelectVariantDataType = [](FName InDataType)
		{
			return [InDataType](FConfigurationStruct& InConfiguration) -> bool
			{
				FMetaSoundDynamicInterfaceNodeConfiguration* Dynamic = InConfiguration.GetMutablePtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
				if (Dynamic)
				{
					Dynamic->VariantSelections.Reset();
					if (!InDataType.IsNone())
					{
						Dynamic->VariantSelections.Add("Type", InDataType);
					}
				}
				return Dynamic != nullptr;
			};
		};

		auto SetEnumDataType = [](FName InEnumDataType)
		{
			return [InEnumDataType](FConfigurationStruct& InConfiguration) -> bool
			{
				FMetasoundEnumConversion* Enum = InConfiguration.GetMutablePtr<FMetasoundEnumConversion>();
				if (Enum)
				{
					Enum->EnumType = InEnumDataType;
				}
				return Enum != nullptr;
			};
		};

		auto SelectPolyDataType = [](EMetaSoundPolyTestType InSelectedDataType)
		{
			return [InSelectedDataType](FConfigurationStruct& InConfiguration) -> bool
			{
				FMetaSoundPolyTestNodeConfiguration* Poly = InConfiguration.GetMutablePtr<FMetaSoundPolyTestNodeConfiguration>();
				if (Poly)
				{
					Poly->SelectedType = InSelectedDataType;
				}
				return Poly != nullptr;
			};
		};

		auto SetAnyDataType = [](FName InDataType)
		{
			return [InDataType](FConfigurationStruct& InConfiguration) -> bool
			{
				FMetaSoundAnyVertexTestNodeConfiguration* Any = InConfiguration.GetMutablePtr<FMetaSoundAnyVertexTestNodeConfiguration>();
				if (Any)
				{
					Any->DataType = InDataType;
				}
				return Any != nullptr;
			};
		};

		const FName FloatDataType = GetFloatDataTypeName();
		const FName TimeDataType = GetMetasoundDataTypeName<FTime>();
		constexpr EVertexDirection Input = EVertexDirection::Input;
		constexpr EVertexDirection Output = EVertexDirection::Output;
		const FName FixtureInput = GetInputName();
		const FName FixtureOutput = GetOutputName();
		const FName PolyInput = PolyTestNode::InputVertexName;
		const FName PolyOutput = PolyTestNode::OutputVertexName;
		const FName EnumOutput = EnumConversion::GetOutputVertexName();

		VisitRegistered(TEXT("Dynamic configuration, float to FTime"), GetRegistryKey(ETestNode::FloatTimeVariant),
			SelectVariantDataType(FloatDataType), FixtureOutput, Output, TimeDataType, SelectVariantDataType(TimeDataType));
		VisitRegistered(TEXT("Dynamic configuration, float to unset"), GetRegistryKey(ETestNode::FloatTimeVariant),
			SelectVariantDataType(FloatDataType), FixtureInput, Input, NAME_None, SelectVariantDataType(NAME_None));
		VisitRegistered(TEXT("Dynamic configuration, concrete enum to the enum base"), GetRegistryKey(ETestNode::EnumBaseVariant),
			SelectVariantDataType(GetTestEnumDataTypeName()), FixtureOutput, Output, GetEnumBaseDataTypeName(),
			SelectVariantDataType(GetEnumBaseDataTypeName()));
		VisitRegistered(TEXT("Unset variant configuration, unset to int32"), GetRegistryKey(ETestNode::UnsetVariant),
			SelectVariantDataType(NAME_None), FixtureInput, Input, GetInt32DataTypeName(), SelectVariantDataType(GetInt32DataTypeName()));
		VisitRegistered(TEXT("Enum conversion, unconfigured to a concrete enum"), EnumConversion::GetIntToEnumNodeClassKey(),
			SetEnumDataType(NAME_None), EnumOutput, Output, GetTestEnumDataTypeName(), SetEnumDataType(GetTestEnumDataTypeName()));
		VisitRegistered(TEXT("Polymorphic test configuration, through the input"), GetPolyTestNodeKey(),
			SelectPolyDataType(EMetaSoundPolyTestType::Base), PolyInput, Input, GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA),
			SelectPolyDataType(EMetaSoundPolyTestType::DerivedA));
		VisitRegistered(TEXT("Polymorphic test configuration, through the output"), GetPolyTestNodeKey(),
			SelectPolyDataType(EMetaSoundPolyTestType::DerivedA), PolyOutput, Output, GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedB),
			SelectPolyDataType(EMetaSoundPolyTestType::DerivedB));
		VisitRegistered(TEXT("Any vertex configuration, unset to float"), GetRegistryKey(ETestNode::AnyVertex), SetAnyDataType(NAME_None),
			FixtureInput, Input, FloatDataType, SetAnyDataType(FloatDataType));
		VisitRegistered(TEXT("Any vertex configuration, float to unset"), GetRegistryKey(ETestNode::AnyVertex), SetAnyDataType(FloatDataType),
			FixtureOutput, Output, NAME_None, SetAnyDataType(NAME_None));

		{
			const FMetasoundFrontendClass Class = MakeMatchedInputsClass();
			FMatchedInputsTestConfiguration Configuration;
			Configuration.RightDataType = FloatDataType;
			FMatchedInputsTestConfiguration Expected = Configuration;
			Expected.LeftDataType = FloatDataType;
			InVisit(TEXT("Matched inputs configuration, unset to the other input's data type"), Configuration, Class, LeftName, Input,
				FloatDataType, DataTypeApiChecks::CreateClassInterface(Expected, Class));
		}

		{
			const FMetasoundFrontendClass Class = MakeSupportOnlyClass();
			FSupportOnlyTestConfiguration Configuration;
			Configuration.InputDataType = FloatDataType;
			FSupportOnlyTestConfiguration Expected;
			Expected.InputDataType = GetInt32DataTypeName();
			InVisit(TEXT("Support only configuration, float to int32"), Configuration, Class, PolyInput, Input, GetInt32DataTypeName(),
				DataTypeApiChecks::CreateClassInterface(Expected, Class));
		}

		return SetupFailures;
	}
}

TEST_CLASS(MetasoundNodeConfigDataTypeApiFixturesTests, "Audio.Metasound.NodeConfig.DataTypeApi.Fixtures")
{
	bool bPolyTestNodeRegistered = false;
	TUniquePtr<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes> TestNodes;

	BEFORE_EACH()
	{
		bPolyTestNodeRegistered = Metasound::Test::PolyTestNode::RegisterTestNode();
		TestNodes = MakeUnique<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes>();
	}

	AFTER_EACH()
	{
		TestNodes.Reset();
		Metasound::Test::PolyTestNode::UnregisterTestNode();
	}

	TEST_METHOD(PolyConfigurationListsTheHierarchyForBothVertices)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		ASSERT_THAT(IsTrue(bPolyTestNodeRegistered, TEXT("PolyTestNode registered in BEFORE_EACH")));
		FRegisteredNode Node = CreatePolyTestNode(EMetaSoundPolyTestType::DerivedA);
		ASSERT_THAT(IsTrue(Node.IsValid(), TEXT("The registry creates the polymorphic test configuration")));
		const FMetasoundFrontendClassInterface NodeInterface = Node.CreateClassInterface();

		const FMetasoundFrontendNode PresentingNode = DataTypeApiChecks::MakeNodePresenting(Node.Class, NodeInterface);
		const FMetasoundFrontendNode ClassLevelNode(Node.Class, Node.Configuration);
		const FMetasoundFrontendNode* const CurrentNodes[] = { &ClassLevelNode, &PresentingNode };
		for (const FMetasoundFrontendNode* CurrentNode : CurrentNodes)
		{
			const TCHAR* Level = (CurrentNode == &PresentingNode) ? TEXT("node level") : TEXT("class level");
			for (const EVertexDirection Direction : { EVertexDirection::Input, EVertexDirection::Output })
			{
				const FName VertexName = (Direction == EVertexDirection::Input) ? GetPolyInputName() : GetPolyOutputName();
				const FString Description = FString::Printf(TEXT("%s (%s)"), *DescribeVertex(VertexName, Direction), Level);

				const FMetaSoundFrontendSettableDataTypes Support =
					Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, *CurrentNode, VertexName, Direction);
				ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Listed, Support.Kind, Description));
				ASSERT_THAT(AreEqual(GetPolyDataTypeNames(), Support.ListedDataTypes, Description));
			}

			struct FFixedVertex
			{
				FName VertexName;
				EVertexDirection Direction = EVertexDirection::Input;
			};
			const FFixedVertex FixedVertices[] =
			{
				{ GetPolyInputName(), EVertexDirection::Output },
				{ GetPolyOutputName(), EVertexDirection::Input },
				{ "Missing", EVertexDirection::Input }
			};
			for (const FFixedVertex& Fixed : FixedVertices)
			{
				const FString Description = FString::Printf(TEXT("%s (%s)"), *DescribeVertex(Fixed.VertexName, Fixed.Direction), Level);
				const FMetaSoundFrontendSettableDataTypes Support =
					Node.GetConfiguration().GetSettableVertexDataTypes(Node.Class, *CurrentNode, Fixed.VertexName, Fixed.Direction);
				ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed, Support.Kind, Description));
				ASSERT_THAT(IsTrue(Support.ListedDataTypes.IsEmpty(), Description));
			}
		}
	}

	// Both vertices carry the selection, so a set through either one retypes both.
	TEST_METHOD(PolyConfigurationSetsBothVerticesFromEitherDirection)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		ASSERT_THAT(IsTrue(bPolyTestNodeRegistered, TEXT("PolyTestNode registered in BEFORE_EACH")));
		const TArray<FString> BothVertices =
		{
			DescribeVertex(GetPolyInputName(), EVertexDirection::Input),
			DescribeVertex(GetPolyOutputName(), EVertexDirection::Output)
		};

		struct FSetCase
		{
			FName VertexName;
			EVertexDirection Direction = EVertexDirection::Input;
			FName DataType;
			EMetaSoundPolyTestType Expected = EMetaSoundPolyTestType::Base;
		};
		const FSetCase SetCases[] =
		{
			{ GetPolyInputName(), EVertexDirection::Input, GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA), EMetaSoundPolyTestType::DerivedA },
			{ GetPolyOutputName(), EVertexDirection::Output, GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedB),
				EMetaSoundPolyTestType::DerivedB },
			{ GetPolyOutputName(), EVertexDirection::Output, GetPolyDataTypeName(EMetaSoundPolyTestType::Base), EMetaSoundPolyTestType::Base }
		};
		for (const FSetCase& Case : SetCases)
		{
			const FString Description = FString::Printf(TEXT("%s set to %s"), *DescribeVertex(Case.VertexName, Case.Direction),
				*Case.DataType.ToString());
			FRegisteredNode Node = CreatePolyTestNode(EMetaSoundPolyTestType::DerivedA);
			ASSERT_THAT(IsTrue(Node.IsValid()));
			const FMetasoundFrontendClassInterface Before = Node.CreateClassInterface();
			const FMetasoundFrontendNode BeforeNode = DataTypeApiChecks::MakeNodePresenting(Node.Class, Before);
			const FName ExpectedDataType = GetPolyDataTypeName(Case.Expected);

			// Seeded so the test sees the call replace the list rather than append to it.
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsTrue(Node.GetConfiguration().CanSetVertexDataType(Node.Class, BeforeNode,
				Case.VertexName, Case.Direction, Case.DataType, &Changes), Description));
			ASSERT_THAT(IsTrue(HaveSameVertices(BothVertices, GetChangedVertices(Changes)),
				FString::Printf(TEXT("%s reports both vertices"), *Description)));
			ASSERT_THAT(AreEqual(EMetaSoundPolyTestType::DerivedA, GetPolyConfiguration(Node).SelectedType,
				TEXT("CanSetVertexDataType selects nothing")));

			const TInstancedStruct<FMetasoundFrontendClassInterface> After =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, BeforeNode, Case.VertexName, Case.Direction, Case.DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsTrue(After.IsValid(), Description));
			ASSERT_THAT(AreEqual(Case.Expected, GetPolyConfiguration(Node).SelectedType,
				FString::Printf(TEXT("%s writes SelectedType"), *Description)));

			for (const FMetaSoundFrontendVertexDataTypeChange& Change : Changes)
			{
				const FString ChangedVertex = DescribeVertex(Change.VertexName, Change.Direction);
				const FMetasoundFrontendClassVertex* ClassVertex = FindClassVertex(After.Get(), Change.VertexName, Change.Direction);
				ASSERT_THAT(IsNotNull(ClassVertex, ChangedVertex));
				ASSERT_THAT(AreEqual(ExpectedDataType, Change.DataType, ChangedVertex));
				ASSERT_THAT(AreEqual(ExpectedDataType, ClassVertex->TypeName, ChangedVertex));
				ASSERT_THAT(AreEqual(ClassVertex->AccessType, Change.AccessType, ChangedVertex));
				ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Change.Kind, ChangedVertex));
			}
		}
	}

	TEST_METHOD(PolyConfigurationRefusesDataTypesOutsideTheHierarchy)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		ASSERT_THAT(IsTrue(bPolyTestNodeRegistered, TEXT("PolyTestNode registered in BEFORE_EACH")));
		FRegisteredNode Node = CreatePolyTestNode(EMetaSoundPolyTestType::DerivedA);
		ASSERT_THAT(IsTrue(Node.IsValid()));
		const FMetasoundFrontendClassInterface NodeInterface = Node.CreateClassInterface();
		const FMetasoundFrontendNode PresentingNode = DataTypeApiChecks::MakeNodePresenting(Node.Class, NodeInterface);

		struct FRefusedCase
		{
			const TCHAR* Description = TEXT("");
			FName VertexName;
			EVertexDirection Direction = EVertexDirection::Input;
			FName DataType;
		};
		const FRefusedCase RefusedCases[] =
		{
			{ TEXT("A registered data type outside the hierarchy"), GetPolyInputName(), EVertexDirection::Input, GetFloatDataTypeName() },
			{ TEXT("An unregistered data type"), GetPolyOutputName(), EVertexDirection::Output, GetUnregisteredDataTypeName() },
			{ TEXT("The input name in the output direction"), GetPolyInputName(), EVertexDirection::Output,
				GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedB) },
			{ TEXT("Unsetting a vertex the node does not have"), "Missing", EVertexDirection::Input, NAME_None },
			{ TEXT("Unsetting the input"), GetPolyInputName(), EVertexDirection::Input, NAME_None }
		};
		for (const FRefusedCase& Case : RefusedCases)
		{
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsFalse(Node.GetConfiguration().CanSetVertexDataType(Node.Class, PresentingNode,
				Case.VertexName, Case.Direction, Case.DataType, &Changes), Case.Description));
			ASSERT_THAT(IsTrue(Changes.IsEmpty(), FString::Printf(TEXT("%s reports no changes"), Case.Description)));

			const TInstancedStruct<FMetasoundFrontendClassInterface> Result =
				Node.GetConfiguration().TrySetVertexDataType(Node.Class, PresentingNode, Case.VertexName, Case.Direction, Case.DataType)
					? Node.GetConfiguration().OverrideDefaultInterface(Node.Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsFalse(Result.IsValid(), FString::Printf(TEXT("%s returns no interface"), Case.Description)));
			ASSERT_THAT(AreEqual(EMetaSoundPolyTestType::DerivedA, GetPolyConfiguration(Node).SelectedType,
				FString::Printf(TEXT("%s leaves SelectedType unchanged"), Case.Description)));
		}
	}

	// The setter accepts exactly the hierarchy's data types through either vertex and selects the accepted data type. A refused data type leaves
	// the selection unchanged.
	TEST_METHOD(PolyConfigurationTrySetAcceptsExactlyTheHierarchyFromEitherDirection)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		ASSERT_THAT(IsTrue(bPolyTestNodeRegistered, TEXT("PolyTestNode registered in BEFORE_EACH")));
		TArray<FName> DataTypes = GetPolyDataTypeNames();
		DataTypes.Append({ GetFloatDataTypeName(), GetUnregisteredDataTypeName() });

		for (const EVertexDirection Direction : { EVertexDirection::Input, EVertexDirection::Output })
		{
			const bool bIsInput = (Direction == EVertexDirection::Input);
			const FName VertexName = bIsInput ? GetPolyInputName() : GetPolyOutputName();
			for (const FName DataType : DataTypes)
			{
				const FString Description = FString::Printf(TEXT("%s set to %s"), *DescribeVertex(VertexName, Direction), *DataType.ToString());
				FRegisteredNode Node = CreatePolyTestNode(EMetaSoundPolyTestType::DerivedA);
				ASSERT_THAT(IsTrue(Node.IsValid()));
				const FMetasoundFrontendClassInterface NodeInterface = Node.CreateClassInterface();
				const FMetasoundFrontendNode PresentingNode = DataTypeApiChecks::MakeNodePresenting(Node.Class, NodeInterface);

				const bool bAccepted =
					Node.GetConfiguration().TrySetVertexDataType(Node.Class, PresentingNode, VertexName, Direction, DataType);
				ASSERT_THAT(IsTrue(bAccepted == GetPolyDataTypeNames().Contains(DataType), Description));
				const FName ExpectedDataType = bAccepted ? DataType : GetPolyDataTypeName(EMetaSoundPolyTestType::DerivedA);
				ASSERT_THAT(AreEqual(ExpectedDataType, GetPolyDataTypeName(GetPolyConfiguration(Node).SelectedType), Description));
			}
		}
	}

	// The configuration refuses a data type for one input only while the other input holds a different data type. It reads the other
	// data type from the interface the caller passes.
	TEST_METHOD(MatchedInputsConfigurationRefusesOnlyWhileTheOtherInputConflicts)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		const FMetasoundFrontendClass Class = MakeMatchedInputsClass();
		FMatchedInputsTestConfiguration Configuration;
		constexpr EVertexDirection Input = EVertexDirection::Input;
		const FName FloatDataType = GetFloatDataTypeName();
		const FName Int32DataType = GetInt32DataTypeName();

		// Both unset: either data type is accepted.
		{
			const FMetasoundFrontendClassInterface Unset = DataTypeApiChecks::CreateClassInterface(Configuration, Class);
			const FMetasoundFrontendNode UnsetNode = DataTypeApiChecks::MakeNodePresenting(Class, Unset);
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, UnsetNode, LeftName, Input, FloatDataType),
				TEXT("Left takes float while Right is unset")));
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, UnsetNode, LeftName, Input, Int32DataType),
				TEXT("Left takes int32 while Right is unset")));
		}

		// Right set to float: int32 conflicts on Left, float does not, and neither does unsetting.
		ASSERT_THAT(IsTrue(Configuration.TrySetVertexDataType(Class,
			DataTypeApiChecks::MakeNodePresenting(Class, DataTypeApiChecks::CreateClassInterface(Configuration, Class)),
			RightName, Input, FloatDataType)));
		{
			const FMetasoundFrontendClassInterface Conflicting = DataTypeApiChecks::CreateClassInterface(Configuration, Class);
			const FMetasoundFrontendNode ConflictingNode = DataTypeApiChecks::MakeNodePresenting(Class, Conflicting);
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			Changes.AddDefaulted();
			ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, ConflictingNode, LeftName, Input, Int32DataType, &Changes),
				TEXT("Left refuses int32 while Right holds float")));
			ASSERT_THAT(IsTrue(Changes.IsEmpty(), TEXT("A refused data type reports no changes")));

			const TInstancedStruct<FMetasoundFrontendClassInterface> Refused =
				Configuration.TrySetVertexDataType(Class, ConflictingNode, LeftName, Input, Int32DataType)
					? Configuration.OverrideDefaultInterface(Class) : TInstancedStruct<FMetasoundFrontendClassInterface>();
			ASSERT_THAT(IsFalse(Refused.IsValid(), TEXT("A refused set returns no interface")));
			ASSERT_THAT(IsTrue(Configuration.LeftDataType.IsNone(), TEXT("A refused set leaves Left unset")));

			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, ConflictingNode, LeftName, Input, FloatDataType, &Changes),
				TEXT("Left takes the data type Right holds")));
			ASSERT_THAT(AreEqual(1, Changes.Num(), TEXT("Only Left changes")));
			ASSERT_THAT(AreEqual(LeftName, Changes[0].VertexName, TEXT("The change names Left")));
			ASSERT_THAT(AreEqual(Input, Changes[0].Direction, TEXT("The change names an input")));
			ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Value, Changes[0].AccessType, TEXT("Left carries its own access type")));
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, ConflictingNode, LeftName, Input, NAME_None),
				TEXT("Unsetting Left conflicts with nothing")));
		}

		// Right unset again: the refusal lifts.
		ASSERT_THAT(IsTrue(Configuration.TrySetVertexDataType(Class,
			DataTypeApiChecks::MakeNodePresenting(Class, DataTypeApiChecks::CreateClassInterface(Configuration, Class)),
			RightName, Input, NAME_None)));
		{
			const FMetasoundFrontendClassInterface Unset = DataTypeApiChecks::CreateClassInterface(Configuration, Class);
			const FMetasoundFrontendNode UnsetNode = DataTypeApiChecks::MakeNodePresenting(Class, Unset);
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, UnsetNode, LeftName, Input, Int32DataType),
				TEXT("Left takes int32 once Right is unset")));
		}

		// The rule is symmetric.
		Configuration.LeftDataType = Int32DataType;
		{
			const FMetasoundFrontendClassInterface LeftSet = DataTypeApiChecks::CreateClassInterface(Configuration, Class);
			const FMetasoundFrontendNode LeftSetNode = DataTypeApiChecks::MakeNodePresenting(Class, LeftSet);
			ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, LeftSetNode, RightName, Input, FloatDataType),
				TEXT("Right refuses float while Left holds int32")));
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, LeftSetNode, RightName, Input, Int32DataType),
				TEXT("Right takes the data type Left holds")));
		}
	}

	// One configuration, asked about two current interfaces, answers for the interface it is given.
	TEST_METHOD(MatchedInputsConfigurationReadsTheCurrentInterface)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		const FMetasoundFrontendClass Class = MakeMatchedInputsClass();
		const FMatchedInputsTestConfiguration Configuration{};
		constexpr EVertexDirection Input = EVertexDirection::Input;

		const FMetasoundFrontendClassInterface RightUnset = FMatchedInputsTestConfiguration::CreateInterface(NAME_None, NAME_None);
		const FMetasoundFrontendNode RightUnsetNode = DataTypeApiChecks::MakeNodePresenting(Class, RightUnset);
		const FMetasoundFrontendClassInterface RightFloat = FMatchedInputsTestConfiguration::CreateInterface(NAME_None, GetFloatDataTypeName());
		const FMetasoundFrontendNode RightFloatNode = DataTypeApiChecks::MakeNodePresenting(Class, RightFloat);
		ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, RightUnsetNode, LeftName, Input, GetInt32DataTypeName()),
			TEXT("Left takes int32 on a node whose Right is unset")));
		ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, RightFloatNode, LeftName, Input, GetInt32DataTypeName()),
			TEXT("Left refuses int32 on a node whose Right holds float")));
	}

	// A configuration answering only GetSettableVertexDataTypes gets the base CanSetVertexDataType. The base reads the access type
	// the class declares, or Reference if the class declares none.
	TEST_METHOD(SupportOnlyConfigurationReportsReferenceForAnUndeclaredAccessType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		const FMetasoundFrontendClass Class = MakeSupportOnlyClass();
		FSupportOnlyTestConfiguration Configuration;
		Configuration.InputDataType = GetFloatDataTypeName();
		const FMetasoundFrontendClassInterface NodeInterface = DataTypeApiChecks::CreateClassInterface(Configuration, Class);
		const FMetasoundFrontendNode PresentingNode = DataTypeApiChecks::MakeNodePresenting(Class, NodeInterface);
		const FName InputName = GetPolyInputName();
		constexpr EVertexDirection Input = EVertexDirection::Input;

		const FMetasoundFrontendClassVertex* Declared = FindClassVertex(Class.GetDefaultInterface(), InputName, Input);
		ASSERT_THAT(IsNotNull(Declared));
		ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Unset, Declared->AccessType, TEXT("The class declares no access type")));

		for (const FName DataType : { GetInt32DataTypeName(), FName() })
		{
			TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
			ASSERT_THAT(IsTrue(Configuration.CanSetVertexDataType(Class, PresentingNode, InputName, Input,
				DataType, &Changes), DataType.ToString()));
			ASSERT_THAT(AreEqual(1, Changes.Num(), DataType.ToString()));
			ASSERT_THAT(AreEqual(InputName, Changes[0].VertexName, TEXT("The change names the requested vertex")));
			ASSERT_THAT(AreEqual(Input, Changes[0].Direction, TEXT("The change names the requested direction")));
			ASSERT_THAT(AreEqual(DataType, Changes[0].DataType));
			ASSERT_THAT(AreEqual(EMetasoundFrontendVertexAccessType::Reference, Changes[0].AccessType, TEXT("The change falls back to Reference")));
			ASSERT_THAT(AreEqual(EMetaSoundFrontendVertexChangeKind::Retyped, Changes[0].Kind));
		}

		ASSERT_THAT(IsFalse(Configuration.CanSetVertexDataType(Class, PresentingNode, GetPolyOutputName(), EVertexDirection::Output,
			GetInt32DataTypeName()), TEXT("A Fixed vertex is refused")));
	}

	// Each fixture node must come from the registry with its configuration. It must answer the data type API from a node the document
	// builder adds.
	TEST_METHOD(FixtureNodesCanBeCreatedAndQueried)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));
		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(BuilderName, Result);
		ASSERT_THAT(IsNotNull(PatchBuilder, TEXT("CreatePatchBuilder returns a builder")));
		ASSERT_THAT(IsTrue(Result == EMetaSoundBuilderResult::Succeeded, TEXT("CreatePatchBuilder succeeded")));

		// The builder registry holds a transient builder, and its document, until it finishes building.
		const FMetasoundFrontendClassName BuilderClassName =
			PatchBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
		ON_SCOPE_EXIT
		{
			Frontend::IDocumentBuilderRegistry::GetChecked().FinishBuilding(BuilderClassName);
		};
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder->GetBuilder();

		const FName InputName = GetInputName();
		const FName OutputName = GetOutputName();
		for (const ETestNode TestNode : GetTestNodes())
		{
			const FString NodeName = GetClassName(TestNode).ToString();
			FRegisteredNode Registered = CreateRegisteredNode(GetRegistryKey(TestNode));
			ASSERT_THAT(IsTrue(Registered.IsValid(), FString::Printf(TEXT("The registry holds %s and creates its configuration"), *NodeName)));

			const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(GetClassName(TestNode), 1);
			ASSERT_THAT(IsNotNull(Node, FString::Printf(TEXT("The document builder adds %s"), *NodeName)));
			ASSERT_THAT(IsTrue(Node->Configuration.IsValid(), FString::Printf(TEXT("%s carries a configuration"), *NodeName)));
			ASSERT_THAT(IsNotNull(FindNodeVertex(Node->Interface, InputName, EVertexDirection::Input),
				FString::Printf(TEXT("%s has the input"), *NodeName)));
			ASSERT_THAT(IsNotNull(FindNodeVertex(Node->Interface, OutputName, EVertexDirection::Output),
				FString::Printf(TEXT("%s has the output"), *NodeName)));

			const FMetasoundFrontendClass* NodeClass = Builder.FindDependency(Node->ClassID);
			ASSERT_THAT(IsNotNull(NodeClass, FString::Printf(TEXT("The document holds the class of %s"), *NodeName)));

			const bool bIsAny = (TestNode == ETestNode::AnyVertex);
			const EMetaSoundFrontendSettableDataTypeKind ExpectedSupport =
				bIsAny ? EMetaSoundFrontendSettableDataTypeKind::Any : EMetaSoundFrontendSettableDataTypeKind::Listed;
			for (const EVertexDirection Direction : { EVertexDirection::Input, EVertexDirection::Output })
			{
				const FName VertexName = (Direction == EVertexDirection::Input) ? InputName : OutputName;
				const FString Description = FString::Printf(TEXT("%s %s"), *NodeName, *DescribeVertex(VertexName, Direction));
				const FMetaSoundFrontendSettableDataTypes NodeLevelSupport =
					Node->Configuration.Get().GetSettableVertexDataTypes(Registered.Class, *Node, VertexName, Direction);
				ASSERT_THAT(AreEqual(ExpectedSupport, NodeLevelSupport.Kind, Description));
				ASSERT_THAT(AreEqual(GetVariantDataTypes(TestNode), NodeLevelSupport.ListedDataTypes, Description));

				const FMetasoundFrontendNode ClassLevelNode(Registered.Class, Registered.Configuration);
				const FMetaSoundFrontendSettableDataTypes ClassLevelSupport =
					Registered.Configuration.Get().GetSettableVertexDataTypes(Registered.Class, ClassLevelNode, VertexName, Direction);
				ASSERT_THAT(AreEqual(ExpectedSupport, ClassLevelSupport.Kind, Description));
				ASSERT_THAT(AreEqual(GetVariantDataTypes(TestNode), ClassLevelSupport.ListedDataTypes, Description));
			}

			if (TestNode == ETestNode::UnsetVariant)
			{
				const FMetaSoundDynamicInterfaceNodeConfiguration* Dynamic =
					Node->Configuration.GetPtr<FMetaSoundDynamicInterfaceNodeConfiguration>();
				ASSERT_THAT(IsNotNull(Dynamic, TEXT("The unset variant node carries a dynamic interface configuration")));
				ASSERT_THAT(IsTrue(Dynamic->VariantSelections.IsEmpty(), TEXT("The unset variant node starts with no selection")));
				ASSERT_THAT(IsTrue(FindNodeVertex(Node->Interface, InputName, EVertexDirection::Input)->TypeName.IsNone(),
					TEXT("The variant input starts unset")));
				ASSERT_THAT(IsTrue(FindNodeVertex(Node->Interface, OutputName, EVertexDirection::Output)->TypeName.IsNone(),
					TEXT("The variant output starts unset")));

				const FMetasoundFrontendVertex* TriggerVertex = FindNodeVertex(Node->Interface, GetTriggerName(), EVertexDirection::Input);
				ASSERT_THAT(IsNotNull(TriggerVertex, TEXT("The unset variant node has the trigger input")));
				ASSERT_THAT(AreEqual(GetTriggerDataTypeName(), TriggerVertex->TypeName));
				ASSERT_THAT(AreEqual(EMetaSoundFrontendSettableDataTypeKind::Fixed,
					Node->Configuration.Get().GetSettableVertexDataTypes(Registered.Class, *Node,
						GetTriggerName(), EVertexDirection::Input).Kind,
					TEXT("The trigger input is Fixed")));
			}
			else if (TestNode == ETestNode::EnumBaseVariant)
			{
				ASSERT_THAT(IsTrue(IsCastable(GetTestEnumDataTypeName(), GetEnumBaseDataTypeName()), TEXT("The test enum casts to the enum base")));
			}
			else if (bIsAny)
			{
				ASSERT_THAT(IsTrue(FindNodeVertex(Node->Interface, InputName, EVertexDirection::Input)->TypeName.IsNone(),
					TEXT("The Any input starts unset")));
				ASSERT_THAT(IsTrue(FindNodeVertex(Node->Interface, OutputName, EVertexDirection::Output)->TypeName.IsNone(),
					TEXT("The Any output starts unset")));
			}
		}
	}

	// The automated node sweep lists every node class registered when it runs. The fixtures register only for the lifetime of a
	// scope. No test outlives the scope, so the sweep never sees them.
	TEST_METHOD(FixtureNodesAreRegisteredOnlyWhileInScope)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixtures;

		Frontend::INodeClassRegistry& Registry = Frontend::INodeClassRegistry::GetChecked();
		auto CountRegistered = [&Registry]()
		{
			int32 NumRegistered = 0;
			for (const ETestNode TestNode : GetTestNodes())
			{
				NumRegistered += Registry.IsNodeRegistered(GetRegistryKey(TestNode)) ? 1 : 0;
			}
			return NumRegistered;
		};

		const int32 NumTestNodes = GetTestNodes().Num();
		ASSERT_THAT(AreEqual(NumTestNodes, CountRegistered(), TEXT("Every fixture node is registered inside the scope")));
		TestNodes.Reset();
		ASSERT_THAT(AreEqual(0, CountRegistered(), TEXT("No fixture node stays registered once the scope ends")));

		{
			const FScopedTestNodes Scope;
			ASSERT_THAT(IsTrue(Scope.IsRegistered()));
			ASSERT_THAT(AreEqual(NumTestNodes, CountRegistered()));
		}
		ASSERT_THAT(AreEqual(0, CountRegistered()));
	}

	TEST_METHOD(ChangeListMatchesTheInterfaceDiffForEveryImplementer)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		ASSERT_THAT(IsTrue(bPolyTestNodeRegistered, TEXT("PolyTestNode registered in BEFORE_EACH")));
		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));

		TArray<FString> Mismatches;
		int32 NumVisited = 0;
		const TArray<FString> SetupFailures = ForEachImplementerSet([&Mismatches, &NumVisited](const FString& InName,
			FMetaSoundFrontendNodeConfiguration& InConfiguration, const FMetasoundFrontendClass& InClass, FName InVertexName,
			EVertexDirection InDirection, FName InDataType, const FMetasoundFrontendClassInterface& /*InExpectedAfter*/)
		{
			++NumVisited;
			const FMetasoundFrontendClassInterface Before = DataTypeApiChecks::CreateClassInterface(InConfiguration, InClass);
			const DataTypeApiChecks::FSetResult Set =
				DataTypeApiChecks::SetVertexDataType(InConfiguration, InClass, Before, InVertexName, InDirection, InDataType);
			for (const FString& Mismatch : DataTypeApiChecks::FindChangeListMismatches(Before, InVertexName, InDirection, Set))
			{
				Mismatches.Add(FString::Printf(TEXT("%s: %s"), *InName, *Mismatch));
			}
		});

		ASSERT_THAT(IsTrue(SetupFailures.IsEmpty(), DataTypeApiChecks::DescribeMismatches(SetupFailures)));
		ASSERT_THAT(IsTrue(NumVisited > 0, TEXT("Every implementer was visited")));
		ASSERT_THAT(IsTrue(Mismatches.IsEmpty(), DataTypeApiChecks::DescribeMismatches(Mismatches)));
	}

	TEST_METHOD(ReturnedInterfaceIsTheDerivedInterfaceForEveryExternalImplementer)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		ASSERT_THAT(IsTrue(bPolyTestNodeRegistered, TEXT("PolyTestNode registered in BEFORE_EACH")));
		ASSERT_THAT(IsTrue(TestNodes.IsValid() && TestNodes->IsRegistered(), TEXT("Fixture nodes registered in BEFORE_EACH")));

		TArray<FString> Mismatches;
		int32 NumVisited = 0;
		const TArray<FString> SetupFailures = ForEachImplementerSet([&Mismatches, &NumVisited](const FString& InName,
			FMetaSoundFrontendNodeConfiguration& InConfiguration, const FMetasoundFrontendClass& InClass, FName InVertexName,
			EVertexDirection InDirection, FName InDataType, const FMetasoundFrontendClassInterface& InExpectedAfter)
		{
			++NumVisited;

			// The check passes any other class type, so a non-External class would hide a missing comparison.
			if (InClass.Metadata.GetType() != EMetasoundFrontendClassType::External)
			{
				Mismatches.Add(FString::Printf(TEXT("%s: the class is not External, so nothing was compared"), *InName));
				return;
			}

			const FMetasoundFrontendClassInterface Before = DataTypeApiChecks::CreateClassInterface(InConfiguration, InClass);
			const DataTypeApiChecks::FSetResult Set =
				DataTypeApiChecks::SetVertexDataType(InConfiguration, InClass, Before, InVertexName, InDirection, InDataType);
			for (const FString& Mismatch : DataTypeApiChecks::FindDerivedInterfaceMismatches(InExpectedAfter, InClass, Set))
			{
				Mismatches.Add(FString::Printf(TEXT("%s: %s"), *InName, *Mismatch));
			}
		});

		ASSERT_THAT(IsTrue(SetupFailures.IsEmpty(), DataTypeApiChecks::DescribeMismatches(SetupFailures)));
		ASSERT_THAT(IsTrue(NumVisited > 0, TEXT("Every implementer was visited")));
		ASSERT_THAT(IsTrue(Mismatches.IsEmpty(), DataTypeApiChecks::DescribeMismatches(Mismatches)));
	}

	// The change list check must count added and removed vertices. It must fail a change list missing a vertex or naming one
	// the update leaves alone.
	TEST_METHOD(ChangeListCheckCountsAddedAndRemovedVertices)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigDataTypeApiFixturesTests;

		const FMetasoundFrontendClass Class =
			MakeExternalClass("DataTypeApiVertexCount", FVertexCountTestConfiguration::CreateInterface(GetFloatDataTypeName()));
		constexpr EVertexDirection SelectorDirection = EVertexDirection::Input;

		// float to int32 removes Extra, and int32 back to float adds it.
		struct FStep
		{
			FName DataType;
			const TCHAR* UpdateKind = TEXT("");
		};
		const FStep Steps[] =
		{
			{ GetInt32DataTypeName(), TEXT("removes") },
			{ GetFloatDataTypeName(), TEXT("adds") }
		};

		auto RunStep = [&Class, SelectorDirection](FVertexCountTestConfiguration& InConfiguration, const FStep& InStep)
		{
			const FMetasoundFrontendClassInterface Before = DataTypeApiChecks::CreateClassInterface(InConfiguration, Class);
			const DataTypeApiChecks::FSetResult Set =
				DataTypeApiChecks::SetVertexDataType(InConfiguration, Class, Before, SelectorName, SelectorDirection, InStep.DataType);
			return DataTypeApiChecks::FindChangeListMismatches(Before, SelectorName, SelectorDirection, Set);
		};

		auto ContainsMismatch = [](const TArray<FString>& InMismatches, const FString& InText)
		{
			return InMismatches.ContainsByPredicate([&InText](const FString& InMismatch)
			{
				return InMismatch.Contains(InText);
			});
		};

		{
			FVertexCountTestConfiguration Complete(EChangeListReporting::Complete);
			for (const FStep& Step : Steps)
			{
				const TArray<FString> Mismatches = RunStep(Complete, Step);
				ASSERT_THAT(IsTrue(Mismatches.IsEmpty(), FString::Printf(TEXT("A complete change list passes when the set %s Extra: %s"),
					Step.UpdateKind, *DataTypeApiChecks::DescribeMismatches(Mismatches))));
			}
		}

		{
			FVertexCountTestConfiguration Omitting(EChangeListReporting::OmitsAddedAndRemoved);
			for (const FStep& Step : Steps)
			{
				const TArray<FString> Mismatches = RunStep(Omitting, Step);
				ASSERT_THAT(IsTrue(ContainsMismatch(Mismatches, FString::Printf(TEXT("The update %s [output Extra]"), Step.UpdateKind)),
					FString::Printf(TEXT("A change list that leaves out the vertex the set %s fails: %s"), Step.UpdateKind,
						*DataTypeApiChecks::DescribeMismatches(Mismatches))));
			}
		}

		{
			FVertexCountTestConfiguration Overreporting(EChangeListReporting::AddsUnchangedVertex);
			const TArray<FString> Mismatches = RunStep(Overreporting, Steps[0]);
			ASSERT_THAT(IsTrue(ContainsMismatch(Mismatches, TEXT("The update retypes")),
				FString::Printf(TEXT("A change list that names a vertex the update leaves alone fails: %s"),
					*DataTypeApiChecks::DescribeMismatches(Mismatches))));
		}
	}
};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
