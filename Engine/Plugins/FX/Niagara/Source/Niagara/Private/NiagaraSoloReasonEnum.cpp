// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraSoloReasonEnum.h"

#include "Misc/StringBuilder.h"
#include "Templates/Tuple.h"

FString LexToString(ENiagaraSoloReason Reasons)
{
	if (Reasons == ENiagaraSoloReason::None)
	{
		return TEXT("None");
	}

	static const TPair<ENiagaraSoloReason, const TCHAR*> ReasonNames[] =
	{
		{ ENiagaraSoloReason::ForceSolo,					TEXT("ForceSolo") },
		{ ENiagaraSoloReason::SimCache,						TEXT("SimCache") },
		{ ENiagaraSoloReason::FixedTickDelta,				TEXT("FixedTickDelta") },
		{ ENiagaraSoloReason::ParameterCollectionOverrides,	TEXT("ParameterCollectionOverrides") },
		{ ENiagaraSoloReason::AwaitingActivation,			TEXT("AwaitingActivation") },
	};

	ENiagaraSoloReason UnknownReasons = Reasons;

	TStringBuilder<256> StringBuilder;
	for (const TPair<ENiagaraSoloReason, const TCHAR*>& ReasonName : ReasonNames)
	{
		if (EnumHasAnyFlags(Reasons, ReasonName.Key))
		{
			if (StringBuilder.Len() > 0)
			{
				StringBuilder.Append(TEXT("|"));
			}
			StringBuilder.Append(ReasonName.Value);
			EnumRemoveFlags(UnknownReasons, ReasonName.Key);
		}
	}

	// Catches a new flag being added to the enum without a matching entry above.
	if (UnknownReasons != ENiagaraSoloReason::None)
	{
		if (StringBuilder.Len() > 0)
		{
			StringBuilder.Append(TEXT("|"));
		}
		StringBuilder.Appendf(TEXT("Unknown(0x%04x)"), uint16(UnknownReasons));
	}
	return StringBuilder.ToString();
}
