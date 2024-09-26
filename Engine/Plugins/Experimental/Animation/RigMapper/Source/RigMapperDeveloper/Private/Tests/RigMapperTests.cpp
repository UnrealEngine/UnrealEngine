// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "RigMapperDefinition.h"
#include "RigMapper.h"
#include "Misc/Paths.h"
#include "UObject/UObjectGlobals.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "ControlRig.h"
#include "ControlRigBlueprint.h"

#if WITH_DEV_AUTOMATION_TESTS

DEFINE_LOG_CATEGORY_STATIC(LogRigMapperTest, Verbose, All)


TArray<URigMapperDefinition*> CreateValidRigMapperDefinitions1()
{
	TArray<URigMapperDefinition*> Definitions;
	Definitions.SetNumUninitialized(2);

	// create the first set of feature definitions, two of each type
	FRigMapperFeatureDefinitions Features1;

	TMap<FString, double> Inputs1;
	Inputs1.Add(FString(TEXT("InputVal1")), 0.25f);
	Inputs1.Add(FString(TEXT("InputVal2")), 0.25f);
	Inputs1.Add(FString(TEXT("InputVal3")), 0.5f);
	FRigMapperWsFeature WSFeature1(FString(TEXT("TestWSFeature1")));
	WSFeature1.Inputs = Inputs1;
	TMap<FString, double> Inputs2;
	Inputs2.Add(FString(TEXT("InputVal4")), 0.4f);
	Inputs2.Add(FString(TEXT("InputVal5")), 0.6f);
	FRigMapperWsFeature WSFeature2(FString(TEXT("TestWSFeature2")));
	WSFeature2.Inputs = Inputs2;
	Features1.WeightedSums.Add(WSFeature1);
	Features1.WeightedSums.Add(WSFeature2);

	FRigMapperMultiplyFeature MultFeature1(FString(TEXT("TestMultFeature1")));
	MultFeature1.Inputs = { FString(TEXT("InputVal1")), FString(TEXT("InputVal2")) };
	FRigMapperMultiplyFeature MultFeature2(FString(TEXT("TestMultFeature2")));
	MultFeature2.Inputs = { FString(TEXT("InputVal2")), FString(TEXT("InputVal3")) };
	Features1.Multiply.Add(MultFeature1);
	Features1.Multiply.Add(MultFeature2);

	FRigMapperSdkFeature SDKFeature1(FString(TEXT("TestSDKFeature1")));
	SDKFeature1.Input = { FString(TEXT("InputVal2")) };
	SDKFeature1.Keys = { { 0, 0 }, { 0.5, 0.6 }, { 1.0, 1.0 } };
	FRigMapperSdkFeature SDKFeature2(FString(TEXT("TestSDKFeature2")));
	SDKFeature2.Input = { FString(TEXT("InputVal5")) };
	SDKFeature2.Keys = { { 0, 0.25 }, { 1, 0.5 } };
	Features1.SDKs.Add(SDKFeature1);
	Features1.SDKs.Add(SDKFeature2);

	Definitions[0] = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (Definitions[0] != nullptr)
	{
		Definitions[0]->Inputs = { FString{ TEXT("InputVal1")}, FString{ TEXT("InputVal2")}, FString{ TEXT("InputVal3")}, FString{ TEXT("InputVal4")}, FString{ TEXT("InputVal5")} };
		Definitions[0]->Features = Features1;
		TMap<FString, FString> Outputs;
		Outputs.Add(FString(TEXT("OutputVal1")), FString(TEXT("TestWSFeature1")));
		Outputs.Add(FString(TEXT("OutputVal2")), FString(TEXT("TestWSFeature2")));
		Outputs.Add(FString(TEXT("OutputVal3")), FString(TEXT("TestMultFeature1")));
		Outputs.Add(FString(TEXT("OutputVal4")), FString(TEXT("TestMultFeature2")));
		Outputs.Add(FString(TEXT("OutputVal5")), FString(TEXT("TestSDKFeature1")));
		Outputs.Add(FString(TEXT("OutputVal6")), FString(TEXT("TestSDKFeature2")));
		Definitions[0]->Outputs = Outputs;
		Definitions[0]->NullOutputs = { FString{ TEXT("OutputVal7")}, FString{ TEXT("OutputVal8")} };
	}

	// create the second set of feature definitions, one of each type
	FRigMapperFeatureDefinitions Features2;

	TMap<FString, double> Inputs3;
	Inputs3.Add(FString(TEXT("OutputVal1")), 0.2f);
	Inputs3.Add(FString(TEXT("OutputVal2")), 0.7f);
	Inputs3.Add(FString(TEXT("OutputVal3")), 0.1f);
	FRigMapperWsFeature WSFeature3(FString(TEXT("TestWSFeature3")));
	WSFeature3.Inputs = Inputs3;
	Features2.WeightedSums.Add(WSFeature3);

	FRigMapperMultiplyFeature MultFeature3(FString(TEXT("TestMultFeature3")));
	MultFeature3.Inputs = { FString(TEXT("OutputVal4")), FString(TEXT("OutputVal5")) };
	Features2.Multiply.Add(MultFeature3);

	FRigMapperSdkFeature SDKFeature3(FString(TEXT("TestSDKFeature3")));
	SDKFeature3.Input = { FString(TEXT("OutputVal6")) };
	SDKFeature3.Keys = { { 0, 0 }, { 1.0, 0.8 } };
	Features2.SDKs.Add(SDKFeature3);

	Definitions[1] = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (Definitions[1] != nullptr)
	{
		Definitions[1]->Inputs = { FString{ TEXT("OutputVal1")}, FString{ TEXT("OutputVal2")}, FString{ TEXT("OutputVal3")},
			FString{ TEXT("OutputVal4")}, FString{ TEXT("OutputVal5")}, FString{ TEXT("OutputVal6")} };
		Definitions[1]->Features = Features2;
		TMap<FString, FString> Outputs;
		Outputs.Add(FString(TEXT("OutputVal9")), FString(TEXT("TestWSFeature3")));
		Outputs.Add(FString(TEXT("OutputVal10")), FString(TEXT("TestMultFeature3")));
		Outputs.Add(FString(TEXT("OutputVal11")), FString(TEXT("TestSDKFeature3")));
		Definitions[1]->Outputs = Outputs;
		Definitions[1]->NullOutputs = { };
	}

	return Definitions;
}

TArray<URigMapperDefinition*> CreateValidRigMapperDefinitions2()
{
	TArray<URigMapperDefinition*> Definitions = CreateValidRigMapperDefinitions1();

	// modify the second definition so it uses an Null Output from the 1st stage
	Definitions[1]->Inputs = { FString{ TEXT("OutputVal1")}, FString{ TEXT("OutputVal2")}, FString{ TEXT("OutputVal8")}, // OutputVal8 is a Null Output from the previous stage
		FString{ TEXT("OutputVal4")}, FString{ TEXT("OutputVal5")}, FString{ TEXT("OutputVal6")} };
	TMap<FString, double> Inputs;
	Inputs.Add(FString(TEXT("OutputVal1")), 0.2f);
	Inputs.Add(FString(TEXT("OutputVal2")), 0.7f);
	Inputs.Add(FString(TEXT("OutputVal8")), 0.1f);
	Definitions[1]->Features.WeightedSums[0].Inputs = Inputs;

	return Definitions;
}

