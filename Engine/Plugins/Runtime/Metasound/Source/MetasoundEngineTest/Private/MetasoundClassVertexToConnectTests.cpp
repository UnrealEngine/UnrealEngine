// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "Metasound.h"
#include "MetasoundAssetBase.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDocumentInterface.h"
#include "MetasoundEnumConverterNode.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocumentBuilderRegistry.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundNodeConfigInferenceTestFixtures.h"
#include "MetasoundNodeConfigDataTypeApiTestFixtures.h"
#include "MetasoundPrimitives.h"
#include "MetasoundTime.h"
#include "MetasoundTrigger.h"
#include "MetasoundDataTypeSupportTestFixtures.h"
#include "NodeTemplates/MetasoundFrontendNodeTemplateInput.h"
#include "NodeTemplates/MetasoundFrontendNodeTemplateReroute.h"
#include "UObject/Package.h"

#if WITH_EDITORONLY_DATA

// Covers FMetaSoundFrontendDocumentBuilder::CanSetClassVertexToConnect.

namespace Metasound::Test::ClassVertexToConnectTests
{
	namespace DataTypeApiFixtures = Metasound::Test::NodeConfigDataTypeApiFixtures;
	namespace DataTypeSupportFixtures = Metasound::Test::DataTypeSupportFixtures;

	static constexpr EMetasoundFrontendVertexAccessType Reference = EMetasoundFrontendVertexAccessType::Reference;
	static constexpr EMetasoundFrontendVertexAccessType Value = EMetasoundFrontendVertexAccessType::Value;

	static bool CanSetToConnect(const Frontend::FNodeClassRegistryKey& InClassKey, EVertexDirection InDirection, FName InDraggedDataType,
		EMetasoundFrontendVertexAccessType InDraggedAccessType = Reference)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return FMetaSoundFrontendDocumentBuilder::CanSetClassVertexToConnect(InClassKey, InDirection, InDraggedDataType,
			InDraggedAccessType);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	static bool CanSetEitherVertexToConnect(const Frontend::FNodeClassRegistryKey& InClassKey, FName InDraggedDataType)
	{
		return CanSetToConnect(InClassKey, EVertexDirection::Input, InDraggedDataType)
			|| CanSetToConnect(InClassKey, EVertexDirection::Output, InDraggedDataType);
	}

	static FName GetFloatDataTypeName()
	{
		return GetMetasoundDataTypeName<float>();
	}

	static FName GetBoolDataTypeName()
	{
		return GetMetasoundDataTypeName<bool>();
	}

	// Holds a registered patch with a graph class, and the transient builder of the patch.
	struct FRegisteredPatch
	{
		UMetaSoundPatch* Patch = nullptr;
		FMetasoundFrontendClassName SourceBuilderClassName;
		bool bSourceBuilderCreated = false;

		~FRegisteredPatch()
		{
			Frontend::IDocumentBuilderRegistry* Registry = Frontend::IDocumentBuilderRegistry::Get();
			if (Patch)
			{
				if (Registry)
				{
					TScriptInterface<IMetaSoundDocumentInterface> DocInterface(Patch);
					Registry->FinishBuilding(DocInterface->GetConstDocument().RootGraph.Metadata.GetClassName());
				}

				Frontend::INodeClassRegistry::Get()->WaitForAsyncGraphRegistration(Patch->GetGraphRegistryKey());
				static_cast<FMetasoundAssetBase*>(Patch)->UnregisterGraphWithFrontend();
				Patch->ClearFlags(RF_Public | RF_Standalone);
				Patch->MarkAsGarbage();
			}

			if (bSourceBuilderCreated && Registry)
			{
				Registry->FinishBuilding(SourceBuilderClassName);
			}
		}

