// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/PVTestsCommon.h"
#include "DataTypes/PVGrowthData.h"
#include "Nodes/PVSlopeSettings.h"
#include "PCGContext.h"

namespace PVSlopeTest
{
	TUniquePtr<FPCGContext> GenerateMockTreeDataAndRun(const FPVSlopeParams& InSlopeParams)
	{
		PCGTestsCommon::FTestData TestData;
		PCGTestsCommon::GenerateSettings<UPVSlopeSettings>(TestData);
		UPVSlopeSettings* Settings = CastChecked<UPVSlopeSettings>(TestData.Settings);
		Settings->SlopeParams = InSlopeParams;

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

#define PV_SLOPE_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(Slope, TestName)

PV_SLOPE_TEST(Default)
{
	FPVSlopeParams SlopeParams;
	SlopeParams.BendStrength = 0;
	SlopeParams.SlopeAngle = 0;
	SlopeParams.SlopeDirection = 0;

	TUniquePtr<FPCGContext> Context = PVSlopeTest::GenerateMockTreeDataAndRun(SlopeParams);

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