TArray<URigMapperDefinition*> CreateInvalidRigMapperDefinitions1()
{
	TArray<URigMapperDefinition*> Definitions = CreateValidRigMapperDefinitions2();

	// remove the NullOutputs from the first definition which makes the baked combination of the two layers invalid
	Definitions[0]->NullOutputs = {};

	return Definitions;
}

TArray<URigMapperDefinition*> CreateInvalidRigMapperDefinitions2()
{
	TArray<URigMapperDefinition*> Definitions = CreateValidRigMapperDefinitions1();

	// remove one of the inputs for the first definition so it is referenced by a feature but no longer exists
	Definitions[0]->Inputs = { FString{ TEXT("InputVal1")}, FString{ TEXT("InputVal2")}, FString{ TEXT("InputVal3")}, FString{ TEXT("InputVal4")}}; // removed InputVal5

	// in the second definition, add a NullOutput which has the same name as one of the actual outputs
	Definitions[1]->NullOutputs = { FString{ TEXT("OutputVal11")} };

	return Definitions;
}




IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperDefinitionTest, "RigMapper.RigMapperDefinition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDefinitionTest::RunTest(const FString& InParameters)
{	
	TArray<URigMapperDefinition*> Definitions = CreateValidRigMapperDefinitions1();
	URigMapperDefinition* RigMapperDefinition1 = Definitions[0];

	if (!RigMapperDefinition1)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create RigMapperDefinition1 asset"));
		return false;
	}

	// check that asset is valid
	if (!RigMapperDefinition1->IsDefinitionValid())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition1 should be valid"));
		return false;
	}

	// also check Validate method
	if (!RigMapperDefinition1->Validate())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition1 should be valid"));
		return false;
	}

	// test that we can save and re-load the asset from a json string
	FString JsonString1;
	bool bExported = RigMapperDefinition1->ExportAsJsonString(JsonString1);
	if (!bExported)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to export RigMapperDefinition1 asset as a Json String"));
		return false;
	}

	// load back in to a second definition
	URigMapperDefinition* RigMapperDefinition2 = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	bool bImported = RigMapperDefinition2->LoadFromJsonString(JsonString1);
	if (!bImported)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to import RigMapperDefinition asset from a Json String"));
		return false;
	}
	FString JsonString2;
	bExported = RigMapperDefinition2->ExportAsJsonString(JsonString2);
	if (!bExported)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to export RigMapperDefinition2 asset as a Json String"));
		return false;
	}
	
	// check the same json string and also that functionally correct
	if (JsonString1 != JsonString2)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition Json export does not give the same result when re-imported"));
		return false;
	}

	if (RigMapperDefinition2->Inputs != RigMapperDefinition1->Inputs)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition Json export does not give the same result when re-imported (Inputs)"));
		return false;
	}

	if (RigMapperDefinition2->NullOutputs != RigMapperDefinition1->NullOutputs)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition Json export does not give the same result when re-imported (NullOutputs)"));
		return false;
	}

	TArray<FString> OutputsKeys1, OutputsKeys2;
	RigMapperDefinition1->Outputs.GetKeys(OutputsKeys1);
	RigMapperDefinition2->Outputs.GetKeys(OutputsKeys2);
	if (OutputsKeys1 != OutputsKeys2)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition Json export does not give the same result when re-imported (Outputs)"));
		return false;
	}
	for (int32 Key = 0; Key < OutputsKeys1.Num(); ++Key)
	{
		if (RigMapperDefinition1->Outputs[OutputsKeys1[Key]] != RigMapperDefinition2->Outputs[OutputsKeys1[Key]])
		{
			UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition Json export does not give the same result when re-imported (Outputs)"));
			return false;
		}
	}
	
	if (RigMapperDefinition1->Features != RigMapperDefinition2->Features)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition Json export does not give the same result when re-imported (Features)"));
		return false;
	}

	// repeat the test above but from file
	FString Path = FPaths::ProjectSavedDir() / TEXT("test_export.json");
	bExported = RigMapperDefinition1->ExportAsJsonFile({ Path });
	if (!bExported)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to export RigMapperDefinition1 asset as a Json file"));
		return false;
	}

	URigMapperDefinition* RigMapperDefinition3 = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	bImported = RigMapperDefinition3->LoadFromJsonString(JsonString1);
	if (!bImported)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to import RigMapperDefinition asset from file"));
		return false;
	}
	FString JsonString3;
	bExported = RigMapperDefinition3->ExportAsJsonString(JsonString3);
	if (!bExported || JsonString3 != JsonString1 )
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("File-based json export / import of RigMapperDefinition did not work"));
		return false;
	}

	// test Empty method
	RigMapperDefinition2->Empty();
	if (!RigMapperDefinition2->Inputs.IsEmpty() || !RigMapperDefinition2->Outputs.IsEmpty() || !RigMapperDefinition2->Features.WeightedSums.IsEmpty() 
		|| !RigMapperDefinition2->Features.SDKs.IsEmpty() || !RigMapperDefinition2->Features.Multiply.IsEmpty()
		|| !RigMapperDefinition2->NullOutputs.IsEmpty())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition expected to be empty and is not"));
		return false;
	}

	// construct a couple of invalid definitions and check these are flagged as invalid
	TArray<URigMapperDefinition*> Definitions2 = CreateInvalidRigMapperDefinitions2();

	if (Definitions2[0]->IsDefinitionValid())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition should be invalid"));
		return false;
	}

	if (Definitions2[1]->IsDefinitionValid())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("RigMapperDefinition should be invalid"));
		return false;
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperTest, "RigMapper.RigMapper", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

using FRigMapperIndexMap = TArray<int32>;


// the three functions below are adapted from FAnimNode_RigMapper; added here so we can test outside of the anim node

FRigMapperIndexMap MakeIndexMap(const TSharedPtr<FacialRigMapping::FRigMapper>& InOutputRig, const TSharedPtr<FacialRigMapping::FRigMapper>& InInputRig)
{
	const TArray<FString> FromOutputs = InOutputRig->GetOutputNames();
	const TArray<FString> ToInputs =  InInputRig->GetInputNames();

	FRigMapperIndexMap IndexMapping;

	IndexMapping.Reserve(ToInputs.Num());

	for (const FString& Input : ToInputs)
	{
		IndexMapping.Add(FromOutputs.Find(Input));
	}

	return IndexMapping;
}


bool InitializeRigMapping(const TArray<URigMapperDefinition*> & InRigMapperDefinitions, TArray<TSharedPtr<FacialRigMapping::FRigMapper>>& OutRigMappers, 
	TArray<FRigMapperIndexMap>& OutIndexMaps)
{
	OutRigMappers.Empty();
	OutIndexMaps.Empty();

	if (InRigMapperDefinitions.IsEmpty())
	{
		return false;
	}
	for (int32 i = 0; i < InRigMapperDefinitions.Num(); i++)
	{
		if (!InRigMapperDefinitions[i])
		{
			UE_LOG(LogTemp, Error, TEXT("Invalid definition at index %d"), i)
			return false;
		}
	}
	OutRigMappers.Empty(InRigMapperDefinitions.Num());
	OutIndexMaps.Empty(InRigMapperDefinitions.Num() - 1);

	for (const URigMapperDefinition* Definition : InRigMapperDefinitions)
	{
		TSharedPtr<FacialRigMapping::FRigMapper> RigMapper = MakeShared<FacialRigMapping::FRigMapper>();

		if (!RigMapper->LoadDefinition(Definition))
		{
			UE_LOG(LogTemp, Error, TEXT("Could not load definition %s"), *Definition->GetPathName())
			OutRigMappers.Empty();
			return false;
		}

		if (OutRigMappers.Num() > 0)
		{
			OutIndexMaps.Add(MakeIndexMap(OutRigMappers.Last(), RigMapper));
		}

		OutRigMappers.Add(RigMapper);
	}

	return true;
}

