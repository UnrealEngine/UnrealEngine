// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundChannelAgnosticDataSchemas.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundNodeConfigDataTypeApiTestChecks.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundPrimitives.h"
#include "MetasoundVertex.h"

// Covers the Polymorphic and PolymorphicConcrete support values: the FindSettable rule, and CanSetVertexDataType through the default
// ResolveVertexDataType. The CAT data types give a polymorphic tree under "Cat".

PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS

namespace Metasound::Test::NodeConfigPolymorphicSupportTests
{
	using ESupport = EMetaSoundFrontendSettableDataTypeKind;

	static const FName CatBase("Cat");
	static const FName CatStereo("Cat:Stereo");
	static const FName CatStereo2Dot0("Cat:Stereo2Dot0");
	static const FName CatStereo2Dot1("Cat:Stereo2Dot1");
	static const FName CatSurround("Cat:Surround");
	static const FName CatSurround7Dot1("Cat:Surround7Dot1");
	static const FName CatDiscrete("Cat:Discrete");
	static const FName CatMono1Dot0("Cat:Mono1Dot0");

	static const FName InputName("In");
	static const FName OutputName("Out");

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FMetaSoundFrontendSettableDataTypes MakeSupport(ESupport InSupport, FName InBaseDataType)
	{
		return (InSupport == ESupport::PolymorphicConcrete)
			? FMetaSoundFrontendSettableDataTypes::MakePolymorphicConcrete(InBaseDataType)
			: FMetaSoundFrontendSettableDataTypes::MakePolymorphic(InBaseDataType);
	}

	static FName FindSettable(ESupport InSupport, FName InBaseDataType, EVertexDirection InDirection, FName InConnectedDataType)
	{
		return MakeSupport(InSupport, InBaseDataType).FindSettable(InDirection, InConnectedDataType);
	}

	// An External class with one CAT input and one CAT output.
	static FMetasoundFrontendClass MakeCatClass()
	{
		FMetasoundFrontendClassInterface Interface;

		FMetasoundFrontendClassInput Input;
		Input.Name = InputName;
		Input.TypeName = CatStereo2Dot1;
		Input.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		Interface.Inputs.Add(MoveTemp(Input));

		FMetasoundFrontendClassOutput Output;
		Output.Name = OutputName;
		Output.TypeName = CatStereo2Dot1;
		Output.AccessType = EMetasoundFrontendVertexAccessType::Reference;
		Interface.Outputs.Add(MoveTemp(Output));

		FMetasoundFrontendClass Class;
		Class.Metadata.SetClassName(FMetasoundFrontendClassName{ "Test", "PolymorphicSupport", "" });
		Class.Metadata.SetType(EMetasoundFrontendClassType::External);
		Class.SetDefaultInterface(Interface);
		return Class;
	}

	// Answers Polymorphic or PolymorphicConcrete with the "Cat" base for both vertices, and resolves through the support answer.
	struct FPolymorphicSupportConfiguration : public FMetaSoundFrontendNodeConfiguration
	{
		explicit FPolymorphicSupportConfiguration(ESupport InSupport)
			: Support(InSupport)
		{
		}

		UE_EXPERIMENTAL_OVERRIDE(6.0, "Node configuration data type API is still under development")
		virtual FMetaSoundFrontendSettableDataTypes GetSettableVertexDataTypes(const FMetasoundFrontendClass& InClass,
			const FMetasoundFrontendNode& InNode, FName InVertexName, EVertexDirection InDirection) const override
		{
			return MakeSupport(Support, CatBase);
		}

	private:
		ESupport Support = ESupport::Fixed;
	};

	// The data type CanSetVertexDataType reports for the requested vertex, or NAME_None with bOutAccepted false if it refuses.
	static FName CanSetAndReport(const FPolymorphicSupportConfiguration& InConfiguration, EVertexDirection InDirection, FName InDataType,
		bool& bOutAccepted)
	{
		const FMetasoundFrontendClass Class = MakeCatClass();
		const FMetasoundFrontendNode Node = NodeConfigDataTypeApiChecks::MakeNodePresenting(Class, Class.GetDefaultInterface());
		const FName VertexName = (InDirection == EVertexDirection::Input) ? InputName : OutputName;
		TArray<FMetaSoundFrontendVertexDataTypeChange> Changes;
		bOutAccepted = InConfiguration.CanSetVertexDataType(Class, Node, VertexName, InDirection, InDataType, &Changes);
		const FMetaSoundFrontendVertexDataTypeChange* Change = Changes.FindByPredicate(
			[&VertexName, InDirection](const FMetaSoundFrontendVertexDataTypeChange& InChange)
		{
			return (InChange.VertexName == VertexName) && (InChange.Direction == InDirection);
		});
		return Change ? Change->DataType : FName();
	}
} // namespace Metasound::Test::NodeConfigPolymorphicSupportTests

