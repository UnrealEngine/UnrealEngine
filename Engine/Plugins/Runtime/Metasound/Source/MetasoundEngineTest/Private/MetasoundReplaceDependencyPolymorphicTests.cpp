// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundDataFactory.h"
#include "MetasoundDataReference.h"
#include "MetasoundDataTypeRegistrationMacro.h"
#include "MetasoundExecutableOperator.h"
#include "MetasoundFacade.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendLiteral.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundNodeInterface.h"
#include "MetasoundNodeRegistrationMacro.h"
#include "MetasoundPolymorphic.h"
#include "MetasoundVertex.h"

// These regression tests exercise the editor-only connection-maintenance and node-interface-update
// paths for polymorphic (castable) vertex retypes.
#if WITH_EDITORONLY_DATA

// The data types and their registration must live directly in the Metasound namespace: the
// DECLARE_/REGISTER_METASOUND_* macros define template specializations (TDataReferenceTypeInfo,
// TPolymorphicTraits, ...) in Metasound, which cannot be defined from a nested namespace.
namespace Metasound
{
	// Two dedicated fake data types in a polymorphic chain (FPolyTestDecimal IS-A FPolyTestInteger),
	// with DISTINCT preferred literal types (Float vs Integer). 
	struct FPolyTestInteger
	{
		FName TypeName;
		const void* TypeId = nullptr;
		int32 IntValue = 0;

		// Required so data references to the type resolve (CHasPolymorphicTypeFunctions).
		const FName& GetDataTypeName() const { return TypeName; }
		const void* GetDataTypeId() const { return TypeId; }

		// static const (not constexpr) so each type gets a distinct address.
		static const uint8 Token;

		// Identity ctor for derived types to set their own name/id.
		FPolyTestInteger(const FName InTypeName, const void* InTypeId)
			: TypeName(InTypeName)
			, TypeId(InTypeId)
		{
		}
		// Literal ctor (preferred literal type Integer).
		explicit FPolyTestInteger(const FOperatorSettings&, int32 InValue = 0)
			: TypeName(TEXT("PolyTestInteger"))
			, TypeId(&Token)
			, IntValue(InValue)
		{
		}
		virtual ~FPolyTestInteger() = default;
	};

	struct FPolyTestDecimal : FPolyTestInteger
	{
		float FloatValue = 0.0f;
		static const uint8 DecimalToken;

		// Literal ctor (preferred literal type Float).
		explicit FPolyTestDecimal(const FOperatorSettings&, float InValue = 0.0f)
			: FPolyTestInteger(TEXT("PolyTestDecimal"), &DecimalToken)
			, FloatValue(InValue)
		{
		}
		virtual ~FPolyTestDecimal() override = default;
	};

	const uint8 FPolyTestInteger::Token = 0;
	const uint8 FPolyTestDecimal::DecimalToken = 1;

	template<> struct TEnableAutoArrayTypeRegistration<FPolyTestInteger> { static constexpr bool Value = false; };
	template<> struct TEnableAutoArrayTypeRegistration<FPolyTestDecimal> { static constexpr bool Value = false; };

	DECLARE_METASOUND_POLY_TYPE(FPolyTestInteger, void, false);
	DECLARE_METASOUND_DATA_REFERENCE_TYPES_NO_ALIASES(FPolyTestInteger, METASOUNDENGINETEST_API);
	REGISTER_METASOUND_DATATYPE(FPolyTestInteger, "PolyTestInteger", Metasound::ELiteralType::Integer);

	DECLARE_METASOUND_POLY_TYPE(FPolyTestDecimal, FPolyTestInteger, false);
	DECLARE_METASOUND_DATA_REFERENCE_TYPES_NO_ALIASES(FPolyTestDecimal, METASOUNDENGINETEST_API);
	REGISTER_METASOUND_DATATYPE(FPolyTestDecimal, "PolyTestDecimal", Metasound::ELiteralType::Float);
}

namespace Metasound::Test::PolyConnection
{
	// Register the poly relationship so IsCastable(Decimal -> Integer) holds.
	const bool bRegisteredPolyTypes = []() -> bool
	{
		REGISTER_METASOUND_POLY_TYPE(FPolyTestInteger);
		REGISTER_METASOUND_POLY_TYPE(FPolyTestDecimal);
		return true;
	}();

