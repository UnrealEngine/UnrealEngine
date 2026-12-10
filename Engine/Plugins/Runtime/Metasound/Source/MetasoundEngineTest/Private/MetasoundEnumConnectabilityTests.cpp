// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"

#include "MetasoundBuilderSubsystem.h"
#include "MetasoundEnum.h"
#include "MetasoundEnumConverterNode.h"
#include "MetasoundEnumRegistrationMacro.h"
#include "MetasoundFrontend.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendRegistryKey.h"
#include "MetasoundPrimitives.h"

// Pins down which edges the document builder accepts between the polymorphic "Enum" base, concrete
// enums and the types the shared enum converters reach. This is the answer the editor schema acts
// on: Yes connects directly, YesWithConverterNode inserts the front candidate, No refuses.

#define LOCTEXT_NAMESPACE "MetasoundEnumConnectabilityTests"

namespace Metasound
{
	// Two unrelated concrete enums, so sibling-to-sibling casts can be checked.
	enum class EEnumConnectabilityTestA : int32
	{
		First = 1,
		Second = 2
	};

	enum class EEnumConnectabilityTestB : int32
	{
		Third = 3,
		Fourth = 4
	};

	DECLARE_METASOUND_ENUM(EEnumConnectabilityTestA, EEnumConnectabilityTestA::First, METASOUNDENGINETEST_API,
		FEnumConnectabilityTestAType, FEnumConnectabilityTestATypeInfo, FEnumConnectabilityTestAReadRef, FEnumConnectabilityTestAWriteRef)

	DEFINE_METASOUND_ENUM_BEGIN(EEnumConnectabilityTestA, FEnumConnectabilityTestAType, "EnumConnectabilityTestA")
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConnectabilityTestA::First,  "EnumConnectabilityTestAFirst",  "First",  "EnumConnectabilityTestAFirstTT",  "First"),
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConnectabilityTestA::Second, "EnumConnectabilityTestASecond", "Second", "EnumConnectabilityTestASecondTT", "Second")
	DEFINE_METASOUND_ENUM_END()

	DECLARE_METASOUND_ENUM(EEnumConnectabilityTestB, EEnumConnectabilityTestB::Third, METASOUNDENGINETEST_API,
		FEnumConnectabilityTestBType, FEnumConnectabilityTestBTypeInfo, FEnumConnectabilityTestBReadRef, FEnumConnectabilityTestBWriteRef)

	DEFINE_METASOUND_ENUM_BEGIN(EEnumConnectabilityTestB, FEnumConnectabilityTestBType, "EnumConnectabilityTestB")
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConnectabilityTestB::Third,  "EnumConnectabilityTestBThird",  "Third",  "EnumConnectabilityTestBThirdTT",  "Third"),
		DEFINE_METASOUND_ENUM_ENTRY(EEnumConnectabilityTestB::Fourth, "EnumConnectabilityTestBFourth", "Fourth", "EnumConnectabilityTestBFourthTT", "Fourth")
	DEFINE_METASOUND_ENUM_END()
}

namespace Metasound::Test::EnumConnectability
{
	using EConnectable = Frontend::FConnectability::EConnectable;
	using EReason = Frontend::FConnectability::EReason;

	const FName BuilderName = "EnumConnectabilityTestBuilder";

	struct FCase
	{
		// A constructor rather than an aggregate, so a row that leaves out the expected result fails
		// to compile instead of value-initializing it.
		FCase(const FName InFromType, const FName InToType, const EConnectable InExpected, const FMetasoundFrontendClassName& InExpectedConverter = { })
			: FromType(InFromType)
			, ToType(InToType)
			, Expected(InExpected)
			, ExpectedConverter(InExpectedConverter)
		{
		}

		FName FromType;
		FName ToType;
		EConnectable Expected;

		// Only checked for YesWithConverterNode: the class the editor would insert first.
		FMetasoundFrontendClassName ExpectedConverter;

		// Graph input / output declared as constructor members, giving that endpoint Value access.
		bool bFromIsConstructor = false;
		bool bToIsConstructor = false;
	};

	FCase ConstructorSource(FCase InCase)
	{
		InCase.bFromIsConstructor = true;
		return InCase;
	}

	FCase ConstructorSink(FCase InCase)
	{
		InCase.bToIsConstructor = true;
		return InCase;
	}

	const TCHAR* LexToString(const EConnectable InConnectable)
	{
		switch (InConnectable)
		{
			case EConnectable::Yes:                  return TEXT("Yes");
			case EConnectable::YesWithConverterNode: return TEXT("YesWithConverterNode");
			case EConnectable::No:
			default:                                 return TEXT("No");
		}
	}

	const TCHAR* LexToString(const EReason InReason)
	{
		switch (InReason)
		{
			case EReason::IncompatibleDataTypes:   return TEXT("IncompatibleDataTypes");
			case EReason::CausesLoop:              return TEXT("CausesLoop");
			case EReason::IncompatibleAccessTypes: return TEXT("IncompatibleAccessTypes");
			case EReason::None:
			default:                               return TEXT("None");
		}
	}
}