void EvaluateRigMapping(const TMap<FString, double>& InInputs, const TArray<FRigMapperIndexMap>& InIndexMaps, TArray<TSharedPtr<FacialRigMapping::FRigMapper>>& InOutRigMappers, TMap<FString, double> & OutOutputs)
{
	OutOutputs.Empty();

	for (int32 i = 0; i < InOutRigMappers.Num(); i++)
	{
		const TSharedPtr<FacialRigMapping::FRigMapper> RigMapper = InOutRigMappers[i];
		RigMapper->SetDirty();

		// Set first rig mapper's input values from current pose
		if (i == 0)
		{

			const TArray<FString>& InputNames = RigMapper->GetInputNames();
			for (int32 n = 0; n < InputNames.Num(); n++)
			{
				if (InInputs.Find(*InputNames[n]))
				{
					RigMapper->SetDirectValue(n, InInputs[*InputNames[n]]);
				}
			}
		}
		else
		{
			// Other RigMappers: Link/Map prev rig mapper outputs to current inputs
			check(InIndexMaps.IsValidIndex(i - 1))
			const FRigMapperIndexMap& IndexMapping = InIndexMaps[i - 1];

			// Get output values from previous rig mapper
			TArray<double> PrevOutputValuesInOrder;
			{
				PrevOutputValuesInOrder = InOutRigMappers[i - 1]->GetOutputValuesInOrder();
			}

			// Set input values for current rig mapper
			{
				for (int32 n = 0; n < IndexMapping.Num(); n++)
				{
					if (const int32 Index = IndexMapping[n]; Index != INDEX_NONE)
					{
						RigMapper->SetDirectValue(n, PrevOutputValuesInOrder[Index]);
					}
				}
			}
		}
	}

	// Set outputs from last rig mapper's output values 
	if (!InOutRigMappers.IsEmpty())
	{
		OutOutputs = InOutRigMappers.Last()->GetOutputValues();
	}
}

