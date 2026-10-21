// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetaSoundPolyTestNode.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundPrimitives.h"

// Covers the drag-off action menu's class filter: which way round it tests castability, and whether it
// offers a class typed by its node configuration rather than by its registered interface.

namespace Metasound::Test::NodeOptionFilter
{
	FName GetPolyTypeName(const EMetaSoundPolyTestType InType)
	{
		return Metasound::Test::PolyTestNode::GetDataTypeName(InType);
	}

	Frontend::FNodeClassRegistryKey MakeNodeKey(const FMetasoundFrontendClassName& InClassName)
	{
		return Frontend::FNodeClassRegistryKey(EMetasoundFrontendClassType::External, InClassName, 1, 0);
	}
}

TEST_CLASS_WITH_TAGS(
	MetasoundNodeOptionFilterTests,
	"Audio.Metasound.Frontend.NodeOptionFilter",
	"[MustPass]")
{
	bool bTestNodeRegistered = false;

	BEFORE_EACH()
	{
		bTestNodeRegistered = Metasound::Test::PolyTestNode::RegisterTestNode();
	}

	AFTER_EACH()
	{
		Metasound::Test::PolyTestNode::UnregisterTestNode();
		bTestNodeRegistered = false;
	}

	TEST_METHOD(BindingRunsFromDerivedOutputToBaseInput)
	{
		using namespace Metasound::Test::NodeOptionFilter;

		constexpr EMetasoundFrontendVertexAccessType Reference = EMetasoundFrontendVertexAccessType::Reference;
		const FName Base = GetPolyTypeName(EMetaSoundPolyTestType::Base);
		const FName DerivedA = GetPolyTypeName(EMetaSoundPolyTestType::DerivedA);
		const FName DerivedB = GetPolyTypeName(EMetaSoundPolyTestType::DerivedB);

		ASSERT_THAT(IsTrue(FMetaSoundFrontendDocumentBuilder::CanConnectVertexTypes(DerivedA, Reference, Base, Reference),
			TEXT("a derived output binds to a base input")));
		ASSERT_THAT(IsFalse(FMetaSoundFrontendDocumentBuilder::CanConnectVertexTypes(Base, Reference, DerivedA, Reference),
			TEXT("a base output does not bind to a derived input")));
		ASSERT_THAT(IsFalse(FMetaSoundFrontendDocumentBuilder::CanConnectVertexTypes(DerivedA, Reference, DerivedB, Reference),
			TEXT("siblings do not bind")));
	}

	TEST_METHOD(ConfigurationRetypesEitherSideOfTheClass)
	{
		using namespace Metasound::Test::NodeOptionFilter;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("PolyTestNode registered")));

		const FName DerivedB = GetPolyTypeName(EMetaSoundPolyTestType::DerivedB);
		const Metasound::Frontend::FNodeClassRegistryKey NodeKey = MakeNodeKey(Metasound::Test::PolyTestNode::NodeClassName);

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		FMetasoundFrontendClassInterface ConfiguredInterface;
		ASSERT_THAT(IsTrue(FMetaSoundFrontendDocumentBuilder::TryGetClassInterfaceWithConcreteInputType(NodeKey, DerivedB, ConfiguredInterface),
			TEXT("configuration accepts a concrete input type")));
		ASSERT_THAT(AreEqual(1, ConfiguredInterface.Inputs.Num()));
		ASSERT_THAT(AreEqual(DerivedB, ConfiguredInterface.Inputs[0].TypeName));

		ConfiguredInterface = FMetasoundFrontendClassInterface();
		ASSERT_THAT(IsTrue(FMetaSoundFrontendDocumentBuilder::TryGetClassInterfaceWithConcreteOutputType(NodeKey, DerivedB, ConfiguredInterface),
			TEXT("configuration accepts a concrete output type")));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(AreEqual(1, ConfiguredInterface.Outputs.Num()));
		ASSERT_THAT(AreEqual(DerivedB, ConfiguredInterface.Outputs[0].TypeName));
	}

	TEST_METHOD(ConfigurationRefusesATypeItCannotCarry)
	{
		using namespace Metasound::Test::NodeOptionFilter;

		ASSERT_THAT(IsTrue(bTestNodeRegistered, TEXT("PolyTestNode registered")));

		FMetasoundFrontendClassInterface ConfiguredInterface;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsFalse(FMetaSoundFrontendDocumentBuilder::TryGetClassInterfaceWithConcreteInputType(
			MakeNodeKey(Metasound::Test::PolyTestNode::NodeClassName),
			Metasound::GetMetasoundDataTypeName<float>(),
			ConfiguredInterface), TEXT("a type outside the hierarchy is refused")));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	TEST_METHOD(ClassWithoutAConfigurationIsRefused)
	{
		using namespace Metasound::Test::NodeOptionFilter;

		FMetasoundFrontendClassInterface ConfiguredInterface;
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		ASSERT_THAT(IsFalse(FMetaSoundFrontendDocumentBuilder::TryGetClassInterfaceWithConcreteInputType(
			MakeNodeKey(FMetasoundFrontendClassName { "Test", "NodeOptionFilterUnregistered", "" }),
			GetPolyTypeName(EMetaSoundPolyTestType::DerivedA),
			ConfiguredInterface), TEXT("an unregistered class offers no configuration")));
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
