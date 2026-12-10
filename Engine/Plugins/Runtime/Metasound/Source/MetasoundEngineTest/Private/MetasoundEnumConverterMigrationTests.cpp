// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundAutoConverterNode.h"
#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDataTypeRegistrationMacro.h"
#include "MetasoundDocumentBuilderRegistry.h"
#include "MetasoundDocumentInterface.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundEnum.h"
#include "MetasoundEnumConverterNode.h"
#include "MetasoundEnumRegistrationMacro.h"
#include "MetasoundFrontendNodeClassRegistry.h"
#include "MetasoundFrontendNodeUpdateTransform.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundFrontendTransform.h"
#include "MetasoundPrimitives.h"

// Covers the migration off the per-enum generated converter nodes.
//
// These have to live in editor automation rather than alongside the other frontend versioning
// tests in AudioUnitTests: that program builds with WITH_EDITORONLY_DATA=0, and the whole node
// update transform system is editor-only, so anything testing it there compiles to nothing.
#if WITH_EDITORONLY_DATA

#define LOCTEXT_NAMESPACE "MetasoundEnumConverterMigrationTests"

namespace Metasound
{
	// Values deliberately non-contiguous and non-zero-based, so a value that survives migration
	// cannot be confused with a default-constructed one.
	enum class EEnumMigrationTest : int32
	{
		Alpha = 3,
		Beta = 17,
		Gamma = 42
	};

	DECLARE_METASOUND_ENUM(EEnumMigrationTest, EEnumMigrationTest::Alpha, METASOUNDENGINETEST_API,
		FEnumMigrationTestType, FEnumMigrationTestTypeInfo, FEnumMigrationTestReadRef, FEnumMigrationTestWriteRef)

	DEFINE_METASOUND_ENUM_BEGIN(EEnumMigrationTest, FEnumMigrationTestType, "EnumMigrationTest")
		DEFINE_METASOUND_ENUM_ENTRY(EEnumMigrationTest::Alpha, "EnumMigrationTestAlpha", "Alpha", "EnumMigrationTestAlphaTT", "Alpha"),
		DEFINE_METASOUND_ENUM_ENTRY(EEnumMigrationTest::Beta,  "EnumMigrationTestBeta",  "Beta",  "EnumMigrationTestBetaTT",  "Beta"),
		DEFINE_METASOUND_ENUM_ENTRY(EEnumMigrationTest::Gamma, "EnumMigrationTestGamma", "Gamma", "EnumMigrationTestGammaTT", "Gamma")
	DEFINE_METASOUND_ENUM_END()
}

namespace Metasound::Test::EnumMigration
{
	// Stand-ins for the converter nodes that DEFINE_METASOUND_ENUM used to generate. Registered by
	// hand because TEnableAutoConverterNodeRegistration is now false for enums; TAutoConverterNode
	// itself is unchanged, so these are faithful down to the class name, version and the pin names
	// (which are the data type names - the reason the transform has to re-key connections).
	using FOldIntToEnumNode = TAutoConverterNode<int32, FEnumMigrationTestType>;
	using FOldEnumToIntNode = TAutoConverterNode<FEnumMigrationTestType, int32>;

	static Frontend::FModuleInfo GetTestModuleInfo()
	{
		return Frontend::FModuleInfo{ TEXT("Metasound"), TEXT("MetasoundEngineTest") };
	}

	bool RegisterLegacyConverterNodes()
	{
		const Frontend::FModuleInfo ModuleInfo = GetTestModuleInfo();
		const bool bIntToEnum = Frontend::RegisterNode<FOldIntToEnumNode>(FOldIntToEnumNode::GetAutoConverterNodeMetadata(), ModuleInfo);
		const bool bEnumToInt = Frontend::RegisterNode<FOldEnumToIntNode>(FOldEnumToIntNode::GetAutoConverterNodeMetadata(), ModuleInfo);
		return bIntToEnum && bEnumToInt;
	}

	void UnregisterLegacyConverterNodes()
	{
		const Frontend::FModuleInfo ModuleInfo = GetTestModuleInfo();
		Frontend::UnregisterNode(FOldIntToEnumNode::GetAutoConverterNodeMetadata(), ModuleInfo);
		Frontend::UnregisterNode(FOldEnumToIntNode::GetAutoConverterNodeMetadata(), ModuleInfo);
	}

	FName GetEnumTypeName()
	{
		return GetMetasoundDataTypeName<FEnumMigrationTestType>();
	}

	FName GetInt32TypeName()
	{
		return GetMetasoundDataTypeName<int32>();
	}

	// Submitted pre-conversion (CL 57764599) while the generated converters still existed. It cannot
	// be regenerated now that they are gone, which is also why it must never be resaved: autoupdate
	// rewrites it on load and it silently stops testing anything.
	const TCHAR* GymAssetPath = TEXT("/Game/Audio/MetaSounds/MP_OldEnumTypes_DontResave");