bool FRigMapperTest::RunTest(const FString& InParameters)
{
	TArray<URigMapperDefinition*> RigMapperDefinitions;
	RigMapperDefinitions = CreateValidRigMapperDefinitions1();
	if (RigMapperDefinitions.Num() != 2)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create RigMapperDefinition assets"));
		return false;
	}

	TArray<TSharedPtr<FacialRigMapping::FRigMapper>> RigMappers;
	TArray<FRigMapperIndexMap> IndexMaps;

	bool bInitialized = InitializeRigMapping(RigMapperDefinitions, RigMappers, IndexMaps);
	if (!bInitialized)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to initialize RigMapping"));
		return false;
	}

	// set up some sample inputs
	TMap<FString, double> Inputs;
	Inputs.Add(FString(TEXT("InputVal1")), 0.25);
	Inputs.Add(FString(TEXT("InputVal2")), 0.4);
	Inputs.Add(FString(TEXT("InputVal3")), 0.5);
	Inputs.Add(FString(TEXT("InputVal4")), 0.6);
	Inputs.Add(FString(TEXT("InputVal5")), 0.75);

	// evaluate the rig mappers; this evaluates the whole thing in the same way in which this is done in the anim node
	TMap<FString, double> Outputs;
	EvaluateRigMapping(Inputs, IndexMaps, RigMappers, Outputs);

	// check that the outputs are correct

	// Inputs
	//	InputVal1 = 0.25
	//	InputVal2 = 0.4
	//	InputVal3 = 0.5
	//	InputVal4 = 0.6
	//	InputVal5 = 0.75
	// 
	// Layer1
	//	TestWSFeature1 = InputVal1 * 0.25 + InputVal2 * 0.25 + InputVal3 * 0.5 = 0.25 * 0.25 + 0.4 * 0.25 + 0.5 * 0.5 = 0.4125
	//	TestWSFeature2 = InputVal4 * 0.4 + InputVal5 * 0.6 = 0.6 * 0.4 + 0.75 * 0.6 = 0.69
	//	TestMultFeature1 = InputVal1 * InputVal2 = 0.25 * 0.4 = 0.1
	//	TestMultFeature2 = InputVal2 * InputVal3 = 0.4 * 0.5 = 0.2
	//	TestSDKFeature1 = InputVal2 SDK values (0,0) (0.5,0.6) (1.0,1.0) = 0.48
	//	TestSDKFeature2 = InputVal5 SDK values (0,0.25) (1,0.5) = 0.4375
	// 
	//	Outputs:
	// 		OutputVal1 = TestWSFeature1 = 0.4125
	//		OutputVal2 = TestWSFeature2 = 0.69
	//		OutputVal3 = TestMultFeature1 = 0.1
	//		OutputVal4 = TestMultFeature2 = 0.2
	//		OutputVal5 = TestSDKFeature1 = 0.48
	//		OutputVal6 = TestSDKFeature2 = 0.4375
	// 
	// Layer2
	//	TestWSFeature3 = OutputVal1 * 0.2 + OutputVal2 * 0.7 + OutputVal3 * 0.1 = 0.4125 * 0.2 + 0.69 * 0.7 + 0.1 * 0.1 = 0.0925
	//	TestMultFeature3 = OutputVal4 * OutputVal5 = 0.096
	//	TestSDKFeature3 = OutputVal6 SDK values (0,0) (1.0, 0.8) = 0.35
	//
	//	Outputs:
	//		OutputVal9 = TestWSFeature3 = 0.5755
	//		OutputVal10 = TestMultFeature3 = 0.096
	//		OutputVal11 = TestSDKFeature3 = 0.35

	const double* OutputVal9 = Outputs.Find(FString(TEXT("OutputVal9")));
	const double* OutputVal10 = Outputs.Find(FString(TEXT("OutputVal10")));
	const double* OutputVal11 = Outputs.Find(FString(TEXT("OutputVal11")));

	if (!OutputVal9 || !OutputVal10 || !OutputVal11 || !FMath::IsNearlyEqual(*OutputVal9, 0.5755, SMALL_NUMBER)
		|| !FMath::IsNearlyEqual(*OutputVal10, 0.096, SMALL_NUMBER) || !FMath::IsNearlyEqual(*OutputVal11, 0.35, SMALL_NUMBER))
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Output values for tested rig-mapping are not as expected"));
		return false;
	}

	// TODO would also be good to test this in the anim node but beyond the scope of the current tests
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(RigMapperLinkedDefinitionsTest, "RigMapper.RigMapperLinkedDefinitions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool RigMapperLinkedDefinitionsTest::RunTest(const FString& InParameters)
{
	// create two rigmapper definitions
	TArray<URigMapperDefinition*> RigMapperDefinitions1 = CreateValidRigMapperDefinitions1();
	if (RigMapperDefinitions1.Num() != 2)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create RigMapperDefinition assets"));
		return false;
	}

	// link the definitions and bake
	URigMapperLinkedDefinitions * LinkedDefinitions1 = NewObject<URigMapperLinkedDefinitions>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (!LinkedDefinitions1)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create a RigMapperLinkedDefinitions"));
		return false;
	}

	LinkedDefinitions1->BakedDefinition = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (!LinkedDefinitions1)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create RigMapperDefinition"));
		return false;
	}

	LinkedDefinitions1->SourceDefinitions = RigMapperDefinitions1;
	bool bBaked = LinkedDefinitions1->BakeDefinitions();

	if (!bBaked)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to bake definitions"));
		return false;
	}

	// now evaluate the result of the baked definitions and check that the results are as expected
	TArray<URigMapperDefinition*> BakedRigMapperDefinitions;
	BakedRigMapperDefinitions.SetNumUninitialized(1);
	BakedRigMapperDefinitions[0] = LinkedDefinitions1->BakedDefinition;

	TArray<TSharedPtr<FacialRigMapping::FRigMapper>> RigMappers;
	TArray<FRigMapperIndexMap> IndexMaps;

	bool bInitialized = InitializeRigMapping(BakedRigMapperDefinitions, RigMappers, IndexMaps);
	if (!bInitialized)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to initialize RigMapping"));
		return false;
	}

	// set up some sample inputs
	TMap<FString, double> Inputs;
	Inputs.Add(FString(TEXT("InputVal1")), 0.25);
	Inputs.Add(FString(TEXT("InputVal2")), 0.4);
	Inputs.Add(FString(TEXT("InputVal3")), 0.5);
	Inputs.Add(FString(TEXT("InputVal4")), 0.6);
	Inputs.Add(FString(TEXT("InputVal5")), 0.75);

	// evaluate the rig mappers; this evaluates the whole thing in the same way in which this is done in the anim node
	TMap<FString, double> Outputs;
	EvaluateRigMapping(Inputs, IndexMaps, RigMappers, Outputs);


	const double* OutputVal9 = Outputs.Find(FString(TEXT("OutputVal9")));
	const double* OutputVal10 = Outputs.Find(FString(TEXT("OutputVal10")));
	const double* OutputVal11 = Outputs.Find(FString(TEXT("OutputVal11")));

	if (!OutputVal9 || !OutputVal10 || !OutputVal11 || !FMath::IsNearlyEqual(*OutputVal9, 0.5755, SMALL_NUMBER)
		|| !FMath::IsNearlyEqual(*OutputVal10, 0.096, SMALL_NUMBER) || !FMath::IsNearlyEqual(*OutputVal11, 0.35, SMALL_NUMBER))
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Output values for tested baked rig-mapping are not as expected"));
		return false;
	}

	// test other methods
	if (!LinkedDefinitions1->AreLinkedDefinitionsValid())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("LinkedDefinitions are expected to be valid, and are not"));
		return false;
	}

	if (!LinkedDefinitions1->Validate())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("LinkedDefinitions are expected to be valid, and are not"));
		return false;
	}

	const TArray<TPair<FString, FString>>& PairedOutputs = RigMapperDefinitions1.Last()->Outputs.Array();
	const TArray<FRigMapperFeature::FBakedInput> BakedInputs = LinkedDefinitions1->GetBakedInputs(PairedOutputs);
	if (BakedInputs.Num() != PairedOutputs.Num())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("The number of baked inputs do not match the expected number of outputs"))
			return false;
	}

	// no explicit test for GetBakedInputRec here

	// test for a case where one of the NullOutputs is used; this should still be valid
	TArray<URigMapperDefinition*> RigMapperDefinitions2 = CreateValidRigMapperDefinitions2();

	URigMapperLinkedDefinitions* LinkedDefinitions2 = NewObject<URigMapperLinkedDefinitions>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (!LinkedDefinitions2)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create a RigMapperLinkedDefinitions"));
		return false;
	}

	LinkedDefinitions2->BakedDefinition = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (!LinkedDefinitions2)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create RigMapperDefinition"));
		return false;
	}

	LinkedDefinitions2->SourceDefinitions = RigMapperDefinitions2;
	bBaked = LinkedDefinitions2->BakeDefinitions();

	if (!bBaked)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to bake definitions"));
		return false;
	}

	if (!LinkedDefinitions2->AreLinkedDefinitionsValid())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("LinkedDefinitions are expected to be valid, and are not"));
		return false;
	}

	// now test for a couple of invalid cases and check that validation catches these

	// case 1 is definitions which are valid individually but are missing an input to the second set of definitions
	TArray<URigMapperDefinition*> RigMapperDefinitions3 = CreateInvalidRigMapperDefinitions1();

	URigMapperLinkedDefinitions* LinkedDefinitions3 = NewObject<URigMapperLinkedDefinitions>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (!LinkedDefinitions3)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create a RigMapperLinkedDefinitions"));
		return false;
	}

	LinkedDefinitions3->BakedDefinition = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (!LinkedDefinitions3)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create RigMapperDefinition"));
		return false;
	}

	LinkedDefinitions3->SourceDefinitions = RigMapperDefinitions3;
	bBaked = LinkedDefinitions3->BakeDefinitions();

	if (bBaked)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Successfully baked invalid definitions 3 which is not expected"));
		return false;
	}

	if (LinkedDefinitions3->AreLinkedDefinitionsValid())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("LinkedDefinitions 3 are expected to be invalid, and are actually valid"));
		return false;
	}

	// case 2 is simply an example where the individual definitions are invalid
	TArray<URigMapperDefinition*> RigMapperDefinitions4 = CreateInvalidRigMapperDefinitions1();

	URigMapperLinkedDefinitions* LinkedDefinitions4 = NewObject<URigMapperLinkedDefinitions>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (!LinkedDefinitions4)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create a RigMapperLinkedDefinitions"));
		return false;
	}

	LinkedDefinitions4->BakedDefinition = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
	if (!LinkedDefinitions4)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to create RigMapperDefinition"));
		return false;
	}

	LinkedDefinitions4->SourceDefinitions = RigMapperDefinitions4;
	bBaked = LinkedDefinitions4->BakeDefinitions();

	if (bBaked)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Successfully baked invalid definitions 4 which is not expected"));
		return false;
	}

	if (LinkedDefinitions4->AreLinkedDefinitionsValid())
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("LinkedDefinitions 4 are expected to be invalid, and are actually valid"));
		return false;
	}

	return true;
}

TArray<TMap<FString, double>> GetTestSequenceCurves(UAnimSequence* InTestAnimSequence, FString InControlSubStr)
{
	const FAnimationCurveData& CurveData = InTestAnimSequence->GetDataModel()->GetCurveData();
	bool bFirstCurve = true;
	TArray<float> RefKeyTimes;
	TArray<TMap<FString, double>> CurveDataRigMapperInputs;

	for (const FFloatCurve& Curve : CurveData.FloatCurves)
	{
		const FString CurveNameStr = Curve.GetName().ToString();

		if (CurveNameStr.Contains(InControlSubStr))
		{
			TArray<float> KeyTimes, KeyValues;
			Curve.GetKeys(KeyTimes, KeyValues);

			if (bFirstCurve)
			{
				bFirstCurve = false;
				CurveDataRigMapperInputs.SetNum(KeyTimes.Num());
				RefKeyTimes = KeyTimes; // we just use the keys from the first curve for simplicity so we don't rely on the anim sequence being keyed every frame; we could add all keys here
			}

			for (int32 KeyCount = 0; KeyCount < RefKeyTimes.Num(); ++KeyCount)
			{
				CurveDataRigMapperInputs[KeyCount].Add(CurveNameStr, Curve.Evaluate(RefKeyTimes[KeyCount]));
			}
		}
	}

	return CurveDataRigMapperInputs;
}


