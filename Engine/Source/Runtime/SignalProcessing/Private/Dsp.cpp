// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DSP/Dsp.h"

#include "DSP/FloatArrayMath.h"

namespace Audio
{
	void EncodeMidSide(
		const FAlignedFloatBuffer& InLeftChannel,
		const FAlignedFloatBuffer& InRightChannel,
		FAlignedFloatBuffer& OutMidChannel,
		FAlignedFloatBuffer& OutSideChannel)
	{
		const int32 LeftInNumElements = InLeftChannel.Num();
		const int32 RightInNumElements = InRightChannel.Num();
		const bool bInputChannelsEqual = LeftInNumElements == RightInNumElements;
		const bool bOutputChannelsBigEnough = (OutMidChannel.Num() >= LeftInNumElements) && (OutSideChannel.Num() >= LeftInNumElements);

		if (!bInputChannelsEqual || !bOutputChannelsBigEnough)
		{
			return;
		}

		OutMidChannel.Reset(LeftInNumElements);
		OutSideChannel.Reset(LeftInNumElements);
		OutMidChannel.AddUninitialized(LeftInNumElements);
		OutSideChannel.AddUninitialized(LeftInNumElements);

		EncodeMidSide(InLeftChannel, InRightChannel, TArrayView<float>(OutMidChannel), TArrayView<float>(OutSideChannel));
	}

	void EncodeMidSide(
		TArrayView<const float> InLeftChannel,
		TArrayView<const float> InRightChannel,
		TArrayView<float> OutMidChannel,
		TArrayView<float> OutSideChannel)
	{
		const int32 NumElements = InLeftChannel.Num();
		const bool bInputChannelsEqual = NumElements == InRightChannel.Num();
		const bool bOutputChannelsBigEnough = (OutMidChannel.Num() >= NumElements) && (OutSideChannel.Num() >= NumElements);

		if (!bInputChannelsEqual || !bOutputChannelsBigEnough)
		{
			return;
		}

		// The Array* math requires the output to match the input exactly, so ignore any extra room.
		ArraySubtract(InLeftChannel, InRightChannel, OutSideChannel.Left(NumElements));

		//Output
		ArraySum(InLeftChannel, InRightChannel, OutMidChannel.Left(NumElements));
	}

	void DecodeMidSide(
		const FAlignedFloatBuffer& InMidChannel,
		const FAlignedFloatBuffer& InSideChannel,
		FAlignedFloatBuffer& OutLeftChannel,
		FAlignedFloatBuffer& OutRightChannel)
	{
		const int32 LeftInNumElements = InMidChannel.Num();
		const int32 RightInNumElements = InSideChannel.Num();
		const bool bInputChannelsEqual = LeftInNumElements == RightInNumElements;
		const bool bOutputChannelsBigEnough = (OutLeftChannel.Num() >= LeftInNumElements) && (OutRightChannel.Num() >= LeftInNumElements);

		if (!bInputChannelsEqual || !bOutputChannelsBigEnough)
		{
			return;
		}

		OutLeftChannel.Reset(LeftInNumElements);
		OutRightChannel.Reset(LeftInNumElements);
		OutLeftChannel.AddUninitialized(InMidChannel.Num());
		OutRightChannel.AddUninitialized(InSideChannel.Num());

		DecodeMidSide(InMidChannel, InSideChannel, TArrayView<float>(OutLeftChannel), TArrayView<float>(OutRightChannel));
	}

	void DecodeMidSide(
		TArrayView<const float> InMidChannel,
		TArrayView<const float> InSideChannel,
		TArrayView<float> OutLeftChannel,
		TArrayView<float> OutRightChannel)
	{
		const int32 NumElements = InMidChannel.Num();
		const bool bInputChannelsEqual = NumElements == InSideChannel.Num();
		const bool bOutputChannelsBigEnough = (OutLeftChannel.Num() >= NumElements) && (OutRightChannel.Num() >= NumElements);

		if (!bInputChannelsEqual || !bOutputChannelsBigEnough)
		{
			return;
		}

		// Calculate the average value between the two signals at each sample
		const float AverageScale = 0.5f;

		// The Array* math requires the output to match the input exactly, so ignore any extra room.
		const TArrayView<float> OutLeft = OutLeftChannel.Left(NumElements);
		const TArrayView<float> OutRight = OutRightChannel.Left(NumElements);

		ArrayWeightedSum(InMidChannel, AverageScale, InSideChannel, AverageScale, OutLeft);

		ArraySubtract(InMidChannel, InSideChannel, OutRight);
		ArrayMultiplyByConstantInPlace(OutRight, AverageScale);
	}

}