TEST_CLASS(MetasoundNodeConfigPolymorphicSupportTests, "Audio.Metasound.NodeConfig.DataTypeApi.Polymorphic")
{
	BEFORE_EACH()
	{
		Metasound::EnsureChannelAgnosticDataSchemasLoaded();
	}

	TEST_METHOD(CatTreeIsRegistered)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicSupportTests;

		for (const FName DataType : { CatBase, CatStereo, CatStereo2Dot0, CatStereo2Dot1, CatSurround, CatSurround7Dot1, CatDiscrete, CatMono1Dot0 })
		{
			ASSERT_THAT(IsTrue(Frontend::IDataTypeRegistry::Get().IsRegistered(DataType), DataType.ToString()));
		}
		ASSERT_THAT(IsTrue(IsCastable(CatStereo2Dot0, CatBase), TEXT("A concrete format is castable to the base")));
		ASSERT_THAT(IsTrue(IsCastable(CatStereo2Dot0, CatStereo), TEXT("A concrete format is castable to its abstract parent")));
		ASSERT_THAT(IsFalse(IsCastable(CatMono1Dot0, CatStereo), TEXT("A format outside the parent's tree is not castable to it")));
	}

	TEST_METHOD(PolymorphicInputTakesAnyDataTypeInTheTree)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicSupportTests;

		ASSERT_THAT(AreEqual(CatStereo2Dot0, FindSettable(ESupport::Polymorphic, { CatBase }, EVertexDirection::Input, CatStereo2Dot0),
			TEXT("A concrete connected data type")));
		ASSERT_THAT(AreEqual(CatStereo, FindSettable(ESupport::Polymorphic, { CatBase }, EVertexDirection::Input, CatStereo),
			TEXT("An abstract connected data type")));
		ASSERT_THAT(IsTrue(FindSettable(ESupport::Polymorphic, { CatBase }, EVertexDirection::Input, GetFloatDataTypeName()).IsNone(),
			TEXT("A connected data type outside the tree")));
		ASSERT_THAT(IsTrue(FindSettable(ESupport::Polymorphic, { CatStereo }, EVertexDirection::Input, CatBase).IsNone(),
			TEXT("An input cannot take an ancestor of its base")));
		ASSERT_THAT(IsTrue(FindSettable(ESupport::Polymorphic, { CatStereo }, EVertexDirection::Input, CatMono1Dot0).IsNone(),
			TEXT("A sibling tree")));
	}

	TEST_METHOD(PolymorphicConcreteInputRefusesAnAbstractSource)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicSupportTests;

		ASSERT_THAT(AreEqual(CatStereo2Dot0, FindSettable(ESupport::PolymorphicConcrete, { CatBase }, EVertexDirection::Input, CatStereo2Dot0),
			TEXT("A concrete connected data type")));
		ASSERT_THAT(IsTrue(FindSettable(ESupport::PolymorphicConcrete, { CatBase }, EVertexDirection::Input, CatStereo).IsNone(),
			TEXT("A concrete input cannot take an abstract source")));
		ASSERT_THAT(IsTrue(FindSettable(ESupport::PolymorphicConcrete, { CatBase }, EVertexDirection::Input, GetFloatDataTypeName()).IsNone(),
			TEXT("A connected data type outside the tree")));
	}

	TEST_METHOD(PolymorphicOutputProducesADataTypeTheConnectedInputTakes)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicSupportTests;

		ASSERT_THAT(AreEqual(CatStereo2Dot1, FindSettable(ESupport::Polymorphic, { CatBase }, EVertexDirection::Output, CatStereo2Dot1),
			TEXT("A connected data type in the tree")));
		ASSERT_THAT(AreEqual(CatStereo, FindSettable(ESupport::Polymorphic, { CatBase }, EVertexDirection::Output, CatStereo),
			TEXT("An abstract connected data type in the tree")));
		ASSERT_THAT(AreEqual(CatStereo, FindSettable(ESupport::Polymorphic, { CatStereo }, EVertexDirection::Output, CatBase),
			TEXT("A connected ancestor of the base takes the base")));
		ASSERT_THAT(IsTrue(FindSettable(ESupport::Polymorphic, { CatStereo }, EVertexDirection::Output, CatMono1Dot0).IsNone(),
			TEXT("A sibling tree")));
	}

	TEST_METHOD(PolymorphicConcreteOutputResolvesAbstractDataTypesToTheirDefault)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicSupportTests;

		ASSERT_THAT(AreEqual(CatStereo2Dot1, FindSettable(ESupport::PolymorphicConcrete, { CatBase }, EVertexDirection::Output, CatStereo2Dot1),
			TEXT("A concrete connected data type in the tree")));
		ASSERT_THAT(AreEqual(CatStereo2Dot0, FindSettable(ESupport::PolymorphicConcrete, { CatBase }, EVertexDirection::Output, CatStereo),
			TEXT("An abstract connected data type resolves to its default")));
		ASSERT_THAT(AreEqual(CatSurround7Dot1, FindSettable(ESupport::PolymorphicConcrete, { CatBase }, EVertexDirection::Output, CatSurround),
			TEXT("Resolution walks through an abstract default")));
		ASSERT_THAT(AreEqual(CatStereo2Dot0, FindSettable(ESupport::PolymorphicConcrete, { CatStereo }, EVertexDirection::Output, CatBase),
			TEXT("A connected ancestor of the base takes the base's default")));
		ASSERT_THAT(AreEqual(CatMono1Dot0, FindSettable(ESupport::PolymorphicConcrete, { CatBase }, EVertexDirection::Output, CatDiscrete),
			TEXT("Cat:Discrete resolves to mono")));
		ASSERT_THAT(AreEqual(CatMono1Dot0, FindSettable(ESupport::PolymorphicConcrete, { CatDiscrete }, EVertexDirection::Output, CatBase),
			TEXT("A connected root takes the base's default, mono")));
		ASSERT_THAT(IsTrue(FindSettable(ESupport::PolymorphicConcrete, { CatBase }, EVertexDirection::Output,
			"Test:PolymorphicSupportNotRegistered").IsNone(), TEXT("An unregistered data type has no default")));
	}

	TEST_METHOD(EmptyBaseListAndUnsetConnectedDataTypeFindNothing)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicSupportTests;

		for (const ESupport Support : { ESupport::Polymorphic, ESupport::PolymorphicConcrete })
		{
			for (const EVertexDirection Direction : { EVertexDirection::Input, EVertexDirection::Output })
			{
				ASSERT_THAT(IsTrue(FindSettable(Support, {}, Direction, CatStereo2Dot0).IsNone(), TEXT("No base data type")));
				ASSERT_THAT(IsTrue(FindSettable(Support, { CatBase }, Direction, NAME_None).IsNone(), TEXT("No connected data type")));
			}
		}
	}

	TEST_METHOD(PolymorphicCanSetAcceptsTheTreeAndReportsTheRequestedDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicSupportTests;

		const FPolymorphicSupportConfiguration Configuration(ESupport::Polymorphic);
		constexpr EVertexDirection Input = EVertexDirection::Input;
		bool bAccepted = false;

		ASSERT_THAT(AreEqual(CatStereo2Dot0, CanSetAndReport(Configuration, Input, CatStereo2Dot0, bAccepted)));
		ASSERT_THAT(IsTrue(bAccepted, TEXT("A concrete data type in the tree")));
		ASSERT_THAT(AreEqual(CatStereo, CanSetAndReport(Configuration, Input, CatStereo, bAccepted)));
		ASSERT_THAT(IsTrue(bAccepted, TEXT("An abstract data type in the tree stays abstract")));

		CanSetAndReport(Configuration, Input, GetFloatDataTypeName(), bAccepted);
		ASSERT_THAT(IsFalse(bAccepted, TEXT("A data type outside the tree")));
		CanSetAndReport(Configuration, Input, "Test:PolymorphicSupportNotRegistered", bAccepted);
		ASSERT_THAT(IsFalse(bAccepted, TEXT("An unregistered data type")));

		CanSetAndReport(Configuration, Input, NAME_None, bAccepted);
		ASSERT_THAT(IsFalse(bAccepted, TEXT("A Polymorphic vertex does not allow unset")));
	}

	TEST_METHOD(PolymorphicConcreteCanSetReportsTheResolvedDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::NodeConfigPolymorphicSupportTests;

		const FPolymorphicSupportConfiguration Configuration(ESupport::PolymorphicConcrete);
		bool bAccepted = false;

		// An output resolves an abstract request to its default concrete data type.
		{
			constexpr EVertexDirection Output = EVertexDirection::Output;
			ASSERT_THAT(AreEqual(CatStereo2Dot1, CanSetAndReport(Configuration, Output, CatStereo2Dot1, bAccepted)));
			ASSERT_THAT(IsTrue(bAccepted, TEXT("A concrete data type")));
			ASSERT_THAT(AreEqual(CatStereo2Dot0, CanSetAndReport(Configuration, Output, CatStereo, bAccepted)));
			ASSERT_THAT(IsTrue(bAccepted, TEXT("An abstract data type resolves to its default")));
			ASSERT_THAT(AreEqual(CatSurround7Dot1, CanSetAndReport(Configuration, Output, CatSurround, bAccepted)));
			ASSERT_THAT(IsTrue(bAccepted, TEXT("Resolution walks through an abstract default")));

			ASSERT_THAT(AreEqual(CatMono1Dot0, CanSetAndReport(Configuration, Output, CatDiscrete, bAccepted)));
			ASSERT_THAT(IsTrue(bAccepted, TEXT("Cat:Discrete resolves to mono")));
			ASSERT_THAT(AreEqual(CatMono1Dot0, CanSetAndReport(Configuration, Output, CatBase, bAccepted)));
			ASSERT_THAT(IsTrue(bAccepted, TEXT("The abstract base resolves to mono")));
			CanSetAndReport(Configuration, Output, "Test:PolymorphicSupportNotRegistered", bAccepted);
			ASSERT_THAT(IsFalse(bAccepted, TEXT("An unregistered data type has no default")));
			CanSetAndReport(Configuration, Output, GetFloatDataTypeName(), bAccepted);
			ASSERT_THAT(IsFalse(bAccepted, TEXT("A data type outside the tree")));
		}

		// An input holds only a concrete data type, so it refuses an abstract request.
		{
			constexpr EVertexDirection Input = EVertexDirection::Input;
			ASSERT_THAT(AreEqual(CatStereo2Dot1, CanSetAndReport(Configuration, Input, CatStereo2Dot1, bAccepted)));
			ASSERT_THAT(IsTrue(bAccepted, TEXT("A concrete data type")));
			for (const FName AbstractDataType : { CatStereo, CatSurround, CatDiscrete, CatBase })
			{
				CanSetAndReport(Configuration, Input, AbstractDataType, bAccepted);
				ASSERT_THAT(IsFalse(bAccepted, FString::Printf(TEXT("An input refuses the abstract %s"), *AbstractDataType.ToString())));
			}
			CanSetAndReport(Configuration, Input, "Test:PolymorphicSupportNotRegistered", bAccepted);
			ASSERT_THAT(IsFalse(bAccepted, TEXT("An unregistered data type")));
			CanSetAndReport(Configuration, Input, GetFloatDataTypeName(), bAccepted);
			ASSERT_THAT(IsFalse(bAccepted, TEXT("A data type outside the tree")));
		}
	}
	// A vertex set to an abstract data type takes its default concrete data type, so every registered abstract polymorphic data type
	// needs one. An abstract data type with no default child fails here.
	TEST_METHOD(EveryAbstractPolymorphicDataTypeHasAConcreteDefault)
	{
		using namespace Metasound;

		const Frontend::IDataTypeRegistry& Registry = Frontend::IDataTypeRegistry::Get();
		TArray<FString> Problems;
		Registry.IterateDataTypeInfo([&Registry, &Problems](const Frontend::FDataTypeRegistryInfo& InInfo)
		{
			if (!InInfo.bIsPolymorphic || !InInfo.bIsAbstract)
			{
				return;
			}

			PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
			const Frontend::IDataTypeRegistryEntry* DefaultEntry = Registry.FindDefaultConcreteDataType(InInfo.DataTypeName);
			PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
			const FName Default = DefaultEntry ? DefaultEntry->GetDataTypeInfo().DataTypeName : NAME_None;
			if (Default.IsNone())
			{
				Problems.Add(InInfo.DataTypeName.ToString());
			}
		});
		ASSERT_THAT(IsTrue(Problems.IsEmpty(), FString::Printf(TEXT("Abstract data types with no concrete default: %s"),
			*FString::Join(Problems, TEXT(", ")))));
	}

};

PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

#endif // WITH_DEV_AUTOMATION_TESTS
