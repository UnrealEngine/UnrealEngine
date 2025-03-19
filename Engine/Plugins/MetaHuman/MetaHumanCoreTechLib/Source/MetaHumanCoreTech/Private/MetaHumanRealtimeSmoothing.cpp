// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanRealtimeSmoothing.h"

#include "GuiToRawControlsUtils.h"
#include "Math/TransformCalculus3D.h"

DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanRealtimeSmoothing, Log, All)



UMetaHumanRealtimeSmoothingParams::UMetaHumanRealtimeSmoothingParams()
{
	Parameters = FMetaHumanRealtimeSmoothing::GetDefaultSmoothingParams();
}



// If you change these defaults remember to recreate the DefaultSmoothing asset

TMap<FName, uint8> FMetaHumanRealtimeSmoothing::DefaultRollingAverage = {
	{ "CTRL_expressions_eyeUpperLidUpL", 2 },
	{ "CTRL_expressions_eyeUpperLidUpR", 2 },
	{ "CTRL_expressions_mouthLipsBlowL", 2 },
	{ "CTRL_expressions_mouthLipsBlowR", 2 },
	{ "CTRL_expressions_mouthUpperLipRaiseL", 2 },
	{ "CTRL_expressions_mouthUpperLipRaiseR", 2 },
	{ "CTRL_expressions_mouthLowerLipDepressL", 2 },
	{ "CTRL_expressions_mouthLowerLipDepressR", 2 },
	{ "CTRL_expressions_mouthCornerPullL", 2 },
	{ "CTRL_expressions_mouthCornerPullR", 2 },
	{ "CTRL_expressions_mouthStretchL", 2 },
	{ "CTRL_expressions_mouthStretchR", 2 },
	{ "CTRL_expressions_mouthStretchLipsCloseL", 2 },
	{ "CTRL_expressions_mouthStretchLipsCloseR", 2 },
	{ "CTRL_expressions_mouthDimpleL", 2 },
	{ "CTRL_expressions_mouthDimpleR", 2 },
	{ "CTRL_expressions_mouthCornerDepressL", 2 },
	{ "CTRL_expressions_mouthCornerDepressR", 2 },
	{ "CTRL_expressions_mouthLipsPurseUL", 2 },
	{ "CTRL_expressions_mouthLipsPurseUR", 2 },
	{ "CTRL_expressions_mouthLipsPurseDL", 2 },
	{ "CTRL_expressions_mouthLipsPurseDR", 2 },
	{ "CTRL_expressions_mouthLipsTowardsUL", 2 },
	{ "CTRL_expressions_mouthLipsTowardsUR", 2 },
	{ "CTRL_expressions_mouthLipsTowardsDL", 2 },
	{ "CTRL_expressions_mouthLipsTowardsDR", 2 },
	{ "CTRL_expressions_mouthLipsTogetherUL", 2 },
	{ "CTRL_expressions_mouthLipsTogetherUR", 2 },
	{ "CTRL_expressions_mouthLipsTogetherDL", 2 },
	{ "CTRL_expressions_mouthLipsTogetherDR", 2 },
	{ "CTRL_expressions_mouthLipsTightenUL", 2 },
	{ "CTRL_expressions_mouthLipsTightenUR", 2 },
	{ "CTRL_expressions_mouthLipsTightenDL", 2 },
	{ "CTRL_expressions_mouthLipsTightenDR", 2 },
	{ "CTRL_expressions_mouthLipsPressL", 2 },
	{ "CTRL_expressions_mouthLipsPressR", 2 },
	{ "CTRL_expressions_mouthSharpCornerPullL", 2 },
	{ "CTRL_expressions_mouthSharpCornerPullR", 2 },
	{ "CTRL_expressions_mouthStickyUC", 2 },
	{ "CTRL_expressions_mouthStickyUINL", 2 },
	{ "CTRL_expressions_mouthStickyUINR", 2 },
	{ "CTRL_expressions_mouthStickyUOUTL", 2 },
	{ "CTRL_expressions_mouthStickyUOUTR", 2 },
	{ "CTRL_expressions_mouthStickyDC", 2 },
	{ "CTRL_expressions_mouthStickyDINL", 2 },
	{ "CTRL_expressions_mouthStickyDINR", 2 },
	{ "CTRL_expressions_mouthStickyDOUTL", 2 },
	{ "CTRL_expressions_mouthStickyDOUTR", 2 },
	{ "CTRL_expressions_mouthLipsStickyLPh1", 2 },
	{ "CTRL_expressions_mouthLipsStickyLPh2", 2 },
	{ "CTRL_expressions_mouthLipsStickyLPh3", 2 },
	{ "CTRL_expressions_mouthLipsStickyRPh1", 2 },
	{ "CTRL_expressions_mouthLipsStickyRPh2", 2 },
	{ "CTRL_expressions_mouthLipsStickyRPh3", 2 },
	{ "CTRL_expressions_mouthLipsPushUL", 2 },
	{ "CTRL_expressions_mouthLipsPushUR", 2 },
	{ "CTRL_expressions_mouthLipsPushDL", 2 },
	{ "CTRL_expressions_mouthLipsPushDR", 2 },
	{ "CTRL_expressions_mouthLipsPullUL", 2 },
	{ "CTRL_expressions_mouthLipsPullUR", 2 },
	{ "CTRL_expressions_mouthLipsPullDL", 2 },
	{ "CTRL_expressions_mouthLipsPullDR", 2 },
	{ "CTRL_expressions_mouthLipsThinUL", 2 },
	{ "CTRL_expressions_mouthLipsThinUR", 2 },
	{ "CTRL_expressions_mouthLipsThinDL", 2 },
	{ "CTRL_expressions_mouthLipsThinDR", 2 },
	{ "CTRL_expressions_mouthLipsThickUL", 2 },
	{ "CTRL_expressions_mouthLipsThickUR", 2 },
	{ "CTRL_expressions_mouthLipsThickDL", 2 },
	{ "CTRL_expressions_mouthLipsThickDR", 2 },
	{ "CTRL_expressions_mouthLipsThinInwardUL", 2 },
	{ "CTRL_expressions_mouthLipsThinInwardUR", 2 },
	{ "CTRL_expressions_mouthLipsThinInwardDL", 2 },
	{ "CTRL_expressions_mouthLipsThinInwardDR", 2 },
	{ "CTRL_expressions_mouthLipsThickInwardUL", 2 },
	{ "CTRL_expressions_mouthLipsThickInwardUR", 2 },
	{ "CTRL_expressions_mouthLipsThickInwardDL", 2 },
	{ "CTRL_expressions_mouthLipsThickInwardDR", 2 },
	{ "CTRL_expressions_mouthCornerSharpenUL", 2 },
	{ "CTRL_expressions_mouthCornerSharpenUR", 2 },
	{ "CTRL_expressions_mouthCornerSharpenDL", 2 },
	{ "CTRL_expressions_mouthCornerSharpenDR", 2 },
	{ "CTRL_expressions_mouthCornerRounderUL", 2 },
	{ "CTRL_expressions_mouthCornerRounderUR", 2 },
	{ "CTRL_expressions_mouthCornerRounderDL", 2 },
	{ "CTRL_expressions_mouthCornerRounderDR", 2 },
	{ "CTRL_expressions_mouthUpperLipShiftLeft", 2 },
	{ "CTRL_expressions_mouthUpperLipShiftRight", 2 },
	{ "CTRL_expressions_mouthLowerLipShiftLeft", 2 },
	{ "CTRL_expressions_mouthLowerLipShiftRight", 2 },
	{ "CTRL_expressions_mouthCornerUpL", 2 },
	{ "CTRL_expressions_mouthCornerUpR", 2 },
	{ "CTRL_expressions_mouthCornerDownL", 2 },
	{ "CTRL_expressions_mouthCornerDownR", 2 },
	{ "CTRL_expressions_mouthCornerWideL", 2 },
	{ "CTRL_expressions_mouthCornerWideR", 2 },
	{ "CTRL_expressions_mouthCornerNarrowL", 2 },
	{ "CTRL_expressions_mouthCornerNarrowR", 2 },
	{ "CTRL_expressions_jawOpen", 2 },
	{ "CTRL_expressions_jawChinRaiseDL", 2 },
	{ "CTRL_expressions_jawChinRaiseDR", 2 },
	{ "CTRL_expressions_jawChinRaiseUL", 2 },
	{ "CTRL_expressions_jawChinRaiseUR", 2 },
	{ "CTRL_expressions_jawChinCompressL", 2 },
	{ "CTRL_expressions_jawChinCompressR", 2 },
	{ "CTRL_expressions_jawOpenExtreme", 2 },

	{ "CTRL_expressions_browDownL", 3 },
	{ "CTRL_expressions_browDownR", 3 },
	{ "CTRL_expressions_browLateralL", 3 },
	{ "CTRL_expressions_browLateralR", 3 },
	{ "CTRL_expressions_browRaiseInL", 3 },
	{ "CTRL_expressions_browRaiseInR", 3 },
	{ "CTRL_expressions_browRaiseOuterL", 3 },
	{ "CTRL_expressions_browRaiseOuterR", 3 },
	{ "CTRL_expressions_mouthFunnelUL", 3 },
	{ "CTRL_expressions_mouthFunnelUR", 3 },
	{ "CTRL_expressions_mouthFunnelDL", 3 },
	{ "CTRL_expressions_mouthFunnelDR", 3 },
	{ "CTRL_expressions_jawLeft", 3 },
	{ "CTRL_expressions_jawRight", 3 },
	{ "CTRL_expressions_jawFwd", 3 },
	{ "CTRL_expressions_jawBack", 3 },
	{ "CTRL_expressions_jawClenchL", 3 },
	{ "CTRL_expressions_jawClenchR", 3 }
};

