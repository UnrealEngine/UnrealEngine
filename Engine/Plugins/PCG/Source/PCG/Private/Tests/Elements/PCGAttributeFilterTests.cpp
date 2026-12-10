// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PCGContext.h"
#include "Data/PCGPointArrayData.h"
#include "Data/PCGPointData.h"
#include "Data/PCGVolumeData.h"
#include "Elements/PCGAttributeFilter.h"
#include "Tests/PCGTestsCommon.h"

#if WITH_EDITOR

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGAttributeFilterOutputsTest, FPCGTestBaseClass, "Plugins.PCG.AttributeFilter.Outputs", PCGTestsCommon::TestFlags)

bool FPCGAttributeFilterOutputsTest::RunTest(const FString& Parameters)
{
	for (bool bUsePointArray : {false, true})
	{
		for (bool bUseRange : {false, true})
		{
			for (bool bAlwaysGenerateEmpty : {false, true})
			{
				for (bool bSharedInput : {false, true})
				{
					for (int32 CaseIndex = 0; CaseIndex < 3; ++CaseIndex)
					{
						AddInfo(FString::Printf(TEXT("PointArray=%d Range=%d Empty=%d Shared=%d Case=%d"),
							bUsePointArray, bUseRange, bAlwaysGenerateEmpty, bSharedInput, CaseIndex));
						PCGTestsCommon::FTestData TestData;
						FPCGAttributePropertyInputSelector DensitySelector;
						DensitySelector.SetPointProperty(EPCGPointProperties::Density);

						const float Threshold = CaseIndex == 0 ? -1.0f : (CaseIndex == 1 ? 2.0f : 0.5f);
						const float RangeMin = CaseIndex == 0 ? 0.0f : (CaseIndex == 1 ? 2.0f : 0.4f);
						const float RangeMax = CaseIndex == 0 ? 1.0f : (CaseIndex == 1 ? 3.0f : 0.6f);
						if (bUseRange)
						{
							UPCGAttributeFilteringRangeSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGAttributeFilteringRangeSettings>(TestData);
							TestNotNull(TEXT("Range settings"), Settings);
							if (Settings == nullptr)
							{
								return false;
							}

							Settings->TargetAttribute = DensitySelector;
							Settings->bGenerateOutputDataEvenIfEmpty = bAlwaysGenerateEmpty;
							Settings->MinThreshold.bUseConstantThreshold = true;
							Settings->MinThreshold.AttributeTypes.Type = EPCGMetadataTypes::Float;
							Settings->MinThreshold.AttributeTypes.FloatValue = RangeMin;
							Settings->MaxThreshold.bUseConstantThreshold = true;
							Settings->MaxThreshold.AttributeTypes.Type = EPCGMetadataTypes::Float;
							Settings->MaxThreshold.AttributeTypes.FloatValue = RangeMax;
						}
						else
						{
							UPCGAttributeFilteringSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGAttributeFilteringSettings>(TestData);
							TestNotNull(TEXT("Filter settings"), Settings);
							if (Settings == nullptr)
							{
								return false;
							}

							Settings->TargetAttribute = DensitySelector;
							Settings->Operator = EPCGAttributeFilterOperator::Greater;
							Settings->bUseConstantThreshold = true;
							Settings->AttributeTypes.Type = EPCGMetadataTypes::Float;
							Settings->AttributeTypes.FloatValue = Threshold;
							Settings->bGenerateOutputDataEvenIfEmpty = bAlwaysGenerateEmpty;
						}

						UPCGBasePointData* Input = bUsePointArray ? static_cast<UPCGBasePointData*>(NewObject<UPCGPointArrayData>()) : NewObject<UPCGPointData>();
						UPCGPointArrayData* MetadataParent = NewObject<UPCGPointArrayData>();
						TestNotNull(TEXT("Input"), Input);
						TestNotNull(TEXT("Metadata parent"), MetadataParent);
						if (Input == nullptr || MetadataParent == nullptr)
						{
							return false;
						}

						TestNotNull(TEXT("Input metadata"), Input->Metadata.Get());
						TestNotNull(TEXT("Parent metadata"), MetadataParent->Metadata.Get());
						if (Input->Metadata == nullptr || MetadataParent->Metadata == nullptr)
						{
							return false;
						}

						FPCGMetadataAttribute<int32>* Attribute = MetadataParent->Metadata->CreateAttribute<int32>(TEXT("Value"), -1, false, false);
						TestNotNull(TEXT("Inherited attribute"), Attribute);
						if (Attribute == nullptr)
						{
							return false;
						}

						Input->SetNumPoints(3);
						TPCGValueRange<float> Densities = Input->GetDensityValueRange();
						TPCGValueRange<int32> Seeds = Input->GetSeedValueRange();
						TPCGValueRange<int64> EntryKeys = Input->GetMetadataEntryValueRange();
						TArray<int32> ExpectedInside;
						TArray<int32> ExpectedOutside;
						for (int32 Index = 0; Index < 3; ++Index)
						{
							Densities[Index] = (Index + 1) * 0.25f;
							Seeds[Index] = 100 + Index;
							EntryKeys[Index] = MetadataParent->Metadata->AddEntry();
							Attribute->SetValue(EntryKeys[Index], 200 + Index);
							const bool bInside = bUseRange ? Densities[Index] >= RangeMin && Densities[Index] <= RangeMax : Densities[Index] > Threshold;
							(bInside ? ExpectedInside : ExpectedOutside).Add(Index);
						}

						Input->Metadata->Initialize(MetadataParent->Metadata);
						FPCGTaggedData& TaggedInput = TestData.InputData.TaggedData.Emplace_GetRef();
						TaggedInput.Pin = PCGPinConstants::DefaultInputLabel;
						TaggedInput.Data = Input;
						TaggedInput.Tags.Add(TEXT("KeepTag"));
						TaggedInput.bIsUsedMultipleTimes = bSharedInput;
						TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
						TestNotNull(TEXT("Context"), Context.Get());
						if (Context == nullptr)
						{
							return false;
						}

						const FPCGElementPtr Element = TestData.Settings->GetElement();
						TestNotNull(TEXT("Element"), Element.Get());
						if (!Element.IsValid())
						{
							return false;
						}

						while (!Element->Execute(Context.Get())) {}

						TestEqual(TEXT("Output count"), Context->OutputData.TaggedData.Num(), CaseIndex == 2 || bAlwaysGenerateEmpty ? 2 : 1);
						for (bool bInside : {true, false})
						{
							const TArray<int32>& Expected = bInside ? ExpectedInside : ExpectedOutside;
							const FName Pin = bInside ? PCGPinConstants::DefaultInFilterLabel : PCGPinConstants::DefaultOutFilterLabel;
							const TArray<FPCGTaggedData> Outputs = Context->OutputData.GetInputsByPin(Pin);
							const int32 ExpectedCount = !Expected.IsEmpty() || bAlwaysGenerateEmpty ? 1 : 0;
							TestEqual(TEXT("Pin output count"), Outputs.Num(), ExpectedCount);
							if (Outputs.Num() != ExpectedCount)
							{
								return false;
							}

							if (Outputs.IsEmpty())
							{
								continue;
							}

							const UPCGBasePointData* Output = Cast<UPCGBasePointData>(Outputs[0].Data);
							TestNotNull(TEXT("Point output"), Output);
							if (Output == nullptr)
							{
								return false;
							}

							TestEqual(TEXT("Point count"), Output->GetNumPoints(), Expected.Num());
							if (Output->GetNumPoints() != Expected.Num())
							{
								return false;
							}

							TestEqual(TEXT("Only uniform populated outputs are forwarded"), Output == Input, Expected.Num() == 3);
							TestTrue(TEXT("Tags preserved"), Outputs[0].Tags.Contains(TEXT("KeepTag")));
							if (Output == Input)
							{
								TestEqual(TEXT("Forwarded sharing flag preserved"), Outputs[0].bIsUsedMultipleTimes, bSharedInput);
							}

							TestNotNull(TEXT("Output metadata"), Output->Metadata.Get());
							if (Output->Metadata == nullptr)
							{
								return false;
							}

							const FPCGMetadataAttribute<int32>* OutputAttribute = Output->Metadata->GetConstTypedAttribute<int32>(TEXT("Value"));
							TestNotNull(TEXT("Output attribute, including empty outputs"), OutputAttribute);
							if (OutputAttribute == nullptr)
							{
								return false;
							}

							for (int32 Index = 0; Index < Expected.Num(); ++Index)
							{
								TestEqual(TEXT("Density and order"), Output->GetConstDensityValueRange()[Index], Densities[Expected[Index]]);
								TestEqual(TEXT("Seed and order"), Output->GetConstSeedValueRange()[Index], Seeds[Expected[Index]]);
								TestEqual(TEXT("Inherited metadata value"), OutputAttribute->GetValueFromItemKey(Output->GetConstMetadataEntryValueRange()[Index]), 200 + Expected[Index]);
							}
						}

						TestEqual(TEXT("Input point count unchanged"), Input->GetNumPoints(), 3);
						TestTrue(TEXT("Input metadata parent unchanged"), Input->Metadata->GetParent() == MetadataParent->Metadata);
						for (int32 Index = 0; Index < 3; ++Index)
						{
							TestEqual(TEXT("Input density unchanged"), Input->GetConstDensityValueRange()[Index], (Index + 1) * 0.25f);
							TestEqual(TEXT("Input metadata unchanged"), Attribute->GetValueFromItemKey(EntryKeys[Index]), 200 + Index);
						}
					}
				}
			}
		}
	}

	return true;
}

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FPCGAttributeFilterSpatialConversionTest, FPCGTestBaseClass, "Plugins.PCG.AttributeFilter.SpatialConversion", PCGTestsCommon::TestFlags)

