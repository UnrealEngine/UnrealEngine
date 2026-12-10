// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundAbsenceTail.h"

#include "Algo/AllOf.h"
#include "DSP/FloatArrayMath.h"
#include "HAL/IConsoleManager.h"
#include "MetasoundOperatorSettings.h"

namespace Metasound::AbsenceTail
{
	namespace Private
	{
		float Threshold = 1.0e-6f;

		FAutoConsoleVariableRef CVarThreshold(
			TEXT("au.MetaSound.AbsenceTail.Threshold"),
			Threshold,
			TEXT("Block peak under which a stateful MetaSound node's tail counts as gone and its output may go absent. Default 1e-6 (-120 dBFS)."),
			ECVF_Default);
	}

	float GetThreshold()
	{
		return Private::Threshold;
	}

	int32 GetQuietBlocks(const FOperatorSettings& InSettings, const float InSeconds)
	{
		const int32 FramesPerBlock = InSettings.GetNumFramesPerBlock();
		if (FramesPerBlock <= 0)
		{
			return 2;
		}
		return FMath::Max(2, FMath::CeilToInt32(InSeconds * InSettings.GetSampleRate() / FramesPerBlock));
	}

	bool IsBelowThreshold(const TArrayView<const float> InBlock)
	{
		const float Threshold = Private::Threshold;
		if (InBlock.IsEmpty())
		{
			return true;
		}
		if (!(Audio::ArrayMaxAbsValue(InBlock) < Threshold))
		{
			return false;
		}

		// A vector max can pass a NaN over a loud sample, so a quiet answer is confirmed sample by sample; a NaN is
		// never quiet. The second pass costs a block only when the first already said quiet.
		return Algo::AllOf(InBlock, [Threshold](const float InSample) { return FMath::Abs(InSample) < Threshold; });
	}
}
