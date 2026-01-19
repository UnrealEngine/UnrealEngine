// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/PVTestsCommon.h"
#include "DataTypes/PVGrowthData.h"
#include "Nodes/PVCarveSettings.h"
#include "PCGContext.h"

namespace PVCarveTest
{
	TUniquePtr<FPCGContext> GenerateMockTreeDataAndRun(const FPVCarveParams& InCarveParams)
	{
		PCGTestsCommon::FTestData TestData;
		PCGTestsCommon::GenerateSettings<UPVCarveSettings>(TestData);
		UPVCarveSettings* Settings = CastChecked<UPVCarveSettings>(TestData.Settings);
		Settings->CarveSettings = InCarveParams;

		FPCGTaggedData& Inputs = TestData.InputData.TaggedData.Emplace_GetRef();
		Inputs.Pin = PCGPinConstants::DefaultInputLabel;

		UPVGrowthData* PVGrowthData = NewObject<UPVGrowthData>();
		PVGrowthData->Initialize(MoveTemp(*PVMockTreeCollection::CreateCollection()));
		Inputs.Data = PVGrowthData;

		FPCGElementPtr TestElement = TestData.Settings->GetElement();

		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();

		while (!TestElement->Execute(Context.Get())) {}

		return Context;
	}
};

#define PV_CARVE_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(Carve, TestName)

PV_CARVE_TEST(Default)
{
	FPVCarveParams CarveParams;
	CarveParams.Carve = 0;

	TUniquePtr<FPCGContext> Context = PVCarveTest::GenerateMockTreeDataAndRun(CarveParams);

	const TArray<FPCGTaggedData>& Outputs = Context->OutputData.TaggedData;
	UTEST_EQUAL("Output count", Outputs.Num(), 1);

	const UPVGrowthData* OutPVGrowthData = Cast<UPVGrowthData>(Outputs[0].Data);
	UTEST_NOT_NULL("Output PVGrowthData", OutPVGrowthData);

	const FManagedArrayCollection& Collection = OutPVGrowthData->GetCollection();
	const PVMockTreeCollection::CompareResult Result = PVMockTreeCollection::Compare(Collection, true);
	if (Result != PVMockTreeCollection::CompareResult::Success)
	{
		AddError(FString::Printf(TEXT("Collection does not contain mock tree data: %s"), PVMockTreeCollection::CompareResultToString(Result)));
		return false;
	}

	return true;
}

#endif //WITH_DEV_AUTOMATION_TESTS