bool FPCGAttributeFilterSpatialConversionTest::RunTest(const FString& Parameters)
{
	for (bool bAllPass : {false, true})
	{
		PCGTestsCommon::FTestData TestData;
		UPCGAttributeFilteringSettings* Settings = PCGTestsCommon::GenerateSettings<UPCGAttributeFilteringSettings>(TestData);
		UPCGVolumeData* Volume = PCGTestsCommon::CreateVolumeData(FBox::BuildAABB(FVector::ZeroVector, FVector(100.0)));
		TestNotNull(TEXT("Settings"), Settings);
		TestNotNull(TEXT("Volume"), Volume);
		if (Settings == nullptr || Volume == nullptr)
		{
			return false;
		}

		Settings->bHasSpatialToPointDeprecation = true;
		Settings->TargetAttribute.SetPointProperty(EPCGPointProperties::Density);
		Settings->Operator = EPCGAttributeFilterOperator::Greater;
		Settings->bUseConstantThreshold = true;
		Settings->AttributeTypes.Type = EPCGMetadataTypes::Float;
		Settings->AttributeTypes.FloatValue = bAllPass ? -1.0f : 2.0f;
		FPCGTaggedData& Input = TestData.InputData.TaggedData.Emplace_GetRef();
		Input.Pin = PCGPinConstants::DefaultInputLabel;
		Input.Data = Volume;

		TUniquePtr<FPCGContext> Context = TestData.InitializeTestContext();
		const FPCGElementPtr Element = Settings->GetElement();
		TestNotNull(TEXT("Context"), Context.Get());
		TestNotNull(TEXT("Element"), Element.Get());
		if (Context == nullptr || !Element.IsValid())
		{
			return false;
		}

		const UPCGBasePointData* CachedPoints = Volume->ToBasePointData(Context.Get());
		TestNotNull(TEXT("Cached volume points"), CachedPoints);
		if (CachedPoints == nullptr)
		{
			return false;
		}

		TestTrue(TEXT("Volume produced nonempty points"), CachedPoints->GetNumPoints() > 0);
		if (CachedPoints->GetNumPoints() == 0)
		{
			return false;
		}

		while (!Element->Execute(Context.Get())) {}

		const FName PopulatedPin = bAllPass ? PCGPinConstants::DefaultInFilterLabel : PCGPinConstants::DefaultOutFilterLabel;
		const TArray<FPCGTaggedData> Outputs = Context->OutputData.GetInputsByPin(PopulatedPin);
		TestEqual(TEXT("Populated output"), Outputs.Num(), 1);
		if (Outputs.Num() != 1)
		{
			return false;
		}

		const UPCGBasePointData* Output = Cast<UPCGBasePointData>(Outputs[0].Data);
		TestNotNull(TEXT("Point output"), Output);
		if (Output == nullptr)
		{
			return false;
		}

		TestTrue(TEXT("Converted cached data is copied, not forwarded"), Output != CachedPoints);
		TestEqual(TEXT("Converted points retained"), Output->GetNumPoints(), CachedPoints->GetNumPoints());
	}

	return true;
}

#endif // WITH_EDITOR