TMap<FName, TPair<float, float>> FMetaHumanRealtimeSmoothing::DefaultOneEuro = {
	{ "HeadOrientation", { 5000, 5 } },
	{ "HeadTranslationX", { 5000, 5 } },
	{ "HeadTranslationY", { 5000, 5 } },
	{ "HeadTranslationZ", { 5000, 5 } }
};

FMetaHumanRealtimeSmoothing::FMetaHumanRealtimeSmoothing(const TMap<FName, FMetaHumanRealtimeSmoothingParam>& InSmoothingParams) : SmoothingParams(InSmoothingParams)
{
	for (const TPair<FName, FMetaHumanRealtimeSmoothingParam>& SmoothingParam : SmoothingParams)
	{
		if (SmoothingParam.Value.Method == EMetaHumanRealtimeSmoothingParamMethod::RollingAverage)
		{
			const uint8 FrameCount = SmoothingParam.Value.RollingAverageFrame;
			if (FrameCount > RollingAverageMaxBufferSize)
			{
				RollingAverageMaxBufferSize = FrameCount;
			}
		}
		else if (SmoothingParam.Value.Method == EMetaHumanRealtimeSmoothingParamMethod::OneEuro)
		{
			FMetaHumanOneEuroFilter OneEuroFilter;

			OneEuroFilter.SetCutoffSlope(SmoothingParam.Value.OneEuroSlope);
			OneEuroFilter.SetMinCutoff(SmoothingParam.Value.OneEuroMinCutoff);

			if (IsOrientation(SmoothingParam.Key))
			{
				for (int32 Index = 0; Index < 3; ++Index)
				{
					OneEuroYAxis[Index] = OneEuroFilter;
					OneEuroXAxis[Index] = OneEuroFilter;
				}
			}
			else
			{

				OneEuroFilters.Add(SmoothingParam.Key, OneEuroFilter);
			}
		}
		else
		{
			check(false);
		}
	}
}