	static const FName ConsumerNamespace = "Test";
	static const FName ConsumerName = "PolyConnectionConsumer";
	static const FVertexName ValueInputName = "Value";
	static const FVertexName KeepInputName = "Keep";
	static const FVertexName PassthroughOutputName = "Out";

	// A do-nothing node whose "Value" input data type differs between major versions
	// (V1 = Decimal, V2 = Integer; Decimal is castable to Integer), plus a "Keep" input whose
	// Integer type is unchanged.
	template <int32 MajorVersion>
	class TConsumerOperator : public FNoOpOperator
	{
	public:
		static const FNodeClassMetadata& GetNodeInfo()
		{
			auto Create = []() -> FNodeClassMetadata
			{
				const FName ValueType = (MajorVersion == 1)
					? GetMetasoundDataTypeName<FPolyTestDecimal>()
					: GetMetasoundDataTypeName<FPolyTestInteger>();
				const FName IntegerType = GetMetasoundDataTypeName<FPolyTestInteger>();

				FInputVertexInterface Inputs;
				Inputs.Add(FInputDataVertex(ValueInputName, ValueType, FDataVertexMetadata{ INVTEXT("Value") }));
				Inputs.Add(FInputDataVertex(KeepInputName, IntegerType, FDataVertexMetadata{ INVTEXT("Keep") }));

				FOutputVertexInterface Outputs;
				Outputs.Add(FOutputDataVertex(PassthroughOutputName, IntegerType, FDataVertexMetadata{ INVTEXT("Out") }, EVertexAccessType::Reference));

				return FNodeClassMetadata
				{
					FNodeClassName { ConsumerNamespace, ConsumerName, "" },
					MajorVersion,
					0, // Minor version
					INVTEXT("Poly Connection Consumer"),
					INVTEXT("Test node whose input data type changes between versions"),
					{ }, // Author
					{ }, // Prompt if missing
					FVertexInterface(MoveTemp(Inputs), MoveTemp(Outputs)),
					{ }, // Category
					{ }, // Keywords
					FNodeDisplayStyle()
				};
			};

			static const FNodeClassMetadata Info = Create();
			return Info;
		}

		static TUniquePtr<IOperator> CreateOperator(const FBuildOperatorParams&, FBuildResults&)
		{
			return MakeUnique<TConsumerOperator>();
		}
	};

	using FConsumerNodeV1 = TNodeFacade<TConsumerOperator<1>>;
	using FConsumerNodeV2 = TNodeFacade<TConsumerOperator<2>>;

	// Register the consumer nodes manually (scoped to the test's BEFORE_EACH/AFTER_EACH below)
	// rather than via METASOUND_REGISTER_NODE. A macro registration would enroll them in the global
	// AutomatedNodeTest sweep, which they cannot pass: TConsumerOperator is an FNoOpOperator with no
	// BindInputs override, so the sweep's Bind check fails with "Input vertex does not bind supplied
	// input data". Mirrors the manual-registration idiom used for the config node in
	// MetaSoundPolyTestNode.cpp.
	bool RegisterTestNodes()
	{
		const Frontend::FModuleInfo ModuleInfo{ TEXT("Metasound"), TEXT("MetasoundEngineTest") };
		const bool bRegisteredV1 = Frontend::RegisterNode<FConsumerNodeV1>(TConsumerOperator<1>::GetNodeInfo(), ModuleInfo);
		const bool bRegisteredV2 = Frontend::RegisterNode<FConsumerNodeV2>(TConsumerOperator<2>::GetNodeInfo(), ModuleInfo);
		return bRegisteredV1 && bRegisteredV2;
	}

	void UnregisterTestNodes()
	{
		const Frontend::FModuleInfo ModuleInfo{ TEXT("Metasound"), TEXT("MetasoundEngineTest") };
		Frontend::UnregisterNode(TConsumerOperator<1>::GetNodeInfo(), ModuleInfo);
		Frontend::UnregisterNode(TConsumerOperator<2>::GetNodeInfo(), ModuleInfo);
	}
}