	/** Counts nodes still referencing one of the generated per-enum converter classes. */
	int32 CountGeneratedEnumConverterNodes(const FMetaSoundFrontendDocumentBuilder& InBuilder)
	{
		int32 Count = 0;
		const FMetasoundFrontendGraph& Graph = InBuilder.FindConstBuildGraphChecked();
		for (const FMetasoundFrontendNode& Node : Graph.Nodes)
		{
			if (const FMetasoundFrontendClass* Class = InBuilder.FindDependency(Node.ClassID))
			{
				const FMetasoundFrontendClassName& ClassName = Class->Metadata.GetClassName();
				const bool bIsConvert = ClassName.Namespace == FName("Convert");
				const bool bMentionsEnum = ClassName.Name.ToString().StartsWith(TEXT("Enum:"))
					|| ClassName.Variant.ToString().StartsWith(TEXT("Enum:"));
				if (bIsConvert && bMentionsEnum)
				{
					++Count;
				}
			}
		}
		return Count;
	}
}

TEST_CLASS_WITH_TAGS(
	MetasoundEnumConverterMigrationTests,
	"Audio.Metasound.Builder.EnumConverterMigration",
	"[MustPass]")
{
	bool bLegacyNodesRegistered = false;

	// Recorded by the gym test so teardown runs even when an assertion bails out early.
	bool bGymBuilderOpen = false;
	FMetasoundFrontendClassName GymClassName;
	TWeakObjectPtr<UObject> GymAsset;

	BEFORE_EACH()
	{
		bLegacyNodesRegistered = Metasound::Test::EnumMigration::RegisterLegacyConverterNodes();
	}

	AFTER_EACH()
	{
		using namespace Metasound::Frontend;

		// The gym test migrates the real asset in memory. Leaving the builder registered keeps the
		// migrated document live, and leaving the package dirty invites a stray save from baking
		// the migration into MP_OldEnumTypes_DontResave - which destroys the fixture permanently.
		if (bGymBuilderOpen)
		{
			IDocumentBuilderRegistry::GetChecked().FinishBuilding(GymClassName, /*bForceUnregisterNodeClass=*/true);
			bGymBuilderOpen = false;
		}

		if (const UObject* Gym = GymAsset.Get())
		{
			if (UPackage* Package = Gym->GetPackage())
			{
				Package->SetDirtyFlag(false);
			}
		}
		GymAsset.Reset();

		Metasound::Test::EnumMigration::UnregisterLegacyConverterNodes();
	}

	// Enum:Foo -> Int32 becomes the generic Enum To Int, reached through the real autoupdate entry
	// point. The new node reads through FEnumBase, so the upstream connection survives on
	// castability alone; only the pin rename is in play.
	TEST_METHOD(EnumToIntMigrationPreservesPinsAndClass)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::EnumMigration;

		ASSERT_THAT(IsTrue(bLegacyNodesRegistered, TEXT("Legacy converter nodes registered in BEFORE_EACH")));

		EMetaSoundBuilderResult BuilderResult = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder("EnumToIntMigration", BuilderResult);
		ASSERT_THAT(IsTrue(PatchBuilder != nullptr && BuilderResult == EMetaSoundBuilderResult::Succeeded, TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder->GetBuilder();

		const FNodeClassRegistryKey OldKey = AutoConverterNodePrivate::CreateAutoConverterNodeClassRegistryKey(GetEnumTypeName(), GetInt32TypeName());
		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(OldKey.ClassName, OldKey.Version.Major);
		ASSERT_THAT(IsNotNull(Node));
		const FGuid NodeID = Node->GetID();

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		FAutoUpdateRootGraph(FString(TEXT("EnumMigrationTest")), true).Transform(Builder);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		const FMetasoundFrontendNode* NewNode = Builder.FindNode(NodeID);
		ASSERT_THAT(IsNotNull(NewNode));
		const FMetasoundFrontendClass* NewClass = Builder.FindDependency(NewNode->ClassID);
		ASSERT_THAT(IsNotNull(NewClass));
		ASSERT_THAT(AreEqual(NewClass->Metadata.GetClassName(), EnumConversion::GetEnumToIntNodeClassKey().ClassName));

		// The generated converter named its pins after the data types; the generic node does not.
		ASSERT_THAT(IsNotNull(Builder.FindNodeInput(NodeID, EnumConversion::GetInputVertexName())));
		ASSERT_THAT(IsNotNull(Builder.FindNodeOutput(NodeID, EnumConversion::GetOutputVertexName())));
	}

	// Int32 -> Enum:Foo becomes the generic Enum From Int, which has no fixed output type: the
	// concrete enum has to arrive as node configuration, and the interface has to be regenerated
	// from it or a downstream connection to a concrete enum pin could never be revalidated.
	TEST_METHOD(IntToEnumMigrationSetsConfigurationAndRetypesOutput)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::EnumMigration;

		ASSERT_THAT(IsTrue(bLegacyNodesRegistered, TEXT("Legacy converter nodes registered in BEFORE_EACH")));

		EMetaSoundBuilderResult BuilderResult = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder("IntToEnumMigration", BuilderResult);
		ASSERT_THAT(IsTrue(PatchBuilder != nullptr && BuilderResult == EMetaSoundBuilderResult::Succeeded, TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder->GetBuilder();

		const FNodeClassRegistryKey OldKey = AutoConverterNodePrivate::CreateAutoConverterNodeClassRegistryKey(GetInt32TypeName(), GetEnumTypeName());
		const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(OldKey.ClassName, OldKey.Version.Major);
		ASSERT_THAT(IsNotNull(Node));
		const FGuid NodeID = Node->GetID();

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		FAutoUpdateRootGraph(FString(TEXT("EnumMigrationTest")), true).Transform(Builder);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		const FMetasoundFrontendNode* NewNode = Builder.FindNode(NodeID);
		ASSERT_THAT(IsNotNull(NewNode));
		const FMetasoundFrontendClass* NewClass = Builder.FindDependency(NewNode->ClassID);
		ASSERT_THAT(IsNotNull(NewClass));
		ASSERT_THAT(AreEqual(NewClass->Metadata.GetClassName(), EnumConversion::GetIntToEnumNodeClassKey().ClassName));

		// Through the const overload: the non-const one returns an owning TInstancedStruct, and a
		// view of that temporary dangles before the assert below reads it.
		const TConstStructView<FMetaSoundFrontendNodeConfiguration> Configuration = AsConst(Builder).FindNodeConfiguration(NodeID);
		const FMetasoundEnumConversion* EnumConfiguration = Configuration.GetPtr<const FMetasoundEnumConversion>();
		ASSERT_THAT(IsNotNull(EnumConfiguration));
		ASSERT_THAT(AreEqual(EnumConfiguration->EnumType, GetEnumTypeName()));

		const FMetasoundFrontendVertex* NewOutput = Builder.FindNodeOutput(NodeID, EnumConversion::GetOutputVertexName());
		ASSERT_THAT(IsNotNull(NewOutput));
		ASSERT_THAT(AreEqual(NewOutput->TypeName, GetEnumTypeName()));
	}

	// Driven the way cook drives it: FAutoUpdateRootGraph on a document builder. A plain load will
	// not do it - PostLoad only registers the graph when an editor graph exists, i.e. once the asset
	// has been opened in the MetaSound editor.
	TEST_METHOD(GymAssetMigratesOffGeneratedConverters)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::EnumMigration;

		UObject* Gym = LoadObject<UObject>(nullptr, GymAssetPath);
		ASSERT_THAT(IsNotNull(Gym, TEXT("Pre-conversion gym asset is present")));

		TScriptInterface<IMetaSoundDocumentInterface> DocInterface(Gym);
		ASSERT_THAT(IsTrue(DocInterface != nullptr, TEXT("Gym asset implements IMetaSoundDocumentInterface")));

		FMetaSoundFrontendDocumentBuilder& Builder = IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(DocInterface);

		GymAsset = Gym;
		GymClassName = Builder.GetConstDocumentChecked().RootGraph.Metadata.GetClassName();
		bGymBuilderOpen = true;

		// Guards the fixture itself. If someone opens and saves the gym, autoupdate bakes the
		// migration in and this drops to zero - at which point the asset proves nothing and needs
		// restoring from CL 57764599 rather than the test being "fixed".
		const int32 BeforeCount = CountGeneratedEnumConverterNodes(Builder);
		ASSERT_THAT(IsTrue(BeforeCount > 0, TEXT("Gym still contains generated converter nodes (has it been resaved?)")));

		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		constexpr bool bLogWarningOnDroppedConnection = true;
		FAutoUpdateRootGraph AutoUpdate(FString(TEXT("EnumConversionGym")), bLogWarningOnDroppedConnection);
		const bool bDidUpdate = AutoUpdate.Transform(Builder);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS

		ASSERT_THAT(IsTrue(bDidUpdate, TEXT("Autoupdate reported changes")));
		ASSERT_THAT(AreEqual(CountGeneratedEnumConverterNodes(Builder), 0));

		// Every graph output must still be driven; a dropped connection is the failure mode that
		// matters, and it is silent unless something checks for it.
		for (const FMetasoundFrontendClassOutput& Output : Builder.GetConstDocumentChecked().RootGraph.GetDefaultInterface().Outputs)
		{
			const FMetasoundFrontendNode* OutputNode = Builder.FindGraphOutputNode(Output.Name);
			ASSERT_THAT(IsNotNull(OutputNode));
			ASSERT_THAT(IsTrue(OutputNode->Interface.Inputs.Num() > 0, TEXT("Graph output node has an input vertex")));
			ASSERT_THAT(IsNotNull(
				Builder.FindNodeOutputConnectedToNodeInput(OutputNode->GetID(), OutputNode->Interface.Inputs[0].VertexID),
				*FString::Printf(TEXT("Graph output '%s' still connected after migration"), *Output.Name.ToString())));
		}
	}
};

#undef LOCTEXT_NAMESPACE

#endif // WITH_EDITORONLY_DATA
#endif // WITH_DEV_AUTOMATION_TESTS