IMPLEMENT_COMPLEX_AUTOMATION_TEST(FTestRigMapperTestRawDefinitionsRoundTrip, "RigMapper.RigMapperTestRawDefinitionsRoundTrip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FTestRigMapperTestRawDefinitionsRoundTrip::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutBeautifiedNames.Add("Verify correctness of RM_FNL_FNH and RM_FNH_FNL Rig Mapper Definitions (round trip low->high followed by high->low)");
	OutTestCommands.Add("FN");

	OutBeautifiedNames.Add("Verify correctness of RM_CDL_CDH and RM_CDH_CDL Rig Mapper Definitions (round trip low->high followed by high->low)");
	OutTestCommands.Add("CD");

	OutBeautifiedNames.Add("Verify correctness of RM_MHL_MHH and RM_MHH_MHL Rig Mapper Definitions (round trip low->high followed by high->low)");
	OutTestCommands.Add("MH");

	OutBeautifiedNames.Add("Verify correctness of RM_FNH_FNM and RM_FNM_FNH Rig Mapper Definitions (round trip low->high followed by high->low); note, we have to test this by adding extra low to high and high to low layers for the FN legacy rig");
	OutTestCommands.Add("FNH_FNM");

	// NB no MHH_FNM test as RM_FNM_MHH mapping does not exist
	// NB no CDH_FNM test as RM_FNM_CDH mapping does not exist

}

bool AreMapsEqualWithTolerance(const TMap<FString, double>& InExpectedMap, const TMap<FString, double>& InActualMap, const FString& InIgnoreBelowZeroDiscrepanciesContainsString = TEXT(""),
	const TArray<FString>& InAllowedMissingOutputControls = {}, double Tolerance = KINDA_SMALL_NUMBER)
{
	// Iterate through the first map
	bool bResult = true;

	for (const TPair<FString, double>& ExpectedPair : InExpectedMap)
	{
		// Check if the second map contains the same key
		const double* ValueInActualMap = InActualMap.Find(ExpectedPair.Key);
		if (ValueInActualMap == nullptr)
		{
			// Key not found in the second map
			if (!InAllowedMissingOutputControls.Find(ExpectedPair.Key))
			{
				UE_LOG(LogRigMapperTest, Error, TEXT("Control %s with value %f not found in actual output"), *ExpectedPair.Key, ExpectedPair.Value);
				bResult = false;
			}
			continue;
		}
		// Compare the values for the same key within the tolerance
		else if (!FMath::IsNearlyEqual(ExpectedPair.Value, *ValueInActualMap, Tolerance))
		{
			// if the control name contains InIgnoreBelowZeroDiscrepanciesContainsString and one value is zero and the
			// other is < zero, just flag this as a warning, not an error
			if (!InIgnoreBelowZeroDiscrepanciesContainsString.IsEmpty() && ExpectedPair.Key.Contains(InIgnoreBelowZeroDiscrepanciesContainsString)&&
				((FMath::IsNearlyEqual(ExpectedPair.Value, 0) && *ValueInActualMap < 0) ||
				(FMath::IsNearlyEqual(*ValueInActualMap, 0) && ExpectedPair.Value < 0)))
			{
				UE_LOG(LogRigMapperTest, Warning, TEXT("Control %s contains different expected and actual values; mote that curves get clamped in range 0-1 by the animation system so this is not a problem.: %f, %f"), *ExpectedPair.Key, ExpectedPair.Value, *ValueInActualMap);
			}
			else
			{
				UE_LOG(LogRigMapperTest, Error, TEXT("Control %s contains different expected and actual values: %f, %f"), *ExpectedPair.Key, ExpectedPair.Value, *ValueInActualMap);
				bResult = false;
			}
		}
	}

	for (const TPair<FString, double>& ActualPair : InActualMap)
	{
		// Check if the first map contains the same key
		const double* ValueInExpectedMap = InExpectedMap.Find(ActualPair.Key);
		if (ValueInExpectedMap == nullptr)
		{
			// Key not found in the first map
			UE_LOG(LogRigMapperTest, Error, TEXT("Additional control %s found in actual output"), *ActualPair.Key);
			bResult = false;
		}
	}

	return bResult;
}