TEST_CLASS_WITH_TAGS(
	MetasoundReplaceDependencyPolymorphicTests,
	"Audio.Metasound.Builder.ReplaceDependencyPolymorphic",
	"[MustPass]")
{
	bool bTestNodesRegistered = false;

	BEFORE_EACH()
	{
		bTestNodesRegistered = Metasound::Test::PolyConnection::RegisterTestNodes();
	}

	AFTER_EACH()
	{
		Metasound::Test::PolyConnection::UnregisterTestNodes();
	}

	// Updating a node to a new class version preserves an existing connection when the source data
	// type is polymorphically castable to the new data type.
	TEST_METHOD(MaintainsPolymorphicConnection)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::PolyConnection;

		ASSERT_THAT(IsTrue(bTestNodesRegistered, TEXT("Consumer nodes registered in BEFORE_EACH")));

		const FName DecimalType = GetMetasoundDataTypeName<FPolyTestDecimal>();

		EMetaSoundBuilderResult BuilderResult = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder("PolyConnTestBuilder", BuilderResult);
		ASSERT_THAT(IsTrue(PatchBuilder != nullptr && BuilderResult == EMetaSoundBuilderResult::Succeeded, TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder->GetBuilder();

		// Source of the connection: a Decimal graph input.
		FMetasoundFrontendClassInput DecimalInput;
		DecimalInput.Name = "In";
		DecimalInput.TypeName = DecimalType;
		DecimalInput.NodeID = FGuid::NewGuid();
		DecimalInput.VertexID = FGuid::NewGuid();
		DecimalInput.AccessType = EMetasoundFrontendVertexAccessType::Reference;

		const FMetasoundFrontendNode* InputNode = Builder.AddGraphInput(DecimalInput);
		ASSERT_THAT(IsNotNull(InputNode));
		ASSERT_THAT(IsTrue(InputNode->Interface.Outputs.Num() > 0, TEXT("Graph input node exposes an output")));

		// Add the consumer node at V1 (Decimal "Value" input).
		const FMetasoundFrontendClassName ConsumerClassName(ConsumerNamespace, ConsumerName, "");
		const FMetasoundFrontendNode* ConsumerNode = Builder.AddNodeByClassName(ConsumerClassName, 1);
		ASSERT_THAT(IsNotNull(ConsumerNode));
		const FGuid ConsumerNodeID = ConsumerNode->GetID();

		const FMetasoundFrontendVertex* ValueVertex = Builder.FindNodeInput(ConsumerNodeID, ValueInputName);
		ASSERT_THAT(IsNotNull(ValueVertex));

		// Connect Decimal graph-input output -> Decimal consumer input (valid, exact).
		FMetasoundFrontendEdge Edge;
		Edge.FromNodeID = InputNode->GetID();
		Edge.FromVertexID = InputNode->Interface.Outputs[0].VertexID;
		Edge.ToNodeID = ConsumerNodeID;
		Edge.ToVertexID = ValueVertex->VertexID;

		ASSERT_THAT(IsTrue(Builder.CanAddEdge(Edge), TEXT("Edge from Decimal output to Decimal input is valid")));
		Builder.AddEdge(FMetasoundFrontendEdge(Edge));
		ASSERT_THAT(IsTrue(Builder.ContainsEdge(Edge), TEXT("Edge present before replacement")));

		// Update the consumer to V2 ("Value" retypes Decimal -> Integer; Decimal is castable to Integer).
		const FNodeClassRegistryKey OldKey(EMetasoundFrontendClassType::External, ConsumerClassName, 1, 0);
		const FNodeClassRegistryKey NewKey(EMetasoundFrontendClassType::External, ConsumerClassName, 2, 0);

		TArray<FVertexNameAndType> DisconnectedInputs;
		TArray<FVertexNameAndType> DisconnectedOutputs;
		ASSERT_THAT(IsTrue(Builder.ReplaceDependency(OldKey, NewKey, &DisconnectedInputs, &DisconnectedOutputs), TEXT("ReplaceDependency reported success")));

		// The consumer node keeps its NodeID; its "Value" input is now Integer.
		const FMetasoundFrontendVertex* NewValueVertex = Builder.FindNodeInput(ConsumerNodeID, ValueInputName);
		ASSERT_THAT(IsNotNull(NewValueVertex));

		// The source (Decimal) is castable to the new input type (Integer), so the
		// connection must survive the version update. 
		const FMetasoundFrontendVertex* ConnectedOutput = Builder.FindNodeOutputConnectedToNodeInput(ConsumerNodeID, NewValueVertex->VertexID);
		ASSERT_THAT(IsNotNull(ConnectedOutput));
		ASSERT_THAT(AreEqual(DisconnectedInputs.Num(), 0));
	}

	// When a node version update retypes an input, a cached default literal
	// is carried forward only if it is the new data type's preferred literal type. 
	TEST_METHOD(DefaultLiteralTypeGate)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::PolyConnection;

		ASSERT_THAT(IsTrue(bTestNodesRegistered, TEXT("Consumer nodes registered in BEFORE_EACH")));

		EMetaSoundBuilderResult BuilderResult = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder("PolyLiteralGateTestBuilder", BuilderResult);
		ASSERT_THAT(IsTrue(PatchBuilder != nullptr && BuilderResult == EMetaSoundBuilderResult::Succeeded, TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder->GetBuilder();

		const FMetasoundFrontendClassName ConsumerClassName(ConsumerNamespace, ConsumerName, "");
		const FMetasoundFrontendNode* ConsumerNode = Builder.AddNodeByClassName(ConsumerClassName, 1);
		ASSERT_THAT(IsNotNull(ConsumerNode));
		const FGuid ConsumerNodeID = ConsumerNode->GetID();

		// Set a default literal on "Value" (Decimal in V1, preferred Float) and on "Keep"
		// (Integer, unchanged across versions, preferred Integer).
		const FMetasoundFrontendVertex* ValueVertexV1 = Builder.FindNodeInput(ConsumerNodeID, ValueInputName);
		const FMetasoundFrontendVertex* KeepVertex = Builder.FindNodeInput(ConsumerNodeID, KeepInputName);
		ASSERT_THAT(IsNotNull(ValueVertexV1));
		ASSERT_THAT(IsNotNull(KeepVertex));

		FMetasoundFrontendLiteral FloatLiteral;
		FloatLiteral.Set(0.5f);
		Builder.SetNodeInputDefault(ConsumerNodeID, ValueVertexV1->VertexID, FloatLiteral);

		FMetasoundFrontendLiteral IntLiteral;
		IntLiteral.Set(static_cast<int32>(42));
		Builder.SetNodeInputDefault(ConsumerNodeID, KeepVertex->VertexID, IntLiteral);

		// Update V1 -> V2: "Value" changes Decimal -> Integer; "Keep" stays Integer.
		const FNodeClassRegistryKey OldKey(EMetasoundFrontendClassType::External, ConsumerClassName, 1, 0);
		const FNodeClassRegistryKey NewKey(EMetasoundFrontendClassType::External, ConsumerClassName, 2, 0);
		ASSERT_THAT(IsTrue(Builder.ReplaceDependency(OldKey, NewKey), TEXT("ReplaceDependency reported success")));

		// DROPPED: "Value" is now Integer (preferred literal type Integer). The cached Float literal is
		// not Integer's preferred type, so the stored default must be dropped (no silent coercion).
		const FMetasoundFrontendVertex* ValueVertexV2 = Builder.FindNodeInput(ConsumerNodeID, ValueInputName);
		ASSERT_THAT(IsNotNull(ValueVertexV2));
		const FMetasoundFrontendVertexLiteral* ValueDefault = Builder.FindNodeInputDefault(ConsumerNodeID, ValueVertexV2->VertexID);
		ASSERT_THAT(IsNull(ValueDefault));

		// "Keep" is unchanged Integer (preferred literal type Integer), so its default literal is
		// preserved across the version update.
		const FMetasoundFrontendVertex* KeepVertexV2 = Builder.FindNodeInput(ConsumerNodeID, KeepInputName);
		ASSERT_THAT(IsNotNull(KeepVertexV2));
		const FMetasoundFrontendVertexLiteral* KeepDefault = Builder.FindNodeInputDefault(ConsumerNodeID, KeepVertexV2->VertexID);
		ASSERT_THAT(IsNotNull(KeepDefault));
		FMetasoundFrontendLiteral ExpectedKeep;
		ExpectedKeep.Set(static_cast<int32>(42));
		ASSERT_THAT(IsTrue(KeepDefault->Value.IsEqual(ExpectedKeep), TEXT("'Keep' default value preserved as 42")));
	}

	// FMetasoundFrontendNodeInterface::Update keeps a retyped vertex in place — preserving its VertexID
	// so attached edges survive and reporting it as TypeChanged rather than Removed — while still
	// removing a vertex whose name is gone from the new class interface.
	TEST_METHOD(NodeInterfaceUpdateRetypePreservesVertex)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::PolyConnection;

		const FName IntegerType = GetMetasoundDataTypeName<FPolyTestInteger>();
		const FName DecimalType = GetMetasoundDataTypeName<FPolyTestDecimal>();

		// Node interface: output "Out" (Integer) plus a "Gone" output that the new class drops.
		const FGuid OutVertexID = FGuid::NewGuid();
		FMetasoundFrontendNodeInterface NodeInterface;
		{
			FMetasoundFrontendVertex OutVertex;
			OutVertex.Name = "Out";
			OutVertex.TypeName = IntegerType;
			OutVertex.VertexID = OutVertexID;
			NodeInterface.Outputs.Add(OutVertex);

			FMetasoundFrontendVertex GoneVertex;
			GoneVertex.Name = "Gone";
			GoneVertex.TypeName = IntegerType;
			GoneVertex.VertexID = FGuid::NewGuid();
			NodeInterface.Outputs.Add(GoneVertex);
		}

		// New class interface: "Out" retyped Integer -> Decimal; "Gone" no longer present.
		FMetasoundFrontendClassInterface ClassInterface;
		{
			FMetasoundFrontendClassOutput ClassOut;
			ClassOut.Name = "Out";
			ClassOut.TypeName = DecimalType;
			ClassOut.VertexID = FGuid::NewGuid(); // class vertex id intentionally differs from the node's
			ClassInterface.Outputs.Add(ClassOut);
		}

		// Record which output vertices were reported as retyped vs removed (inputs unused here).
		TArray<FName> RetypedOutputNames;
		TArray<FName> RemovedOutputNames;
		auto NoOp = [](const FMetasoundFrontendVertex&) {};
		auto RecordRemovedOutput = [&RemovedOutputNames](const FMetasoundFrontendVertex& InVertex) { RemovedOutputNames.Add(InVertex.Name); };
		auto RecordRetypedOutput = [&RetypedOutputNames](const FMetasoundFrontendVertex& InVertex) { RetypedOutputNames.Add(InVertex.Name); };

		// Update(ClassInterface, OnInputRemoved, OnOutputRemoved, OnInputTypeChanged, OnOutputTypeChanged)
		PRAGMA_DISABLE_INTERNAL_WARNINGS
		NodeInterface.Update(ClassInterface, NoOp, RecordRemovedOutput, NoOp, RecordRetypedOutput);
		PRAGMA_ENABLE_INTERNAL_WARNINGS

		// "Out" kept in place: same VertexID (edges survive), retyped to Decimal, reported as TypeChanged.
		const FMetasoundFrontendVertex* OutAfter = NodeInterface.Outputs.FindByPredicate(
			[](const FMetasoundFrontendVertex& InVertex) { return InVertex.Name == FName("Out"); });
		ASSERT_THAT(IsNotNull(OutAfter));
		ASSERT_THAT(AreEqual(OutAfter->VertexID, OutVertexID));
		ASSERT_THAT(AreEqual(OutAfter->TypeName, DecimalType));
		ASSERT_THAT(IsTrue(RetypedOutputNames.Contains(FName("Out")), TEXT("Retyped 'Out' is reported as TypeChanged")));
		ASSERT_THAT(IsTrue(!RemovedOutputNames.Contains(FName("Out")), TEXT("Retyped 'Out' is NOT reported as Removed")));

		// "Gone" (name absent from the new class) is removed and reported as Removed.
		ASSERT_THAT(IsTrue(RemovedOutputNames.Contains(FName("Gone")), TEXT("Removed 'Gone' is reported as Removed")));
		const FMetasoundFrontendVertex* GoneAfter = NodeInterface.Outputs.FindByPredicate(
			[](const FMetasoundFrontendVertex& InVertex) { return InVertex.Name == FName("Gone"); });
		ASSERT_THAT(IsNull(GoneAfter));
	}
};

#endif // WITH_EDITORONLY_DATA
#endif // WITH_DEV_AUTOMATION_TESTS
