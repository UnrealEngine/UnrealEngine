// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "RigMapperDefinition.h"
#include "RigMapper.h"
#include "Misc/Paths.h"
#include "UObject/UObjectGlobals.h"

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

	if (InRigMapperDefinitions.IsEmpty())
	{
		return false;
	}
	for (int i = 0; i < InRigMapperDefinitions.Num(); i++)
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

void EvaluateRigMapping(const TMap<FString, double>& InInputs, TArray<FRigMapperIndexMap>& InIndexMaps, TArray<TSharedPtr<FacialRigMapping::FRigMapper>>& OutRigMappers, TMap<FString, double> & OutOutputs)
{

	for (int i = 0; i < OutRigMappers.Num(); i++)
	{
		const TSharedPtr<FacialRigMapping::FRigMapper> RigMapper = OutRigMappers[i];
		RigMapper->SetDirty();

		// Set first rig mapper's input values from current pose
		if (i == 0)
		{

			const TArray<FString>& InputNames = RigMapper->GetInputNames();
			for (int n = 0; n < InputNames.Num(); n++)
			{
				RigMapper->SetDirectValue(n, InInputs[*InputNames[n]]);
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
				PrevOutputValuesInOrder = OutRigMappers[i - 1]->GetOutputValuesInOrder();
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
	if (!OutRigMappers.IsEmpty())
	{
		OutOutputs = OutRigMappers.Last()->GetOutputValues();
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
		UE_LOG(LogRigMapperDefinition, Error, TEXT("The number of baked inputs do not match the expected number of outputs"))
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

#endif