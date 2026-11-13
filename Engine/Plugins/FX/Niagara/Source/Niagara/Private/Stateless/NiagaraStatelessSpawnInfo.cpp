// Copyright Epic Games, Inc. All Rights Reserved.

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
					if (SpawnTime.Max < 0.0f || SpawnTime.Min >= LoopDuration.Get(SpawnTime.Min + UE_SMALL_NUMBER))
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