TMap<FName, FMetaHumanRealtimeSmoothingParam> FMetaHumanRealtimeSmoothing::GetDefaultSmoothingParams()
{
	TMap<FName, FMetaHumanRealtimeSmoothingParam> SmoothingParams;

	TMap<FString, float> RawControls = GuiToRawControlsUtils::ConvertGuiToRawControls(TMap<FString, float> {});
	RawControls.Add("HeadOrientation", 0); // Add in orientation and translation controls to the list.
	RawControls.Add("HeadTranslationX", 0);
	RawControls.Add("HeadTranslationY", 0);
	RawControls.Add("HeadTranslationZ", 0);

	for (const TPair<FString, float>& RawControl : RawControls)
	{
		const FName Key = FName(RawControl.Key);

		FMetaHumanRealtimeSmoothingParam SmoothingParam;

		if (DefaultOneEuro.Contains(Key))
		{
			SmoothingParam.Method = EMetaHumanRealtimeSmoothingParamMethod::OneEuro;
			SmoothingParam.OneEuroSlope = DefaultOneEuro[Key].Key;
			SmoothingParam.OneEuroMinCutoff = DefaultOneEuro[Key].Value;
		}
		else
		{
			uint8 FrameCount = DefaultRollingAverageFrameCount;

			if (DefaultRollingAverage.Contains(Key))
			{
				FrameCount = DefaultRollingAverage[Key];
			}

			SmoothingParam.Method = EMetaHumanRealtimeSmoothingParamMethod::RollingAverage;
			SmoothingParam.RollingAverageFrame = FrameCount;
		}

		SmoothingParams.Emplace(Key, SmoothingParam);
	}

	return SmoothingParams;
}