		bool Register()
		{
			EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
			UMetaSoundPatchBuilder* SourceBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder("ClassVertexToConnectGraphClass",
				Result);
			if (!SourceBuilder || Result != EMetaSoundBuilderResult::Succeeded)
			{
				return false;
			}
			SourceBuilderClassName = SourceBuilder->GetConstBuilder().GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
			bSourceBuilderCreated = true;

			const FName AssetName = MakeUniqueObjectName(GetTransientPackage(), UMetaSoundPatch::StaticClass(), "ClassVertexToConnectGraphClass");
			Patch = NewObject<UMetaSoundPatch>(GetTransientPackage(), AssetName, RF_Public);
			if (!Patch)
			{
				return false;
			}

			FMetaSoundBuilderOptions Options;
			Options.Name = AssetName;
			Options.ExistingMetaSound = Patch;
			Options.bForceUniqueClassName = true;
			Options.bAddToRegistry = true;
			SourceBuilder->Build(Options);

			Frontend::INodeClassRegistry::Get()->WaitForAsyncGraphRegistration(Patch->GetGraphRegistryKey());
			return Frontend::INodeClassRegistry::Get()->IsNodeRegistered(Patch->GetGraphRegistryKey().NodeKey);
		}
	};
} // namespace Metasound::Test::ClassVertexToConnectTests

