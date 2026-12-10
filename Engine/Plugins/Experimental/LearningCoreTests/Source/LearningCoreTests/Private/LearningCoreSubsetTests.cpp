// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LearningCoreSubsetTests.h"

#include "Dom/JsonObject.h"
#include "LearningAction.h"
#include "LearningObservation.h"
#include "LearningTrainer.h"
#include "ModularTest.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LearningCoreSubsetTests)

IMPLEMENT_MODULE(FDefaultModuleImpl, LearningCoreTests)

namespace UE::Learning::SubsetTests
{
	// A continuous leaf whose values all differ from every other leaf's, so a misplaced index reads a wrong value
	struct FTestLeaf
	{
		const TCHAR* Name = nullptr;
		int32 Num = 0;
		float Base = 0.0f;
	};

	static FString ToJsonString(const TSharedPtr<FJsonObject>& JsonObject)
	{
		// Written the same way the recorder writes schemas
		FString Json;
		FJsonSerializer::Serialize(JsonObject.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
		return Json;
	}

	static TArray<float> MakeValues(const FTestLeaf& Leaf, const float Offset = 0.0f)
	{
		TArray<float> Values;
		for (int32 Idx = 0; Idx < Leaf.Num; Idx++)
		{
			Values.Add(Leaf.Base + Offset + (float)Idx);
		}
		return Values;
	}

	static const FTestLeaf& FindLeaf(const TArrayView<const FTestLeaf> Leaves, const FName Name)
	{
		const FTestLeaf* Leaf = Leaves.FindByPredicate([Name](const FTestLeaf& Other) { return FName(Other.Name) == Name; });
		check(Leaf);
		return *Leaf;
	}

	// Projected recorded vector must equal the current vector entry by entry
	static void CheckProjectedVector(const FString& What, const TArray<float>& RecordedVector, const TArray<float>& CurrentVector, const TArray<int32>& Indices)
	{
		TEST_REQUIRE_EQUAL_INT(*FString::Printf(TEXT("%s: one index per entry of the current vector"), *What), Indices.Num(), CurrentVector.Num());

		for (int32 Idx = 0; Idx < Indices.Num(); Idx++)
		{
			TEST_REQUIRE_TRUE(*FString::Printf(TEXT("%s: index %d is inside the recorded vector"), *What, Idx), Indices[Idx] >= 0 && Indices[Idx] < RecordedVector.Num());
			TEST_REQUIRE_EQUAL_FLOAT(*FString::Printf(TEXT("%s: entry %d"), *What, Idx), RecordedVector[Indices[Idx]], CurrentVector[Idx]);
		}
	}

	// Observations

	struct FObservationBuild
	{
		Observation::FSchema Schema;
		Observation::FSchemaElement SchemaElement;
		Observation::FObject Object;
		Observation::FObjectElement ObjectElement;
	};

	// Builds the case with the recorded schema (bRecorded) or the current one, encoding the same values
	using FObservationBuilder = TFunctionRef<void(FObservationBuild& Build, bool bRecorded)>;

	static void AddObservationLeaves(
		TArray<Observation::FSchemaElement>& OutSchemaElements,
		TArray<Observation::FObjectElement>& OutObjectElements,
		FObservationBuild& Build,
		const TArrayView<const FTestLeaf> Leaves,
		const TArrayView<const FName> Names,
		const float Offset = 0.0f)
	{
		for (const FName Name : Names)
		{
			const FTestLeaf& Leaf = FindLeaf(Leaves, Name);
			const TArray<float> Values = MakeValues(Leaf, Offset);
			OutSchemaElements.Add(Build.Schema.CreateContinuous({ Leaf.Num }));
			OutObjectElements.Add(Build.Object.CreateContinuous({ Values }));
		}
	}

	static bool IsObservationCompatible(FObservationBuilder Builder)
	{
		FObservationBuild Recorded, Current;
		Builder(Recorded, true);
		Builder(Current, false);

		const FString RecordedJson = ToJsonString(Trainer::ConvertObservationSchemaToJSON(Recorded.Schema, Recorded.SchemaElement));
		return Trainer::IsObservationSchemaSubsetCompatible(RecordedJson, Current.Schema, Current.SchemaElement);
	}

	static void CheckObservationProjection(const FString& What, FObservationBuilder Builder)
	{
		FObservationBuild Recorded, Current;
		Builder(Recorded, true);
		Builder(Current, false);

		const FString RecordedJson = ToJsonString(Trainer::ConvertObservationSchemaToJSON(Recorded.Schema, Recorded.SchemaElement));
		TEST_REQUIRE_TRUE(*FString::Printf(TEXT("%s: recorded schema is subset compatible"), *What),
			Trainer::IsObservationSchemaSubsetCompatible(RecordedJson, Current.Schema, Current.SchemaElement));

		TArray<float> RecordedVector, CurrentVector;
		RecordedVector.SetNumZeroed(Recorded.Schema.GetObservationVectorSize(Recorded.SchemaElement));
		CurrentVector.SetNumZeroed(Current.Schema.GetObservationVectorSize(Current.SchemaElement));
		Observation::SetVectorFromObject(RecordedVector, Recorded.Schema, Recorded.SchemaElement, Recorded.Object, Recorded.ObjectElement);
		Observation::SetVectorFromObject(CurrentVector, Current.Schema, Current.SchemaElement, Current.Object, Current.ObjectElement);

		const TArray<int32> Indices = Trainer::ComputeObservationSchemaSubsetIndices(RecordedJson, Current.Schema, Current.SchemaElement);
		CheckProjectedVector(What, RecordedVector, CurrentVector, Indices);
	}

	// Actions

	struct FActionBuild
	{
		Action::FSchema Schema;
		Action::FSchemaElement SchemaElement;
		Action::FObject Object;
		Action::FObjectElement ObjectElement;
	};

	using FActionBuilder = TFunctionRef<void(FActionBuild& Build, bool bRecorded)>;

	static void AddActionLeaves(
		TArray<Action::FSchemaElement>& OutSchemaElements,
		TArray<Action::FObjectElement>& OutObjectElements,
		FActionBuild& Build,
		const TArrayView<const FTestLeaf> Leaves,
		const TArrayView<const FName> Names)
	{
		for (const FName Name : Names)
		{
			const FTestLeaf& Leaf = FindLeaf(Leaves, Name);
			const TArray<float> Values = MakeValues(Leaf);
			OutSchemaElements.Add(Build.Schema.CreateContinuous({ Leaf.Num }));
			OutObjectElements.Add(Build.Object.CreateContinuous({ Values }));
		}
	}

	static TArray<float> EvenPriors(const int32 Num)
	{
		TArray<float> Priors;
		Priors.Init(1.0f / (float)Num, Num);
		return Priors;
	}

	static bool IsActionCompatible(FActionBuilder Builder)
	{
		FActionBuild Recorded, Current;
		Builder(Recorded, true);
		Builder(Current, false);

		const FString RecordedJson = ToJsonString(Trainer::ConvertActionSchemaToJSON(Recorded.Schema, Recorded.SchemaElement));
		return Trainer::IsActionSchemaSubsetCompatible(RecordedJson, Current.Schema, Current.SchemaElement);
	}

	static void CheckActionProjection(const FString& What, FActionBuilder Builder)
	{
		FActionBuild Recorded, Current;
		Builder(Recorded, true);
		Builder(Current, false);

		const FString RecordedJson = ToJsonString(Trainer::ConvertActionSchemaToJSON(Recorded.Schema, Recorded.SchemaElement));
		TEST_REQUIRE_TRUE(*FString::Printf(TEXT("%s: recorded schema is subset compatible"), *What),
			Trainer::IsActionSchemaSubsetCompatible(RecordedJson, Current.Schema, Current.SchemaElement));

		TArray<float> RecordedVector, CurrentVector;
		RecordedVector.SetNumZeroed(Recorded.Schema.GetActionVectorSize(Recorded.SchemaElement));
		CurrentVector.SetNumZeroed(Current.Schema.GetActionVectorSize(Current.SchemaElement));
		Action::SetVectorFromObject(RecordedVector, Recorded.Schema, Recorded.SchemaElement, Recorded.Object, Recorded.ObjectElement);
		Action::SetVectorFromObject(CurrentVector, Current.Schema, Current.SchemaElement, Current.Object, Current.ObjectElement);

		const TArray<int32> Indices = Trainer::ComputeActionSchemaSubsetIndices(RecordedJson, Current.Schema, Current.SchemaElement);
		CheckProjectedVector(What, RecordedVector, CurrentVector, Indices);
	}

	static const FTestLeaf Leaves[] = { { TEXT("A"), 2, 10.0f }, { TEXT("B"), 3, 20.0f }, { TEXT("C"), 1, 30.0f }, { TEXT("Query"), 2, 40.0f } };
}

void ULearningCoreSubsetIndicesSpec::Define()
{
	using namespace UE::Learning;
	using namespace UE::Learning::SubsetTests;

	Describe(TEXT("Observation subset indices"), [this]()
	{
		It(TEXT("drop an element of an And"), [this]()
		{
			CheckObservationProjection(TEXT("And A,B,C -> A,C"), [](FObservationBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B"), TEXT("C") } : TArray<FName>{ TEXT("A"), TEXT("C") };
				TArray<Observation::FSchemaElement> SchemaElements;
				TArray<Observation::FObjectElement> ObjectElements;
				AddObservationLeaves(SchemaElements, ObjectElements, Build, Leaves, Names);
				Build.SchemaElement = Build.Schema.CreateAnd({ Names, SchemaElements });
				Build.ObjectElement = Build.Object.CreateAnd({ Names, ObjectElements });
			});
		});

		It(TEXT("follow the current order of a reordered And"), [this]()
		{
			CheckObservationProjection(TEXT("And A,B -> B,A"), [](FObservationBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B") } : TArray<FName>{ TEXT("B"), TEXT("A") };
				TArray<Observation::FSchemaElement> SchemaElements;
				TArray<Observation::FObjectElement> ObjectElements;
				AddObservationLeaves(SchemaElements, ObjectElements, Build, Leaves, Names);
				Build.SchemaElement = Build.Schema.CreateAnd({ Names, SchemaElements });
				Build.ObjectElement = Build.Object.CreateAnd({ Names, ObjectElements });
			});
		});

		It(TEXT("include the masks of an OrInclusive with a dropped element"), [this]()
		{
			CheckObservationProjection(TEXT("OrInclusive A,B,C (A,C active) -> C,B (C active)"), [](FObservationBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B"), TEXT("C") } : TArray<FName>{ TEXT("C"), TEXT("B") };
				const TArray<FName> ActiveNames = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("C") } : TArray<FName>{ TEXT("C") };
				TArray<Observation::FSchemaElement> SchemaElements;
				TArray<Observation::FObjectElement> ObjectElements, UnusedObjectElements;
				AddObservationLeaves(SchemaElements, UnusedObjectElements, Build, Leaves, Names);
				TArray<Observation::FSchemaElement> UnusedSchemaElements;
				AddObservationLeaves(UnusedSchemaElements, ObjectElements, Build, Leaves, ActiveNames);
				Build.SchemaElement = Build.Schema.CreateOrInclusive({ Names, SchemaElements });
				Build.ObjectElement = Build.Object.CreateOrInclusive({ ActiveNames, ObjectElements });
			});
		});

		It(TEXT("include the masks of an OrInclusive inside a SetPool"), [this]()
		{
			CheckObservationProjection(TEXT("SetPool of OrInclusive A,B -> A"), [](FObservationBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B") } : TArray<FName>{ TEXT("A") };

				TArray<Observation::FSchemaElement> ChildSchemaElements;
				TArray<Observation::FObjectElement> UnusedObjectElements;
				AddObservationLeaves(ChildSchemaElements, UnusedObjectElements, Build, Leaves, Names);
				const Observation::FSchemaElement ChildSchema = Build.Schema.CreateOrInclusive({ Names, ChildSchemaElements });

				Observation::FSchemaSetPoolParameters SetPoolParameters;
				SetPoolParameters.Element = ChildSchema;
				SetPoolParameters.MaxNum = 3;
				Build.SchemaElement = Build.Schema.CreateSetPool(SetPoolParameters);

				// Two of three set elements present: the first with every element active, the second with only A
				TArray<Observation::FObjectElement> SetElements;
				for (int32 SetIdx = 0; SetIdx < 2; SetIdx++)
				{
					const TArray<FName> ActiveNames = SetIdx == 0 ? Names : TArray<FName>{ TEXT("A") };
					TArray<Observation::FSchemaElement> UnusedSchemaElements;
					TArray<Observation::FObjectElement> ChildObjectElements;
					AddObservationLeaves(UnusedSchemaElements, ChildObjectElements, Build, Leaves, ActiveNames, 100.0f * SetIdx);
					SetElements.Add(Build.Object.CreateOrInclusive({ ActiveNames, ChildObjectElements }));
				}
				Build.ObjectElement = Build.Object.CreateSetPool({ SetElements });
			});
		});

		It(TEXT("follow the current order of an OrInclusiveCrossAttention, masks included"), [this]()
		{
			CheckObservationProjection(TEXT("OrInclusiveCrossAttention A,B,C -> C,A"), [](FObservationBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B"), TEXT("C") } : TArray<FName>{ TEXT("C"), TEXT("A") };
				TArray<Observation::FSchemaElement> SchemaElements;
				TArray<Observation::FObjectElement> ObjectElements;
				AddObservationLeaves(SchemaElements, ObjectElements, Build, Leaves, Names);

				const FTestLeaf& QueryLeaf = FindLeaf(Leaves, TEXT("Query"));
				const TArray<float> QueryValues = MakeValues(QueryLeaf);

				Observation::FSchemaOrInclusiveCrossAttentionParameters Parameters;
				Parameters.ElementNames = Names;
				Parameters.Elements = SchemaElements;
				Parameters.QueryElement = Build.Schema.CreateContinuous({ QueryLeaf.Num });
				Build.SchemaElement = Build.Schema.CreateOrInclusiveCrossAttention(Parameters);

				Observation::FObjectOrInclusiveCrossAttentionParameters ObjectParameters;
				ObjectParameters.ElementNames = Names;
				ObjectParameters.Elements = ObjectElements;
				ObjectParameters.QueryElement = Build.Object.CreateContinuous({ QueryValues });
				Build.ObjectElement = Build.Object.CreateOrInclusiveCrossAttention(ObjectParameters);
			});
		});

		It(TEXT("follow the current order of an OrExclusive with the same elements"), [this]()
		{
			CheckObservationProjection(TEXT("OrExclusive A,B -> B,A (B active)"), [](FObservationBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B") } : TArray<FName>{ TEXT("B"), TEXT("A") };
				TArray<Observation::FSchemaElement> SchemaElements;
				TArray<Observation::FObjectElement> UnusedObjectElements;
				AddObservationLeaves(SchemaElements, UnusedObjectElements, Build, Leaves, Names);
				Build.SchemaElement = Build.Schema.CreateOrExclusive({ Names, SchemaElements });

				const FTestLeaf& Leaf = FindLeaf(Leaves, TEXT("B"));
				const TArray<float> Values = MakeValues(Leaf);
				Build.ObjectElement = Build.Object.CreateOrExclusive({ TEXT("B"), Build.Object.CreateContinuous({ Values }) });
			});
		});

		It(TEXT("reject an OrExclusive with a dropped element"), [this]()
		{
			TEST_ASSERT_FALSE(TEXT("OrExclusive A,B -> A is not subset compatible"), IsObservationCompatible([](FObservationBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B") } : TArray<FName>{ TEXT("A") };
				TArray<Observation::FSchemaElement> SchemaElements;
				TArray<Observation::FObjectElement> UnusedObjectElements;
				AddObservationLeaves(SchemaElements, UnusedObjectElements, Build, Leaves, Names);
				Build.SchemaElement = Build.Schema.CreateOrExclusive({ Names, SchemaElements });
			}));
		});

		It(TEXT("reject an OrExclusive whose element needs its own projection"), [this]()
		{
			TEST_ASSERT_FALSE(TEXT("OrExclusive of And A,B -> And B,A is not subset compatible"), IsObservationCompatible([](FObservationBuild& Build, const bool bRecorded)
			{
				const TArray<FName> ChildNames = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B") } : TArray<FName>{ TEXT("B"), TEXT("A") };
				TArray<Observation::FSchemaElement> ChildSchemaElements;
				TArray<Observation::FObjectElement> UnusedObjectElements;
				AddObservationLeaves(ChildSchemaElements, UnusedObjectElements, Build, Leaves, ChildNames);

				const TArray<FName> Names = { TEXT("Child"), TEXT("C") };
				TArray<Observation::FSchemaElement> SchemaElements = { Build.Schema.CreateAnd({ ChildNames, ChildSchemaElements }) };
				AddObservationLeaves(SchemaElements, UnusedObjectElements, Build, Leaves, TArray<FName>{ TEXT("C") });
				Build.SchemaElement = Build.Schema.CreateOrExclusive({ Names, SchemaElements });
			}));
		});

		It(TEXT("follow the current order of a NamedDiscreteInclusive"), [this]()
		{
			CheckObservationProjection(TEXT("NamedDiscreteInclusive X,Y,Z -> Z,X (X active)"), [](FObservationBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("X"), TEXT("Y"), TEXT("Z") } : TArray<FName>{ TEXT("Z"), TEXT("X") };
				const TArray<FName> ActiveNames = { TEXT("X") };
				Build.SchemaElement = Build.Schema.CreateNamedDiscreteInclusive({ Names });
				Build.ObjectElement = Build.Object.CreateNamedDiscreteInclusive({ ActiveNames });
			});
		});
	});

	Describe(TEXT("Action subset indices"), [this]()
	{
		It(TEXT("follow the current order of an And, including the masks of a nested OrInclusive"), [this]()
		{
			CheckActionProjection(TEXT("And A,Or{B,C},Query -> Or{C},A"), [](FActionBuild& Build, const bool bRecorded)
			{
				const TArray<FName> OrNames = bRecorded ? TArray<FName>{ TEXT("B"), TEXT("C") } : TArray<FName>{ TEXT("C") };
				TArray<Action::FSchemaElement> OrSchemaElements;
				TArray<Action::FObjectElement> OrObjectElements;
				AddActionLeaves(OrSchemaElements, OrObjectElements, Build, Leaves, OrNames);
				const TArray<float> OrPriors = EvenPriors(OrNames.Num());

				Action::FSchemaOrInclusiveParameters OrParameters;
				OrParameters.ElementNames = OrNames;
				OrParameters.Elements = OrSchemaElements;
				OrParameters.PriorProbabilities = OrPriors;
				const Action::FSchemaElement OrSchema = Build.Schema.CreateOrInclusive(OrParameters);
				const Action::FObjectElement OrObject = Build.Object.CreateOrInclusive({ OrNames, OrObjectElements });

				const TArray<FName> LeafNames = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("Query") } : TArray<FName>{ TEXT("A") };
				TArray<Action::FSchemaElement> LeafSchemaElements;
				TArray<Action::FObjectElement> LeafObjectElements;
				AddActionLeaves(LeafSchemaElements, LeafObjectElements, Build, Leaves, LeafNames);

				TArray<FName> Names;
				TArray<Action::FSchemaElement> SchemaElements;
				TArray<Action::FObjectElement> ObjectElements;
				if (bRecorded)
				{
					Names = { TEXT("A"), TEXT("Or"), TEXT("Query") };
					SchemaElements = { LeafSchemaElements[0], OrSchema, LeafSchemaElements[1] };
					ObjectElements = { LeafObjectElements[0], OrObject, LeafObjectElements[1] };
				}
				else
				{
					Names = { TEXT("Or"), TEXT("A") };
					SchemaElements = { OrSchema, LeafSchemaElements[0] };
					ObjectElements = { OrObject, LeafObjectElements[0] };
				}

				Build.SchemaElement = Build.Schema.CreateAnd({ Names, SchemaElements });
				Build.ObjectElement = Build.Object.CreateAnd({ Names, ObjectElements });
			});
		});

		It(TEXT("follow the current order of an OrExclusive with the same elements"), [this]()
		{
			CheckActionProjection(TEXT("OrExclusive A,B -> B,A (A active)"), [](FActionBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B") } : TArray<FName>{ TEXT("B"), TEXT("A") };
				TArray<Action::FSchemaElement> SchemaElements;
				TArray<Action::FObjectElement> UnusedObjectElements;
				AddActionLeaves(SchemaElements, UnusedObjectElements, Build, Leaves, Names);
				const TArray<float> Priors = EvenPriors(Names.Num());

				Action::FSchemaOrExclusiveParameters Parameters;
				Parameters.ElementNames = Names;
				Parameters.Elements = SchemaElements;
				Parameters.PriorProbabilities = Priors;
				Build.SchemaElement = Build.Schema.CreateOrExclusive(Parameters);

				const TArray<float> Values = MakeValues(FindLeaf(Leaves, TEXT("A")));
				Build.ObjectElement = Build.Object.CreateOrExclusive({ TEXT("A"), Build.Object.CreateContinuous({ Values }) });
			});
		});

		It(TEXT("reject an OrExclusive with a dropped element"), [this]()
		{
			TEST_ASSERT_FALSE(TEXT("OrExclusive A,B -> A is not subset compatible"), IsActionCompatible([](FActionBuild& Build, const bool bRecorded)
			{
				const TArray<FName> Names = bRecorded ? TArray<FName>{ TEXT("A"), TEXT("B") } : TArray<FName>{ TEXT("A") };
				TArray<Action::FSchemaElement> SchemaElements;
				TArray<Action::FObjectElement> UnusedObjectElements;
				AddActionLeaves(SchemaElements, UnusedObjectElements, Build, Leaves, Names);
				const TArray<float> Priors = EvenPriors(Names.Num());

				Action::FSchemaOrExclusiveParameters Parameters;
				Parameters.ElementNames = Names;
				Parameters.Elements = SchemaElements;
				Parameters.PriorProbabilities = Priors;
				Build.SchemaElement = Build.Schema.CreateOrExclusive(Parameters);
			}));
		});
	});
}