TEST_CLASS(MetasoundEnumConnectabilityTests, "Audio.Metasound.Frontend.EnumConnectability")
{
	AFTER_EACH()
	{
		UMetaSoundBuilderSubsystem::GetChecked().UnregisterBuilder(Metasound::Test::EnumConnectability::BuilderName);
	}

	// All cases share one patch, each on its own graph input -> graph output pair. Edges are only
	// queried, never added, so one case cannot influence another's answer.
	//
	// Setup failures abort; result mismatches do not, so a single run reports every wrong row.
	void RunCases(TConstArrayView<Metasound::Test::EnumConnectability::FCase> InCases)
	{
		using namespace Metasound;
		using namespace Metasound::Frontend;
		using namespace Metasound::Test::EnumConnectability;

		EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
		UMetaSoundPatchBuilder* PatchBuilder = UMetaSoundBuilderSubsystem::GetChecked().CreatePatchBuilder(BuilderName, Result);
		ASSERT_THAT(IsTrue(PatchBuilder != nullptr && Result == EMetaSoundBuilderResult::Succeeded, TEXT("CreatePatchBuilder succeeded")));
		FMetaSoundFrontendDocumentBuilder& Builder = PatchBuilder->GetBuilder();

		auto GetAccessType = [](const bool bIsConstructor)
		{
			return bIsConstructor ? EMetasoundFrontendVertexAccessType::Value : EMetasoundFrontendVertexAccessType::Reference;
		};

		for (int32 Index = 0; Index < InCases.Num(); ++Index)
		{
			const FCase& Case = InCases[Index];
			const FString Label = FString::Printf(TEXT("%s%s -> %s%s"),
				Case.bFromIsConstructor ? TEXT("(constructor) ") : TEXT(""), *Case.FromType.ToString(),
				Case.bToIsConstructor ? TEXT("(constructor) ") : TEXT(""), *Case.ToType.ToString());

			ASSERT_THAT(IsTrue(Case.Expected != EConnectable::YesWithConverterNode || !Case.ExpectedConverter.Name.IsNone(),
				*FString::Printf(TEXT("%s: converter case names its expected converter"), *Label)));

			FMetasoundFrontendClassInput ClassInput;
			ClassInput.Name = *FString::Printf(TEXT("In_%d"), Index);
			ClassInput.TypeName = Case.FromType;
			ClassInput.NodeID = FGuid::NewGuid();
			ClassInput.VertexID = FGuid::NewGuid();
			ClassInput.AccessType = GetAccessType(Case.bFromIsConstructor);
			const FMetasoundFrontendNode* InputNode = Builder.AddGraphInput(ClassInput);
			if (!InputNode || InputNode->Interface.Outputs.IsEmpty())
			{
				Assert.Fail(FString::Printf(TEXT("Graph input added: %s"), *Label));
				return;
			}

			FMetasoundFrontendClassOutput ClassOutput;
			ClassOutput.Name = *FString::Printf(TEXT("Out_%d"), Index);
			ClassOutput.TypeName = Case.ToType;
			ClassOutput.NodeID = FGuid::NewGuid();
			ClassOutput.VertexID = FGuid::NewGuid();
			ClassOutput.AccessType = GetAccessType(Case.bToIsConstructor);
			const FMetasoundFrontendNode* OutputNode = Builder.AddGraphOutput(ClassOutput);
			if (!OutputNode || OutputNode->Interface.Inputs.IsEmpty())
			{
				Assert.Fail(FString::Printf(TEXT("Graph output added: %s"), *Label));
				return;
			}

			const FMetasoundFrontendEdge Edge
			{
				InputNode->GetID(),
				InputNode->Interface.Outputs[0].VertexID,
				OutputNode->GetID(),
				OutputNode->Interface.Inputs[0].VertexID
			};
			const FConnectability Connectability = Builder.GetConnectability(Edge);

			if (!Assert.IsTrue(Connectability.Connectable == Case.Expected, *FString::Printf(TEXT("%s: expected %s, got %s (reason %s)"),
				*Label, LexToString(Case.Expected), LexToString(Connectability.Connectable), LexToString(Connectability.Reason))))
			{
				continue;
			}

			if (Case.Expected == EConnectable::No)
			{
				// Refused for the reason the row is about. A Reference source into a Value sink is an
				// access refusal; anything else is a type refusal. Type mismatches currently report None
				// rather than IncompatibleDataTypes, so those rows only rule out the other reasons.
				const bool bExpectAccessRefusal = Case.bToIsConstructor && !Case.bFromIsConstructor;
				const bool bReasonMatches = bExpectAccessRefusal
					? Connectability.Reason == EReason::IncompatibleAccessTypes
					: Connectability.Reason != EReason::IncompatibleAccessTypes && Connectability.Reason != EReason::CausesLoop;
				if (!Assert.IsTrue(bReasonMatches, *FString::Printf(TEXT("%s: expected refusal for %s, got reason %s"),
					*Label, bExpectAccessRefusal ? TEXT("access types") : TEXT("data types"), LexToString(Connectability.Reason))))
				{
					continue;
				}
			}
			else if (Case.Expected == EConnectable::YesWithConverterNode)
			{
				// YesWithConverterNode guarantees at least one candidate.
				const auto& Converters = Connectability.PossibleConverterNodeClasses;
				const FMetasoundFrontendClassName& Front = Converters[0].NodeKey.ClassName;
				if (!Assert.IsTrue(Front == Case.ExpectedConverter, *FString::Printf(TEXT("%s: expected converter '%s' first, got '%s'"),
					*Label, *Case.ExpectedConverter.ToString(), *Front.ToString())))
				{
					continue;
				}

				// Exactly one: a second candidate means a converter is registered twice, e.g. a per-enum
				// converter alongside the shared one, which checking only the front would miss.
				if (!Assert.IsTrue(Converters.Num() == 1, *FString::Printf(TEXT("%s: expected exactly one converter, got %d"), *Label, Converters.Num())))
				{
					continue;
				}
			}
		}
	}

	// Casts only run derived -> base. A base Enum carries no entries, so it must never feed a pin
	// that expects a specific enum, and siblings share nothing beyond the base.
	TEST_METHOD(DirectConnectionsFollowCastDirection)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConnectability;

		const FName BaseType = GetMetasoundDataTypeName<FEnumBase>();
		const FName AType = GetMetasoundDataTypeName<FEnumConnectabilityTestAType>();
		const FName BType = GetMetasoundDataTypeName<FEnumConnectabilityTestBType>();

		RunCases(
		{
			{ AType,    AType,    EConnectable::Yes },
			{ BaseType, BaseType, EConnectable::Yes },
			{ AType,    BaseType, EConnectable::Yes },
			{ BaseType, AType,    EConnectable::No  },
			{ AType,    BType,    EConnectable::No  },
		});
	}

	// The shared converters are registered once against the base, so the base and every concrete
	// enum must reach the same classes.
	TEST_METHOD(ConvertersReachBaseAndConcreteEnums)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConnectability;

		const FName BaseType = GetMetasoundDataTypeName<FEnumBase>();
		const FName AType = GetMetasoundDataTypeName<FEnumConnectabilityTestAType>();
		const FName Int32Type = GetMetasoundDataTypeName<int32>();
		const FName StringType = GetMetasoundDataTypeName<FString>();

		const FMetasoundFrontendClassName ToInt = EnumConversion::GetEnumToIntNodeClassKey().ClassName;
		const FMetasoundFrontendClassName ToStr = EnumConversion::GetEnumToStringNodeClassKey().ClassName;
		const FMetasoundFrontendClassName FromInt = EnumConversion::GetIntToEnumNodeClassKey().ClassName;

		RunCases(
		{
			{ BaseType,  Int32Type,  EConnectable::YesWithConverterNode, ToInt   },
			{ AType,     Int32Type,  EConnectable::YesWithConverterNode, ToInt   },
			{ BaseType,  StringType, EConnectable::YesWithConverterNode, ToStr   },
			{ AType,     StringType, EConnectable::YesWithConverterNode, ToStr   },
			{ Int32Type, AType,      EConnectable::YesWithConverterNode, FromInt },
			{ Int32Type, BaseType,   EConnectable::YesWithConverterNode, FromInt },
		});
	}

	// No converter chains: anything beyond Int32 and String needs two nodes, which the editor never
	// inserts. String -> Enum has no converter either; only Enum From Int produces an enum.
	TEST_METHOD(TypesOutsideTheConvertersAreRefused)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConnectability;

		const FName BaseType = GetMetasoundDataTypeName<FEnumBase>();
		const FName AType = GetMetasoundDataTypeName<FEnumConnectabilityTestAType>();

		RunCases(
		{
			{ AType,                               GetMetasoundDataTypeName<float>(), EConnectable::No },
			{ BaseType,                            GetMetasoundDataTypeName<float>(), EConnectable::No },
			{ AType,                               GetMetasoundDataTypeName<bool>(),  EConnectable::No },
			{ GetMetasoundDataTypeName<FString>(), AType,                             EConnectable::No },
			{ GetMetasoundDataTypeName<float>(),   AType,                             EConnectable::No },
		});
	}

	// A Value output can feed a Reference input, so a constructor enum still casts. The reverse never
	// connects: a per-block enum cannot feed a pin read once at construction, castable or not.
	TEST_METHOD(ConstructorEnumAccessTypes)
	{
		using namespace Metasound;
		using namespace Metasound::Test::EnumConnectability;

		const FName BaseType = GetMetasoundDataTypeName<FEnumBase>();
		const FName AType = GetMetasoundDataTypeName<FEnumConnectabilityTestAType>();

		RunCases(
		{
			ConstructorSource({ AType,    BaseType, EConnectable::Yes }),
			ConstructorSource({ BaseType, AType,    EConnectable::No  }),
			ConstructorSource(ConstructorSink({ AType, BaseType, EConnectable::Yes })),
			ConstructorSink({ AType, BaseType, EConnectable::No }),
			ConstructorSink({ AType, AType,    EConnectable::No }),
		});
	}
};

#undef LOCTEXT_NAMESPACE

#endif // WITH_DEV_AUTOMATION_TESTS