bool FTestRigMapperTestRawDefinitionsRoundTrip::RunTest(const FString& InParameters)
{
	bool bResult = true;
	URigMapperDefinition* HighToLowDef = nullptr;
	URigMapperDefinition* LowToHighDef = nullptr;
	UAnimSequence* TestAnimSequence = nullptr;
	FString TestAnimSequencePath;
	FString LowToHighDefPath;
	FString HighToLowDefPath;
	FString ControlSubStr;
	FString CurveIdentifier;
	TArray<FString> AllowedMissingOutputControls;

	const double Tolerance = 0.00001; 

	// load in the appropriate Rig Mapper Definitions for the case we are testing
	if (InParameters == "FN")
	{
		LowToHighDefPath = TEXT("/RigMapper/Definitions/Raw/RM_FNL_FNH.RM_FNL_FNH");
		HighToLowDefPath = TEXT("/RigMapper/Definitions/Raw/RM_FNH_FNL.RM_FNH_FNL");
		TestAnimSequencePath = TEXT("/Game/AutomationTestData/RigMapper/AnimSequences/Fortnite_Base_Head_ROM.Fortnite_Base_Head_ROM");
		ControlSubStr = TEXT("_pose");
		CurveIdentifier = TEXT("_pose");
	}
	else if (InParameters == "CD")
	{
		LowToHighDefPath = TEXT("/RigMapper/Definitions/Raw/RM_CDL_CDH.RM_CDL_CDH");
		HighToLowDefPath = TEXT("/RigMapper/Definitions/Raw/RM_CDH_CDL.RM_CDH_CDL");
		TestAnimSequencePath = TEXT("/Game/AutomationTestData/RigMapper/AnimSequences/FACIAL_3L_RIG_ROM.FACIAL_3L_RIG_ROM");
		ControlSubStr = TEXT("CTRL_");
		CurveIdentifier = TEXT("CTRL_expressions");
	}
	else if (InParameters == "MH")
	{
		LowToHighDefPath = TEXT("/RigMapper/Definitions/Raw/RM_MHL_MHH.RM_MHL_MHH");
		HighToLowDefPath = TEXT("/RigMapper/Definitions/Raw/RM_MHH_MHL.RM_MHH_MHL");
		TestAnimSequencePath = TEXT("/Game/AutomationTestData/RigMapper/AnimSequences/AS_Invictus_MH3.AS_Invictus_MH3");
		ControlSubStr = TEXT("CTRL_");
		CurveIdentifier = TEXT("CTRL_expressions");
	}
	else if (InParameters == "FNH_FNM")
	{
		LowToHighDefPath = TEXT("/RigMapper/Definitions/Raw/RM_FNL_FNH.RM_FNL_FNH");
		HighToLowDefPath = TEXT("/RigMapper/Definitions/Raw/RM_FNH_FNL.RM_FNH_FNL");
		TestAnimSequencePath = TEXT("/Game/AutomationTestData/RigMapper/AnimSequences/Fortnite_Base_Head_ROM.Fortnite_Base_Head_ROM");
		ControlSubStr = TEXT("_pose");
		CurveIdentifier = TEXT("_pose");
	}

	// load in the definitions and test sequence
	LowToHighDef = LoadObject<URigMapperDefinition>(GetTransientPackage(), *LowToHighDefPath);
	if (!LowToHighDef)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to load asset from path: %s"), *LowToHighDefPath);
		return false;
	}

	HighToLowDef = LoadObject<URigMapperDefinition>(GetTransientPackage(), *HighToLowDefPath);

	if (!HighToLowDef)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to load asset from path: %s"), *HighToLowDefPath);
		return false;
	}

	TestAnimSequence = LoadObject<UAnimSequence>(GetTransientPackage(), *TestAnimSequencePath);

	if (TestAnimSequence)
	{
		const FAnimationCurveData& CurveData = TestAnimSequence->GetDataModel()->GetCurveData();
		TArray<TMap<FString, double>> CurveDataRigMapperInputs = GetTestSequenceCurves(TestAnimSequence, ControlSubStr);

		// special cases for FN anim sequence; we need to make sure that opposing poses are not activated at the same time
		TArray< TPair<FString, FString>> OppositePoses = { { TEXT("L_frown_pose"), TEXT("L_smile_pose") }, { TEXT("R_frown_pose"), TEXT("R_smile_pose") }, 
			{ TEXT("R_lower_lip_up_pose"), TEXT("R_lower_lip_down_pose") }, { TEXT("L_lower_lip_up_pose"), TEXT("L_lower_lip_down_pose") },
			{ TEXT("R_upper_lip_lower_pose"), TEXT("R_upper_lip_raiser_pose") }, { TEXT("L_upper_lip_lower_pose"), TEXT("L_upper_lip_raiser_pose") } };
		if (InParameters == "FN" || InParameters == "FNH_FNM")
		{
			for (int32 Frame = 0; Frame < CurveDataRigMapperInputs.Num(); ++Frame)
			{
				for (int32 SpecialCase = 0; SpecialCase < OppositePoses.Num(); ++SpecialCase)
				{
					if (CurveDataRigMapperInputs[Frame].Find(OppositePoses[SpecialCase].Key) && CurveDataRigMapperInputs[Frame].Find(OppositePoses[SpecialCase].Value))
					{
						if (CurveDataRigMapperInputs[Frame][OppositePoses[SpecialCase].Key] > 0 && CurveDataRigMapperInputs[Frame][OppositePoses[SpecialCase].Value] > 0)
						{
							CurveDataRigMapperInputs[Frame][OppositePoses[SpecialCase].Key] = 0; // arbitrarily set the first of the two poses to 0 so no ambiguity
						}
					}
				}
			}
		}


		// run the round-trip test
		TArray<URigMapperDefinition*> RigMapperDefinitions;
		if (InParameters == "FNH_FNM")
		{
			// special case; we need to load in extra layers converting FNH_FNM and back as our anim sequence obviously only
			// uses raw curves
			FString FNH_FNMDefPath = TEXT("/RigMapper/Definitions/Raw/RM_FNH_FNM.RM_FNH_FNM");
			URigMapperDefinition* FNH_FNM = LoadObject<URigMapperDefinition>(GetTransientPackage(), *FNH_FNMDefPath);
			if (!FNH_FNM)
			{
				UE_LOG(LogRigMapperTest, Error, TEXT("Failed to load asset from path: %s"), *FNH_FNMDefPath);
				return false;
			}
			FString FNM_FNHDefPath = TEXT("/RigMapper/Definitions/Raw/RM_FNM_FNH.RM_FNM_FNH");
			URigMapperDefinition* FNM_FNH = LoadObject<URigMapperDefinition>(GetTransientPackage(), *FNM_FNHDefPath);
			if (!FNM_FNH)
			{
				UE_LOG(LogRigMapperTest, Error, TEXT("Failed to load asset from path: %s"), *FNM_FNHDefPath);
				return false;
			}
			RigMapperDefinitions = { LowToHighDef, FNH_FNM, FNM_FNH, HighToLowDef };
		}
		else
		{
			RigMapperDefinitions = { LowToHighDef, HighToLowDef };
		}
		TArray<TSharedPtr<FacialRigMapping::FRigMapper>> RigMappers;
		TArray<FRigMapperIndexMap> IndexMaps;

		bool bInitialized = InitializeRigMapping(RigMapperDefinitions, RigMappers, IndexMaps);
		if (!bInitialized)
		{
			UE_LOG(LogRigMapperTest, Error, TEXT("Failed to initialize RigMapping"));
			return false;
		}

		if (CurveDataRigMapperInputs.IsEmpty())
		{
			UE_LOG(LogRigMapperTest, Error, TEXT("Expected test data to contain at least one frame"));
			return false;
		}

		for (int32 Frame = 0; Frame < CurveDataRigMapperInputs.Num(); ++Frame)
		{
			// fill in any inputs missing in the anim sequence
			for (int32 Input = 0; Input < LowToHighDef->Inputs.Num(); ++Input)
			{
				if (!CurveDataRigMapperInputs[Frame].Find(LowToHighDef->Inputs[Input]))
				{
					CurveDataRigMapperInputs[Frame].Add(LowToHighDef->Inputs[Input], 0);
					if (Frame == 0)
					{
						UE_LOG(LogRigMapperTest, Warning, TEXT("Missing value in test anim sequence for control: %s , setting to 0"), *LowToHighDef->Inputs[Input]);
					}
				}
			}
		}

		for (int32 Frame = 0; Frame < CurveDataRigMapperInputs.Num(); ++Frame)
		{
			// evaluate the rig mappers; this evaluates the whole thing in the same way in which this is done in the anim node
			TMap<FString, double> Outputs;
			EvaluateRigMapping(CurveDataRigMapperInputs[Frame], IndexMaps, RigMappers, Outputs);

			// check that the round trip gives outputs which are identical to the inputs
			if (!AreMapsEqualWithTolerance(CurveDataRigMapperInputs[Frame], Outputs, CurveIdentifier, AllowedMissingOutputControls, Tolerance))
			{
				UE_LOG(LogRigMapperTest, Error, TEXT("Frame %d contains different values for LowToHigh->HighToLow round trip test"), Frame);
				bResult = false;
			}
		}
	}
	else
	{
		// warn, but don't fail, as this test will only work in Beehive project
		UE_LOG(LogRigMapperTest, Warning, TEXT("Failed to load test animation sequence from path: %s . Note that this test data is only available in project Sandbox/Anim/Beehive"), *TestAnimSequencePath);
	}


	return bResult;
}


IMPLEMENT_COMPLEX_AUTOMATION_TEST(FTestRigMapperTestRawDefinitionsCompareWithControlRig, "RigMapper.RigMapperTestRawDefinitionsCompareWithControlRig", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FTestRigMapperTestRawDefinitionsCompareWithControlRig::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutBeautifiedNames.Add("Verify correctness of RM_CDL_CDH and RM_CDH_CDL Rig Mapper Definitions compared against controlrig backwards and forward solves");
	OutTestCommands.Add("CD");

	OutBeautifiedNames.Add("Verify correctness of RM_MHL_MHH and RM_MHH_MHL Rig Mapper Definitions compared against controlrig backwards and forward solves");
	OutTestCommands.Add("MH");

	OutBeautifiedNames.Add("Verify correctness of RM_FNL_FNH and RM_FNH_FNL Rig Mapper Definitions compared against controlrig backwards and forward solves");
	OutTestCommands.Add("FN");

}


