// Copyright Epic Games, Inc. All Rights Reserved.

#include "Elements/PCGBoundsModifier.h"

#include "PCGContext.h"
#include "Data/PCGBasePointData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGBoundsModifier)

#define LOCTEXT_NAMESPACE "PCGBoundsModifier"

namespace PCGBoundsModifier
{
	// TODO: Evaluate this value for optimization
	// An evolving best guess for the most optimized number of points to operate per thread per slice
	static constexpr int32 PointsPerChunk = 65536;
}

FPCGElementPtr UPCGBoundsModifierSettings::CreateElement() const
{
	return MakeShared<FPCGBoundsModifier>();
}

#if WITH_EDITOR
FText UPCGBoundsModifierSettings::GetNodeTooltipText() const
{
	return LOCTEXT("BoundsModifierNodeTooltip", "Applies a transformation on the point bounds & optionally its steepness.");
}
#endif // WITH_EDITOR

EPCGPointNativeProperties FPCGBoundsModifier::GetPropertiesToAllocate(const UPCGBasePointData* Input) const
{
	EPCGPointNativeProperties PropertiesToAllocate = Input->GetAllocatedProperties();
	
	PropertiesToAllocate |= EPCGPointNativeProperties::BoundsMin;
	PropertiesToAllocate |= EPCGPointNativeProperties::BoundsMax;
	PropertiesToAllocate |= EPCGPointNativeProperties::Steepness;

	return PropertiesToAllocate;
}