bool FMetaHumanRealtimeSmoothing::ProcessFrame(const TArray<FName>& InPropertyNames, TArray<float>& InOutFrame, double InDeltaTime)
{
	if (RollingAverageMaxBufferSize == 0)
	{
		UE_LOG(LogMetaHumanRealtimeSmoothing, Warning, TEXT("Invalid max buffer size. All values are unmodified."));
		return false;
	}

	if (RollingAverageBuffer.Num() >= RollingAverageMaxBufferSize)
	{
		RollingAverageBuffer.RemoveAt(0);
	}

	RollingAverageBuffer.Add(InOutFrame);

	for (const TPair<FName, FMetaHumanRealtimeSmoothingParam>& SmoothingParamPair : SmoothingParams)
	{
		const FName PropertyName = SmoothingParamPair.Key;
		const FMetaHumanRealtimeSmoothingParam& SmoothingParam = SmoothingParamPair.Value;

		const bool bIsOrientation = IsOrientation(PropertyName);

		int32 PropertyIndex = INDEX_NONE;
		int32 RollIndex = INDEX_NONE;
		int32 PitchIndex = INDEX_NONE;
		int32 YawIndex = INDEX_NONE;

		if (bIsOrientation)
		{
			RollIndex = InPropertyNames.Find("HeadRoll");
			PitchIndex = InPropertyNames.Find("HeadPitch");
			YawIndex = InPropertyNames.Find("HeadYaw");

			if (RollIndex == INDEX_NONE || PitchIndex == INDEX_NONE || YawIndex == INDEX_NONE)
			{
				UE_LOG(LogMetaHumanRealtimeSmoothing, Warning, TEXT("Specified property name HeadRoll/HeadPitch/HeadYaw not found. Check pre processor configuration."));
				continue;
			}
		}
		else
		{
			PropertyIndex = InPropertyNames.Find(PropertyName);

			if (PropertyIndex == INDEX_NONE)
			{
				UE_LOG(LogMetaHumanRealtimeSmoothing, Warning, TEXT("Specified property name %s not found. Check pre processor configuration."), *PropertyName.ToString());
				continue;
			}
		}

		if (SmoothingParam.Method == EMetaHumanRealtimeSmoothingParamMethod::RollingAverage)
		{
			const uint8 FrameCount = SmoothingParam.RollingAverageFrame;

			if (FrameCount <= 0)
			{
				UE_LOG(LogMetaHumanRealtimeSmoothing, Error, TEXT("Encountered invalid frame count %d for property name %s. Skipping."), FrameCount, *PropertyName.ToString());
				continue;
			}

			const int32 FinalBufferIndex = RollingAverageBuffer.Num() - 1;
			const int32 MinIndex = FMath::Max(FinalBufferIndex - (FrameCount - 1), 0);

			float Total = 0.0;
			FVector YAxis = FVector::ZeroVector; // Look at vector
			FVector XAxis = FVector::ZeroVector; // Up vector

			// Iterate the buffer array in reverse order to ensure the latest frame values are used when we don't use the max buffer size.
			for (int32 BufferIndex = FinalBufferIndex; BufferIndex >= MinIndex; --BufferIndex)
			{
				const TArray<float>& BufferedFrameData = RollingAverageBuffer[BufferIndex];

				if (bIsOrientation)
				{
					const FTransform Transform(FRotator(BufferedFrameData[PitchIndex], BufferedFrameData[YawIndex], BufferedFrameData[RollIndex]));

					YAxis += Transform.GetUnitAxis(EAxis::Y);
					XAxis += Transform.GetUnitAxis(EAxis::X);
				}
				else
				{
					Total += BufferedFrameData[PropertyIndex];
				}
			}

			if (bIsOrientation)
			{
				const FMatrix RotationMatrix = FRotationMatrix::MakeFromYX(YAxis, XAxis);
				const FRotator Rotator = TransformConverter<FRotator>::Convert(RotationMatrix);

				InOutFrame[RollIndex] = Rotator.Roll;
				InOutFrame[PitchIndex] = Rotator.Pitch;
				InOutFrame[YawIndex] = Rotator.Yaw;
			}
			else
			{
				InOutFrame[PropertyIndex] = Total / (FinalBufferIndex - MinIndex + 1);
			}
		}
		else if (SmoothingParam.Method == EMetaHumanRealtimeSmoothingParamMethod::OneEuro)
		{
			if (bIsOrientation)
			{
				const FTransform Transform(FRotator(InOutFrame[PitchIndex], InOutFrame[YawIndex], InOutFrame[RollIndex]));

				FVector YAxis = Transform.GetUnitAxis(EAxis::Y);
				FVector XAxis = Transform.GetUnitAxis(EAxis::X);

				for (int32 Index = 0; Index < 3; ++Index)
				{
					YAxis[Index] = OneEuroYAxis[Index].Filter(YAxis[Index], InDeltaTime);
					XAxis[Index] = OneEuroXAxis[Index].Filter(XAxis[Index], InDeltaTime);
				}

				const FMatrix RotationMatrix = FRotationMatrix::MakeFromYX(YAxis, XAxis);
				const FRotator Rotator = TransformConverter<FRotator>::Convert(RotationMatrix);

				InOutFrame[RollIndex] = Rotator.Roll;
				InOutFrame[PitchIndex] = Rotator.Pitch;
				InOutFrame[YawIndex] = Rotator.Yaw;
			}
			else
			{
				InOutFrame[PropertyIndex] = OneEuroFilters[PropertyName].Filter(InOutFrame[PropertyIndex], InDeltaTime);
			}
		}
		else
		{
			check(false);
		}
	}

	return true;
}

bool FMetaHumanRealtimeSmoothing::IsOrientation(const FName& InProperty) const
{
	return InProperty == "HeadOrientation";
}
