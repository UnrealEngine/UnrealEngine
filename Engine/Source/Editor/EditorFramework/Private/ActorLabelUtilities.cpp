// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Editor/ActorLabelUtilities.h"

FSetActorLabelUniqueDelegate& FActorLabelUtilities::GetSetActorLabelUniqueDelegate()
{
	static FSetActorLabelUniqueDelegate Delegate;
	return Delegate;
}

FRenameExistingActorDelegate& FActorLabelUtilities::GetRenameExistingActorDelegate()
{
	static FRenameExistingActorDelegate Delegate;
	return Delegate;
}

bool FActorLabelUtilities::SplitActorLabel(FString& InOutLabel, int32& OutIdx)
{
	// Look at the label and see if it ends in a number and separate them
	const TArray<TCHAR, FString::AllocatorType>& LabelCharArray = InOutLabel.GetCharArray();
	for (int32 CharIdx = LabelCharArray.Num() - 1; CharIdx >= 0; CharIdx--)
	{
		if (CharIdx == 0 || !FChar::IsDigit(LabelCharArray[CharIdx - 1]))
		{
			FString Idx = InOutLabel.RightChop(CharIdx);
			if (Idx.Len() > 0)
			{
				InOutLabel.LeftInline(CharIdx);
				OutIdx = FCString::Atoi(*Idx);
				return true;
			}
			break;
		}
	}
	return false;
}

void FActorLabelUtilities::SetActorLabelUnique(AActor* Actor, const FString& NewActorLabel, const FCachedActorLabels* InExistingActorLabels)
{
	if (GetSetActorLabelUniqueDelegate().IsBound())
	{
		GetSetActorLabelUniqueDelegate().Execute(Actor, NewActorLabel, InExistingActorLabels);
	}
}

void FActorLabelUtilities::RenameExistingActor(AActor* Actor, const FString& NewActorLabel, bool bMakeUnique)
{
	if (GetRenameExistingActorDelegate().IsBound())
	{
		GetRenameExistingActorDelegate().Execute(Actor, NewActorLabel, bMakeUnique);
	}
}