TEST_CLASS(MetasoundBuilderClassVertexToConnectTests, "Audio.Metasound.Builder.ClassVertexToConnect")
{
	TUniquePtr<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes> DataTypeApiNodes;
	TUniquePtr<Metasound::Test::DataTypeSupportFixtures::FScopedTestNodes> DataTypeSupportNodes;

	BEFORE_EACH()
	{
		DataTypeApiNodes = MakeUnique<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes>();
		DataTypeSupportNodes = MakeUnique<Metasound::Test::DataTypeSupportFixtures::FScopedTestNodes>();
	}

	AFTER_EACH()
	{
		DataTypeSupportNodes.Reset();
		DataTypeApiNodes.Reset();
	}

	// A registered External class with a settable vertex answers true for a data type its configuration lists or takes.
	// The answer holds in the vertex's direction only. Castability applies, so a concrete enum reaches a variant listing the enum base.
	TEST_METHOD(ExternalClassWithASettableVertexAnswersForTheDataTypesItCanTake)
	{
		using namespace Metasound;
		using namespace Metasound::Test::ClassVertexToConnectTests;

		ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));

		const Frontend::FNodeClassRegistryKey FloatTimeKey = DataTypeApiFixtures::GetRegistryKey(DataTypeApiFixtures::ETestNode::FloatTimeVariant);
		ASSERT_THAT(IsTrue(CanSetToConnect(FloatTimeKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("Its input takes a float output")));
		ASSERT_THAT(IsTrue(CanSetToConnect(FloatTimeKey, EVertexDirection::Input, GetMetasoundDataTypeName<FTime>()),
			TEXT("Its input takes an FTime output")));
		ASSERT_THAT(IsTrue(CanSetToConnect(FloatTimeKey, EVertexDirection::Output, GetFloatDataTypeName()), TEXT("Its output feeds a float input")));
		ASSERT_THAT(IsFalse(CanSetToConnect(FloatTimeKey, EVertexDirection::Input, GetBoolDataTypeName()), TEXT("Its input does not take bool")));
		ASSERT_THAT(IsFalse(CanSetToConnect(FloatTimeKey, EVertexDirection::Output, GetBoolDataTypeName()), TEXT("Its output does not feed bool")));
		ASSERT_THAT(IsFalse(CanSetToConnect(FloatTimeKey, EVertexDirection::Input, NAME_None), TEXT("An unset dragged pin matches nothing")));

		const Frontend::FNodeClassRegistryKey AnyKey = DataTypeApiFixtures::GetRegistryKey(DataTypeApiFixtures::ETestNode::AnyVertex);
		for (const FName DataType : { GetFloatDataTypeName(), GetBoolDataTypeName(), GetMetasoundDataTypeName<int32>() })
		{
			ASSERT_THAT(IsTrue(CanSetToConnect(AnyKey, EVertexDirection::Input, DataType),
				FString::Printf(TEXT("The Any input takes %s"), *DataType.ToString())));
			ASSERT_THAT(IsTrue(CanSetToConnect(AnyKey, EVertexDirection::Output, DataType),
				FString::Printf(TEXT("The Any output feeds %s"), *DataType.ToString())));
		}
		ASSERT_THAT(IsFalse(CanSetToConnect(AnyKey, EVertexDirection::Input, NAME_None), TEXT("The Any input does not take an unset pin")));

		// The unset variant's trigger input is Fixed, so the input does not answer even for its own declared data type.
		const Frontend::FNodeClassRegistryKey UnsetKey = DataTypeApiFixtures::GetRegistryKey(DataTypeApiFixtures::ETestNode::UnsetVariant);
		ASSERT_THAT(IsTrue(CanSetToConnect(UnsetKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("The unset variant takes float")));
		ASSERT_THAT(IsFalse(CanSetToConnect(UnsetKey, EVertexDirection::Input, GetMetasoundDataTypeName<FTrigger>()),
			TEXT("A Fixed vertex is not settable, whatever it declares")));

		const DataTypeSupportFixtures::FScopedLateEnumDataType ConcreteEnum;
		ASSERT_THAT(IsTrue(ConcreteEnum.IsRegistered(), TEXT("An enum the enum base variant does not list is registered")));
		const Frontend::FNodeClassRegistryKey EnumBaseKey = DataTypeApiFixtures::GetRegistryKey(DataTypeApiFixtures::ETestNode::EnumBaseVariant);
		ASSERT_THAT(IsTrue(CanSetToConnect(EnumBaseKey, EVertexDirection::Input, DataTypeSupportFixtures::FScopedLateEnumDataType::GetDataTypeName()),
			TEXT("A concrete enum output reaches the variant through the enum base it casts to")));
	}

	// A class with only Fixed vertices, a class with no configuration, a graph class, and a template class answer false.
	TEST_METHOD(OnlyExternalClassesWithASettableVertexAnswerTrue)
	{
		using namespace Metasound;
		using namespace Metasound::Test::ClassVertexToConnectTests;

		ASSERT_THAT(IsTrue(DataTypeSupportNodes->IsRegistered(), TEXT("The data type support fixture nodes are registered")));

		// Both classes with fixed data types declare an int32 input and output, so a declared-data-type match would say yes.
		const FName Int32 = GetMetasoundDataTypeName<int32>();
		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::FixedOnly), Int32),
			TEXT("A class whose configuration has only Fixed vertices answers false")));
		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::NoConfiguration),
			Int32), TEXT("A class that creates no configuration answers false")));

		FRegisteredPatch GraphClass;
		ASSERT_THAT(IsTrue(GraphClass.Register(), TEXT("The patch's graph class is registered")));
		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(GraphClass.Patch->GetGraphRegistryKey().NodeKey, GetFloatDataTypeName()),
			TEXT("A graph class answers false")));

		for (const Frontend::FNodeClassRegistryKey& TemplateKey : { Frontend::FRerouteNodeTemplate::GetRegistryKey(),
			Frontend::FInputNodeTemplate::GetRegistryKey() })
		{
			ASSERT_THAT(IsTrue(TemplateKey.Type == EMetasoundFrontendClassType::Template, TEXT("The key is a template class")));
			ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(TemplateKey, GetFloatDataTypeName()),
				FString::Printf(TEXT("%s answers false"), *TemplateKey.ToString())));
		}

		const Frontend::FNodeClassRegistryKey FloatTimeKey = DataTypeApiFixtures::GetRegistryKey(DataTypeApiFixtures::ETestNode::FloatTimeVariant);
		const Frontend::FNodeClassRegistryKey UnregisteredKey(EMetasoundFrontendClassType::External,
			FMetasoundFrontendClassName{ "Test", "DataTypeSupportNotRegistered", "" }, 1, 0);
		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(UnregisteredKey, GetFloatDataTypeName()), TEXT("An unregistered class answers false")));
		const Frontend::FNodeClassRegistryKey OtherVersionKey(EMetasoundFrontendClassType::External, FloatTimeKey.ClassName, 2, 0);
		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(OtherVersionKey, GetFloatDataTypeName()), TEXT("Another version of a class answers false")));
	}

	// MetasoundStandardNodes registers the CAT Make and Break classes at startup. Their default configurations present the
	// format vertices.
	TEST_METHOD(CatClassesRegisteredAtStartupAnswerForAFormatDataType)
	{
		using namespace Metasound;
		using namespace Metasound::Test::ClassVertexToConnectTests;
		namespace InferenceFixtures = Metasound::Test::NodeConfigInferenceFixtures;

		const FName Stereo = InferenceFixtures::GetCatStereoFormat();
		const Frontend::FNodeClassRegistryKey MakeKey(EMetasoundFrontendClassType::External, InferenceFixtures::GetCatMakeClassName(), 1, 0);
		const Frontend::FNodeClassRegistryKey BreakKey(EMetasoundFrontendClassType::External, InferenceFixtures::GetCatBreakClassName(), 1, 0);
		ASSERT_THAT(IsTrue(Frontend::INodeClassRegistry::Get()->IsNodeRegistered(MakeKey), TEXT("CAT Make is registered")));
		ASSERT_THAT(IsTrue(Frontend::INodeClassRegistry::Get()->IsNodeRegistered(BreakKey), TEXT("CAT Break is registered")));

		ASSERT_THAT(IsTrue(CanSetToConnect(MakeKey, EVertexDirection::Output, Stereo), TEXT("CAT Make's format output feeds a stereo input")));
		ASSERT_THAT(IsTrue(CanSetToConnect(BreakKey, EVertexDirection::Input, Stereo), TEXT("CAT Break's format input takes a stereo output")));
	}

	// Registration and unregistration change the next answer, whether or not a question ran while the key was unregistered.
	// A key registered again with only Fixed vertices answers false.
	TEST_METHOD(RegisteringAndUnregisteringChangeTheNextAnswer)
	{
		using namespace Metasound;
		using namespace Metasound::Test::ClassVertexToConnectTests;

		const Frontend::FNodeClassRegistryKey FloatTimeKey = DataTypeApiFixtures::GetRegistryKey(DataTypeApiFixtures::ETestNode::FloatTimeVariant);
		ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
		ASSERT_THAT(IsTrue(CanSetToConnect(FloatTimeKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("A registered class answers")));

		DataTypeApiNodes.Reset();
		ASSERT_THAT(IsFalse(CanSetToConnect(FloatTimeKey, EVertexDirection::Input, GetFloatDataTypeName()),
			TEXT("The unregistered class answers false")));

		DataTypeApiNodes = MakeUnique<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes>();
		ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered again")));
		ASSERT_THAT(IsTrue(CanSetToConnect(FloatTimeKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("The class registered again answers")));

		const Frontend::FNodeClassRegistryKey ReregisteredKey = DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::Reregistered);
		TUniquePtr<DataTypeSupportFixtures::FScopedReregisteredTestNode> Node = MakeUnique<DataTypeSupportFixtures::FScopedReregisteredTestNode>(true);
		ASSERT_THAT(IsTrue(Node->IsRegistered(), TEXT("The key is registered with a variant")));
		ASSERT_THAT(IsTrue(CanSetToConnect(ReregisteredKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("The variant answers")));

		// Unregister and register again with no question in between.
		Node.Reset();
		Node = MakeUnique<DataTypeSupportFixtures::FScopedReregisteredTestNode>(false);
		ASSERT_THAT(IsTrue(Node->IsRegistered(), TEXT("The key is registered again with fixed vertices")));
		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(ReregisteredKey, GetFloatDataTypeName()), TEXT("The key with fixed vertices answers false")));

		// Register with a variant again, then with fixed vertices after a question while unregistered.
		Node.Reset();
		Node = MakeUnique<DataTypeSupportFixtures::FScopedReregisteredTestNode>(true);
		ASSERT_THAT(IsTrue(CanSetToConnect(ReregisteredKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("The variant answers again")));
		Node.Reset();
		ASSERT_THAT(IsFalse(CanSetToConnect(ReregisteredKey, EVertexDirection::Input, GetFloatDataTypeName()),
			TEXT("The unregistered key answers false")));
		Node = MakeUnique<DataTypeSupportFixtures::FScopedReregisteredTestNode>(false);
		ASSERT_THAT(IsTrue(Node->IsRegistered()));
		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(ReregisteredKey, GetFloatDataTypeName()),
			TEXT("The key registered with fixed vertices again answers false")));
	}

	// A class asked about while registered answers false once it is unregistered.
	TEST_METHOD(AnUnregisteredClassAnswersFalse)
	{
		using namespace Metasound;
		using namespace Metasound::Test::ClassVertexToConnectTests;

		const Frontend::FNodeClassRegistryKey CountingKey = DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::Counting);
		TUniquePtr<DataTypeSupportFixtures::FScopedCountingTestNode> CountingNode = MakeUnique<DataTypeSupportFixtures::FScopedCountingTestNode>();
		ASSERT_THAT(IsTrue(CountingNode->IsRegistered(), TEXT("The counting node is registered")));
		ASSERT_THAT(IsTrue(CanSetToConnect(CountingKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("The registered class answers")));

		CountingNode.Reset();
		ASSERT_THAT(IsFalse(Frontend::INodeClassRegistry::Get()->IsNodeRegistered(CountingKey), TEXT("The counting node is unregistered")));
		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(CountingKey, GetFloatDataTypeName()), TEXT("The unregistered class answers false")));
	}

	// Many registrations and unregistrations land before the first question. Each class answers as it does when asked alone.
	TEST_METHOD(FirstQuestionAfterManyRegistrationsIsAnswered)
	{
		using namespace Metasound;
		using namespace Metasound::Test::ClassVertexToConnectTests;

		DataTypeSupportNodes.Reset();
		DataTypeApiNodes.Reset();
		DataTypeApiNodes = MakeUnique<Metasound::Test::NodeConfigDataTypeApiFixtures::FScopedTestNodes>();
		DataTypeSupportNodes = MakeUnique<Metasound::Test::DataTypeSupportFixtures::FScopedTestNodes>();
		DataTypeSupportFixtures::FScopedCountingTestNode CountingNode;
		DataTypeSupportFixtures::FScopedReregisteredTestNode ReregisteredNode(true);
		ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
		ASSERT_THAT(IsTrue(DataTypeSupportNodes->IsRegistered(), TEXT("The data type support fixture nodes are registered")));
		ASSERT_THAT(IsTrue(CountingNode.IsRegistered(), TEXT("The counting node is registered")));
		ASSERT_THAT(IsTrue(ReregisteredNode.IsRegistered(), TEXT("The reregistered node is registered with a variant")));

		const FName Int32 = GetMetasoundDataTypeName<int32>();
		const Frontend::FNodeClassRegistryKey FloatTimeKey = DataTypeApiFixtures::GetRegistryKey(DataTypeApiFixtures::ETestNode::FloatTimeVariant);
		ASSERT_THAT(IsTrue(CanSetToConnect(FloatTimeKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("The float time input takes float")));
		ASSERT_THAT(IsFalse(CanSetToConnect(FloatTimeKey, EVertexDirection::Input, GetBoolDataTypeName()),
			TEXT("The float time input does not take bool")));

		const Frontend::FNodeClassRegistryKey AnyKey = DataTypeApiFixtures::GetRegistryKey(DataTypeApiFixtures::ETestNode::AnyVertex);
		ASSERT_THAT(IsTrue(CanSetToConnect(AnyKey, EVertexDirection::Input, GetBoolDataTypeName()), TEXT("The Any input takes bool")));

		const Frontend::FNodeClassRegistryKey ValueKey = DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::ValueAccessVariant);
		ASSERT_THAT(IsTrue(CanSetToConnect(ValueKey, EVertexDirection::Input, GetFloatDataTypeName(), Value),
			TEXT("The Value input takes a Value output")));
		ASSERT_THAT(IsFalse(CanSetToConnect(ValueKey, EVertexDirection::Input, GetFloatDataTypeName(), Reference),
			TEXT("The Value input does not take a Reference output")));

		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::FixedOnly), Int32),
			TEXT("The class with only Fixed vertices answers false")));
		ASSERT_THAT(IsFalse(CanSetEitherVertexToConnect(DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::NoConfiguration),
			Int32), TEXT("The class with no configuration answers false")));

		const Frontend::FNodeClassRegistryKey CountingKey = DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::Counting);
		ASSERT_THAT(IsTrue(CanSetToConnect(CountingKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("The counting input takes float")));

		const Frontend::FNodeClassRegistryKey ReregisteredKey = DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::Reregistered);
		ASSERT_THAT(IsTrue(CanSetToConnect(ReregisteredKey, EVertexDirection::Input, GetFloatDataTypeName()),
			TEXT("The reregistered input takes float")));
	}

	// Every question asks the configuration for its supported data types, so the answer sees a data type registered later.
	// The enum conversion lists every registered enum. Registering an enum does not register the enum conversion's class again.
	TEST_METHOD(ADataTypeRegisteredAfterAnEarlierQuestionIsSeen)
	{
		using namespace Metasound;
		using namespace Metasound::Test::ClassVertexToConnectTests;

		const Frontend::FNodeClassRegistryKey EnumFromIntKey = EnumConversion::GetIntToEnumNodeClassKey();
		const FName LateEnum = DataTypeSupportFixtures::FScopedLateEnumDataType::GetDataTypeName();
		ASSERT_THAT(IsFalse(Frontend::IDataTypeRegistry::Get().IsRegistered(LateEnum), TEXT("The late enum is not registered yet")));
		ASSERT_THAT(IsFalse(CanSetToConnect(EnumFromIntKey, EVertexDirection::Output, LateEnum),
			TEXT("The enum conversion's output does not feed an unregistered enum")));

		DataTypeSupportFixtures::FScopedLateEnumDataType LateEnumDataType;
		ASSERT_THAT(IsTrue(LateEnumDataType.IsRegistered(), TEXT("The late enum is registered")));
		ASSERT_THAT(IsTrue(CanSetToConnect(EnumFromIntKey, EVertexDirection::Output, LateEnum),
			TEXT("The enum conversion's output feeds the enum registered after the first question")));
	}

	// Every question asks the class's configuration for its supported data types again. The first question about a class creates the
	// configuration.
	TEST_METHOD(EveryQuestionAsksTheConfiguration)
	{
		using namespace Metasound;
		using namespace Metasound::Test::ClassVertexToConnectTests;

		DataTypeSupportFixtures::FScopedCountingTestNode CountingNode;
		ASSERT_THAT(IsTrue(CountingNode.IsRegistered(), TEXT("The counting node is registered")));
		const Frontend::FNodeClassRegistryKey CountingKey = DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::Counting);

		DataTypeSupportFixtures::ResetNumCountedSupportAnswers();
		ASSERT_THAT(IsTrue(CanSetToConnect(CountingKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("The first question answers")));
		const int32 NumAfterFirst = DataTypeSupportFixtures::GetNumCountedSupportAnswers();
		ASSERT_THAT(IsTrue(NumAfterFirst > 0, TEXT("The first question asks the configuration")));

		ASSERT_THAT(IsTrue(CanSetToConnect(CountingKey, EVertexDirection::Input, GetFloatDataTypeName()), TEXT("The second question answers")));
		ASSERT_THAT(IsTrue(DataTypeSupportFixtures::GetNumCountedSupportAnswers() > NumAfterFirst,
			TEXT("The second question asks the configuration again rather than a stored answer")));
	}

	// The settable vertex keeps the access type its class interface declares. A Value input takes only a Value output. A Value output
	// feeds a Value or a Reference input. A Reference output does not feed a Value input.
	TEST_METHOD(DeclaredAccessTypeIsRespected)
	{
		using namespace Metasound;
		using namespace Metasound::Test::ClassVertexToConnectTests;

		ASSERT_THAT(IsTrue(DataTypeApiNodes->IsRegistered(), TEXT("The data type API fixture nodes are registered")));
		ASSERT_THAT(IsTrue(DataTypeSupportNodes->IsRegistered(), TEXT("The data type support fixture nodes are registered")));

		const Frontend::FNodeClassRegistryKey ValueKey = DataTypeSupportFixtures::GetRegistryKey(DataTypeSupportFixtures::ETestNode::ValueAccessVariant);
		ASSERT_THAT(IsTrue(CanSetToConnect(ValueKey, EVertexDirection::Input, GetFloatDataTypeName(), Value),
			TEXT("A Value input takes a Value output")));
		ASSERT_THAT(IsFalse(CanSetToConnect(ValueKey, EVertexDirection::Input, GetFloatDataTypeName(), Reference),
			TEXT("A Value input does not take a Reference output")));
		ASSERT_THAT(IsTrue(CanSetToConnect(ValueKey, EVertexDirection::Output, GetFloatDataTypeName(), Value),
			TEXT("A Value output feeds a Value input")));
		ASSERT_THAT(IsTrue(CanSetToConnect(ValueKey, EVertexDirection::Output, GetFloatDataTypeName(), Reference),
			TEXT("A Value output feeds a Reference input")));

		const Frontend::FNodeClassRegistryKey ReferenceKey = DataTypeApiFixtures::GetRegistryKey(DataTypeApiFixtures::ETestNode::FloatTimeVariant);
		ASSERT_THAT(IsTrue(CanSetToConnect(ReferenceKey, EVertexDirection::Input, GetFloatDataTypeName(), Value),
			TEXT("A Reference input takes a Value output")));
		ASSERT_THAT(IsFalse(CanSetToConnect(ReferenceKey, EVertexDirection::Output, GetFloatDataTypeName(), Value),
			TEXT("A Reference output does not feed a Value input")));
	}
};

#endif // WITH_EDITORONLY_DATA
#endif // WITH_DEV_AUTOMATION_TESTS
