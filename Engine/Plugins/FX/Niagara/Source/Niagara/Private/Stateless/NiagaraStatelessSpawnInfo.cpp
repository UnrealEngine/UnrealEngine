// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stateless/NiagaraStatelessSpawnInfo.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraStatelessSpawnInfo)

bool FNiagaraStatelessSpawnInfo::IsValid(TOptional<float> LoopDuration) const
{
	if (bEnabled)
	{
		switch (Type)
		{
			case ENiagaraStatelessSpawnInfoType::Burst:
			{
				if (!SpawnTime.IsBinding() && !SpawnTime.IsExpression())
				{
					const float EarliestTime = FMath::Min(SpawnTime.Min, SpawnTime.Max);
					const float LatestTime = FMath::Max(SpawnTime.Min, SpawnTime.Max);
					if (LatestTime < 0.0f || EarliestTime >= LoopDuration.Get(EarliestTime + UE_SMALL_NUMBER))
					{
						return false;
					}
				}

				if (Amount.IsBinding() || Amount.IsExpression())
				{
					return true;
				}

				const FNiagaraStatelessRangeInt AmountRange = Amount.CalculateRange();
				return (AmountRange.Min + AmountRange.Max) > 0;
			}

			case ENiagaraStatelessSpawnInfoType::Rate:
				return Rate.IsBinding() || Rate.IsExpression() || (Rate.Min + Rate.Max) > 0.0f;

			default:
				checkNoEntry();
				return false;
		}
	}
	return false;
}