bool FTestRigMapperTestRawDefinitionsCompareWithControlRig::RunTest(const FString& InParameters)
{
	bool bResult = true;
	URigMapperDefinition* HighToLowDef = nullptr;
	URigMapperDefinition* LowToHighDef = nullptr;
	UAnimSequence* TestAnimSequence = nullptr;
	FString TestAnimSequencePath;
	FString LowToHighDefPath;
	FString HighToLowDefPath;
	FString ControlSubStr;
	FString CurveIdentifier;
	UControlRigBlueprint* ControlRigBlueprint = nullptr;
	FString TestControlRigBlueprintPath;
	bool bUseParentPrefixRatherThanTySuffix = false;
	TArray<FString> AllowedMissingOutputControls;
	const double Tolerance = 0.001;


	// load in the appropriate Rig Mapper Definitions for the case we are testing
	if (InParameters == "FN")
	{
		LowToHighDefPath = TEXT("/RigMapper/Definitions/Raw/RM_FNL_FNH.RM_FNL_FNH");
		HighToLowDefPath = TEXT("/RigMapper/Definitions/Raw/RM_FNH_FNL.RM_FNH_FNL");
		TestAnimSequencePath = TEXT("/Game/AutomationTestData/RigMapper/AnimSequences/Fortnite_Base_Head_ROM.Fortnite_Base_Head_ROM");
		ControlSubStr = TEXT("_pose");
		TestControlRigBlueprintPath = TEXT("/FortniteGame/Characters/Player/Common/Fortnite_Base_Head/Facials/ControlRigs/Fortnite_Legacy_Face_CtrlRig.Fortnite_Legacy_Face_CtrlRig");
		bUseParentPrefixRatherThanTySuffix = true;
		CurveIdentifier = TEXT("_pose");
	}
	else if (InParameters == "CD")
	{
		LowToHighDefPath = TEXT("/RigMapper/Definitions/Raw/RM_CDL_CDH.RM_CDL_CDH");
		HighToLowDefPath = TEXT("/RigMapper/Definitions/Raw/RM_CDH_CDL.RM_CDH_CDL");
		TestAnimSequencePath = TEXT("/Game/AutomationTestData/RigMapper/AnimSequences/FACIAL_3L_RIG_ROM.FACIAL_3L_RIG_ROM");
		ControlSubStr = TEXT("CTRL_");
		TestControlRigBlueprintPath = TEXT("/FortniteGame/Characters/Player/Common/Fortnite_Base_Head/Facials/ControlRigs/Fortnite_3L_Face_CtrlRig.Fortnite_3L_Face_CtrlRig");
		CurveIdentifier = TEXT("CTRL_expressions");
	}
	else if (InParameters == "MH")
	{
		LowToHighDefPath = TEXT("/RigMapper/Definitions/Raw/RM_MHL_MHH.RM_MHL_MHH");
		HighToLowDefPath = TEXT("/RigMapper/Definitions/Raw/RM_MHH_MHL.RM_MHH_MHL");
		TestAnimSequencePath = TEXT("/Game/AutomationTestData/RigMapper/AnimSequences/AS_Invictus_MH3.AS_Invictus_MH3");
		ControlSubStr = TEXT("CTRL_");
		TestControlRigBlueprintPath = TEXT("/Game/MetaHumans/Common/Face/Face_ControlBoard_CtrlRig.Face_ControlBoard_CtrlRig");
		CurveIdentifier = TEXT("CTRL_expressions");
	}

	// load in the definitions and test sequence
	LowToHighDef = LoadObject<URigMapperDefinition>(GetTransientPackage(), *LowToHighDefPath);
	if (!LowToHighDef)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to load asset from path: %s"), *LowToHighDefPath);
		return false;
	}

	HighToLowDef = LoadObject<URigMapperDefinition>(GetTransientPackage(), *HighToLowDefPath);

	if (!HighToLowDef)
	{
		UE_LOG(LogRigMapperTest, Error, TEXT("Failed to load asset from path: %s"), *HighToLowDefPath);
		return false;
	}

	TestAnimSequence = LoadObject<UAnimSequence>(GetTransientPackage(), *TestAnimSequencePath);

	if (TestAnimSequence)
	{
		TArray<TMap<FString, double>> CurveDataRigMapperInputs = GetTestSequenceCurves(TestAnimSequence, ControlSubStr);
		TArray<URigMapperDefinition*> RigMapperDefinitions;
		TArray<TSharedPtr<FacialRigMapping::FRigMapper>> RigMappers;
		TArray<FRigMapperIndexMap> IndexMaps;

		if (CurveDataRigMapperInputs.IsEmpty())
		{
			UE_LOG(LogRigMapperTest, Error, TEXT("Expected test data to contain at least one frame"));
			return false;
		}

		for (int32 Frame = 0; Frame < CurveDataRigMapperInputs.Num(); ++Frame)
		{
			// fill in any inputs missing in the anim sequence
			for (int32 Input = 0; Input < LowToHighDef->Inputs.Num(); ++Input)
			{
				if (!CurveDataRigMapperInputs[Frame].Find(LowToHighDef->Inputs[Input]))
				{
					CurveDataRigMapperInputs[Frame].Add(LowToHighDef->Inputs[Input], 0);
					if (Frame == 0)
					{
						UE_LOG(LogRigMapperTest, Warning, TEXT("Missing value in test anim sequence for control: %s , setting to 0"), *LowToHighDef->Inputs[Input]);
					}
				}
			}
		}

		// next, we compare the results obtained from the RigMapper for each individual mapping to the results obtained from the forward and backwards solve
		// of the controlrig
			
		// set up the controlrig
		ControlRigBlueprint = LoadObject<UControlRigBlueprint>(GetTransientPackage(), *TestControlRigBlueprintPath);

		if (ControlRigBlueprint)
		{
			UControlRig* ControlRig = ControlRigBlueprint->CreateControlRig();
			check(ControlRig);
			ControlRig->Initialize();
			ControlRig->Evaluate_AnyThread();

			URigHierarchy* RigHierarchy = ControlRig->GetHierarchy();
			check(RigHierarchy);

			const TArray<FRigElementKey> CurveKeys = RigHierarchy->GetCurveKeys();

			// calculate the LowToHigh results using the RigMapper and controlrig backwards solve
			TArray<TMap<FString, double>> RigMapperHighResults;
			RigMapperHighResults.SetNum(CurveDataRigMapperInputs.Num());
			RigMapperDefinitions = { LowToHighDef };
			FString MappingTestName = TEXT("LowToHigh");
			TArray<FRigControlElement*> Controls = RigHierarchy->GetControls();

			bool bInitialized = InitializeRigMapping(RigMapperDefinitions, RigMappers, IndexMaps);
			if (!bInitialized)
			{
				UE_LOG(LogRigMapperTest, Error, TEXT("Failed to initialize RigMapping"));
				return false;
			}

			for (int32 Frame = 0; Frame < CurveDataRigMapperInputs.Num(); ++Frame)
			{
				// calculate the output using the RigMapper
				EvaluateRigMapping(CurveDataRigMapperInputs[Frame], IndexMaps, RigMappers, RigMapperHighResults[Frame]);

				// calculate the output using the controlrig backwards solve
				for (const FRigElementKey& Curve : CurveKeys)
				{
					const FString CurveName = Curve.Name.ToString();
					if (CurveName.Contains(ControlSubStr))
					{
						double* Value = CurveDataRigMapperInputs[Frame].Find(CurveName);
						if (Value)
						{
							float FloatValue = (float)*Value;
							RigHierarchy->SetCurveValue(Curve, FloatValue);
						}
						else
						{
							UE_LOG(LogRigMapperTest, Warning, TEXT("Failed to find controlrig curve %s in Rig Mapper inputs"), *CurveName);
						}
					}
				}

				TMap<FString, double> ControlRigMappingResults; 

				bool bExecutedBackwardsSolve = ControlRig->Execute(TEXT("Backwards Solve"));
				if (!bExecutedBackwardsSolve)
				{
					UE_LOG(LogRigMapperTest, Error, TEXT("Failed to execute controlrig backwards solve"));
					bResult = false;
				}
				else
				{
					for (FRigControlElement* ControlElement : Controls)
					{
						FString ControlName = *ControlElement->GetDisplayName().ToString();
						if (RigHierarchy->IsAnimatable(ControlElement))
						{
							switch (ControlElement->Settings.ControlType)
							{
							case ERigControlType::Float:
							{
								const float Val = RigHierarchy->GetControlValue(ControlElement, ERigControlValueType::Current).Get<float>();
								if (bUseParentPrefixRatherThanTySuffix)
								{
									FRigElementKey ParentKey = RigHierarchy->GetFirstParent(ControlElement->GetKey());
									check(ParentKey.IsValid());
									ControlName = ParentKey.Name.ToString() + TEXT(".") + ControlName;
								}
								else
								{
									ControlName = ControlName + TEXT(".ty");
								}

								if (RigMapperHighResults[Frame].Find(ControlName))
								{
									ControlRigMappingResults.Add(ControlName, (double)Val);
								}
								break;
							}

							case ERigControlType::Vector2D:
							{
								const FVector3f Val = RigHierarchy->GetControlValue(ControlElement, ERigControlValueType::Current).Get<FVector3f>();

								const FString ControlNameX = ControlName + TEXT(".tx");
								if (RigMapperHighResults[Frame].Find(ControlNameX))
								{
									ControlRigMappingResults.Add(ControlNameX, (double)Val.X);
								}
								const FString ControlNameY = ControlName + TEXT(".ty");
								if (RigMapperHighResults[Frame].Find(ControlNameY))
								{
									ControlRigMappingResults.Add(ControlNameY, (double)Val.Y);
								}
								break;
							}
							}
						}
					}

					// compare the results
					if (!AreMapsEqualWithTolerance(ControlRigMappingResults, RigMapperHighResults[Frame], CurveIdentifier, AllowedMissingOutputControls, Tolerance))
					{
						UE_LOG(LogRigMapperTest, Error, TEXT("Frame %d contains different values for %s comparison test between RigMapper results and results calculated from controlrig backward solve"), Frame, *MappingTestName);
						bResult = false;
					}
				}
			}

			// calculate the HighToLow results using the RigMapper and controlrig fowards solve
			RigMapperDefinitions = {HighToLowDef};
			MappingTestName = TEXT("HighToLow");

			bInitialized = InitializeRigMapping(RigMapperDefinitions, RigMappers, IndexMaps);
			if (!bInitialized)
			{
				UE_LOG(LogRigMapperTest, Error, TEXT("Failed to initialize RigMapping"));
				return false;
			}

			for (int32 Frame = 0; Frame < CurveDataRigMapperInputs.Num(); ++Frame)
			{
				TMap<FString, double> RigMapperLowResults;

				// calculate the output using the RigMapper
				EvaluateRigMapping(RigMapperHighResults[Frame], IndexMaps, RigMappers, RigMapperLowResults);

				// calculate the output using the controlrig forwards solve
				TMap<FString, double> ControlRigMappingResults;

				// set the control values from the RigMapperHighResults[Frame]
				for (FRigControlElement* ControlElement : Controls)
				{
					FString ControlName = *ControlElement->GetDisplayName().ToString();
					if (RigHierarchy->IsAnimatable(ControlElement))
					{
						switch (ControlElement->Settings.ControlType)
						{
						case ERigControlType::Float:
						{
							if (bUseParentPrefixRatherThanTySuffix)
							{
								FRigElementKey ParentKey = RigHierarchy->GetFirstParent(ControlElement->GetKey());
								check(ParentKey.IsValid());
								ControlName = ParentKey.Name.ToString() + TEXT(".") + ControlName;
							}
							else
							{
								ControlName = ControlName + TEXT(".ty");
							}

							if (RigMapperHighResults[Frame].Find(ControlName))
							{
								const float Val = (float)RigMapperHighResults[Frame][ControlName];
								FRigControlValue Value;
								Value.Set(Val);
								RigHierarchy->SetControlValue(ControlElement, Value, ERigControlValueType::Current);
							}
							break;
						}

						case ERigControlType::Vector2D:
						{
							FVector3f Val{ 0.0f, 0.0f, 0.0f };
							const FString ControlNameX = ControlName + TEXT(".tx");
							if (RigMapperHighResults[Frame].Find(ControlNameX))
							{
								Val.X = RigMapperHighResults[Frame][ControlNameX];
							}
							const FString ControlNameY = ControlName + TEXT(".ty");
							if (RigMapperHighResults[Frame].Find(ControlNameY))
							{
								Val.Y = RigMapperHighResults[Frame][ControlNameY];
							}
							FRigControlValue Value;
							Value.Set(Val);
							RigHierarchy->SetControlValue(ControlElement, Value, ERigControlValueType::Current);

							break;
						}
						}
					}
				}

				bool bExecutedForwardsSolve = ControlRig->Execute(TEXT("Forwards Solve"));
				if (!bExecutedForwardsSolve)
				{
					UE_LOG(LogRigMapperTest, Error, TEXT("Failed to execute controlrig forwards solve"));
					bResult = false;
				}

				// get the resultant curves from the controlrig
				for (const FRigElementKey& Curve : CurveKeys)
				{
					const FString CurveName = Curve.Name.ToString();
					if (CurveName.Contains(ControlSubStr))
					{
						float Value = RigHierarchy->GetCurveValue(Curve);
						ControlRigMappingResults.Add(CurveName, (double)Value);
					}
				}


				// compare the results
				if (!AreMapsEqualWithTolerance(ControlRigMappingResults, RigMapperLowResults, CurveIdentifier, AllowedMissingOutputControls, Tolerance))
				{
					UE_LOG(LogRigMapperTest, Error, TEXT("Frame %d contains different values for %s comparison test between RigMapper results and results calculated from controlrig forward solve"), Frame, *MappingTestName);
					bResult = false;
				}
			}
		}
		else
		{
			// warn, but don't fail, as this test will only work in Beehive project also with Fortnite project present
			UE_LOG(LogRigMapperTest, Warning, TEXT("Failed to load example controlrig from path: %s . Note that this test data is only available in project Sandbox/Anim/Beehive with FortniteGame also in the solution"), *TestControlRigBlueprintPath);
		}
	}
	else
	{
		// warn, but don't fail, as this test will only work in Beehive project also with Fortnite project present
		UE_LOG(LogRigMapperTest, Warning, TEXT("Failed to load test animation sequence from path: %s . Note that this test data is only available in project Sandbox/Anim/Beehive with FortniteGame also in the solution"), *TestAnimSequencePath);
	}


	return bResult;

}

#endif