bool FPCGBoundsModifier::ExecuteInternal(FPCGContext* Context) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGBoundsModifier::Execute);

	check(Context);
	FPCGBoundsModifier::ContextType* BoundsModifierContext = static_cast<FPCGBoundsModifier::ContextType*>(Context);

	const UPCGBoundsModifierSettings* Settings = Context->GetInputSettings<UPCGBoundsModifierSettings>();
	check(Settings);

	switch (Settings->Mode)
	{
		case EPCGBoundsModifierMode::Intersect:
			return ExecutePointOperation(BoundsModifierContext, [Settings](const UPCGBasePointData* InputData, UPCGBasePointData* OutputData, int32 StartIndex, int32 Count)
			{
				InputData->CopyPointsTo(OutputData, StartIndex, StartIndex, Count);

				TPCGValueRange<FVector> BoundsMinRange = OutputData->GetBoundsMinValueRange();
				TPCGValueRange<FVector> BoundsMaxRange = OutputData->GetBoundsMaxValueRange();
				TPCGValueRange<float> SteepnessRange = OutputData->GetSteepnessValueRange();

				const FBox SettingsBounds(Settings->BoundsMin, Settings->BoundsMax);

				for (int32 Index = StartIndex; Index < (StartIndex + Count); ++Index)
				{
					FVector& BoundsMin = BoundsMinRange[Index];
					FVector& BoundsMax = BoundsMaxRange[Index];
					const FBox LocalBounds = PCGPointHelpers::GetLocalBounds(BoundsMin, BoundsMax);
					PCGPointHelpers::SetLocalBounds(LocalBounds.Overlap(SettingsBounds), BoundsMin, BoundsMax);
				
					if (Settings->bAffectSteepness)
					{
						SteepnessRange[Index] = FMath::Min(SteepnessRange[Index], Settings->Steepness);
					}
				}

				return true;
			}, PCGBoundsModifier::PointsPerChunk);

		case EPCGBoundsModifierMode::Include:
			return ExecutePointOperation(BoundsModifierContext, [Settings](const UPCGBasePointData* InputData, UPCGBasePointData* OutputData, int32 StartIndex, int32 Count)
			{
				InputData->CopyPointsTo(OutputData, StartIndex, StartIndex, Count);

				TPCGValueRange<FVector> BoundsMinRange = OutputData->GetBoundsMinValueRange();
				TPCGValueRange<FVector> BoundsMaxRange = OutputData->GetBoundsMaxValueRange();
				TPCGValueRange<float> SteepnessRange = OutputData->GetSteepnessValueRange();

				const FBox SettingsBounds(Settings->BoundsMin, Settings->BoundsMax);

				for (int32 Index = StartIndex; Index < (StartIndex + Count); ++Index)
				{
					FVector& BoundsMin = BoundsMinRange[Index];
					FVector& BoundsMax = BoundsMaxRange[Index];
					const FBox LocalBounds = PCGPointHelpers::GetLocalBounds(BoundsMin, BoundsMax);
					PCGPointHelpers::SetLocalBounds(LocalBounds + SettingsBounds, BoundsMin, BoundsMax);
				
					if (Settings->bAffectSteepness)
					{
						SteepnessRange[Index] = FMath::Max(SteepnessRange[Index], Settings->Steepness);
					}
				}

				return true;
			}, PCGBoundsModifier::PointsPerChunk);

		case EPCGBoundsModifierMode::Translate:
			return ExecutePointOperation(BoundsModifierContext, [Settings](const UPCGBasePointData* InputData, UPCGBasePointData* OutputData, int32 StartIndex, int32 Count)
			{
				InputData->CopyPointsTo(OutputData, StartIndex, StartIndex, Count);

				TPCGValueRange<FVector> BoundsMinRange = OutputData->GetBoundsMinValueRange();
				TPCGValueRange<FVector> BoundsMaxRange = OutputData->GetBoundsMaxValueRange();
				TPCGValueRange<float> SteepnessRange = OutputData->GetSteepnessValueRange();

				for (int32 Index = StartIndex; Index < (StartIndex + Count); ++Index)
				{
					BoundsMinRange[Index] += Settings->BoundsMin;
					BoundsMaxRange[Index] += Settings->BoundsMax;

					if (Settings->bAffectSteepness)
					{
						SteepnessRange[Index] = FMath::Clamp(SteepnessRange[Index] + Settings->Steepness, 0.0f, 1.0f);
					}
				}
						
				return true;
			}, PCGBoundsModifier::PointsPerChunk);

		case EPCGBoundsModifierMode::Scale:
			return ExecutePointOperation(BoundsModifierContext, [Settings](const UPCGBasePointData* InputData, UPCGBasePointData* OutputData, int32 StartIndex, int32 Count)
			{
				InputData->CopyPointsTo(OutputData, StartIndex, StartIndex, Count);
							
				TPCGValueRange<FVector> BoundsMinRange = OutputData->GetBoundsMinValueRange();
				TPCGValueRange<FVector> BoundsMaxRange = OutputData->GetBoundsMaxValueRange();
				TPCGValueRange<float> SteepnessRange = OutputData->GetSteepnessValueRange();

				for (int32 Index = StartIndex; Index < (StartIndex + Count); ++Index)
				{
					BoundsMinRange[Index] *= Settings->BoundsMin;
					BoundsMaxRange[Index] *= Settings->BoundsMax;

					if (Settings->bAffectSteepness)
					{
						SteepnessRange[Index] = FMath::Clamp(SteepnessRange[Index] * Settings->Steepness, 0.0f, 1.0f);
					}
				}
			
				return true;
			}, PCGBoundsModifier::PointsPerChunk);

		case EPCGBoundsModifierMode::Set:
			return ExecutePointOperation(BoundsModifierContext, [Settings](const UPCGBasePointData* InputData, UPCGBasePointData* OutputData, int32 StartIndex, int32 Count)
			{
				InputData->CopyPointsTo(OutputData, StartIndex, StartIndex, Count);

				TPCGValueRange<FVector> BoundsMinRange = OutputData->GetBoundsMinValueRange();
				TPCGValueRange<FVector> BoundsMaxRange = OutputData->GetBoundsMaxValueRange();
				TPCGValueRange<float> SteepnessRange = OutputData->GetSteepnessValueRange();

				const FBox SettingsBounds(Settings->BoundsMin, Settings->BoundsMax);

				for (int32 Index = StartIndex; Index < (StartIndex + Count); ++Index)
				{
					PCGPointHelpers::SetLocalBounds(SettingsBounds, BoundsMinRange[Index], BoundsMaxRange[Index]);
				
					if (Settings->bAffectSteepness)
					{
						SteepnessRange[Index] = Settings->Steepness;
					}
				}

				return true;
			}, PCGBoundsModifier::PointsPerChunk);

		default:
			checkNoEntry();
			return true;
	}
}

#undef LOCTEXT_NAMESPACE
