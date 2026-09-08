// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimSequenceLevelSequenceLink.h"
#include "LevelSequence.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimSequenceLevelSequenceLink)


void UAnimSequenceLevelSequenceLink::PostDuplicate(const bool bInDuplicateForPIE)
{
	Super::PostDuplicate(bInDuplicateForPIE);

#if WITH_EDITOR
	if (!bInDuplicateForPIE)
	{
		PathToLevelSequence.Reset();
		SkelTrackGuid.Invalidate();
	}
#endif
}

void UAnimSequenceLevelSequenceLink::SetLevelSequence(ULevelSequence* InLevelSequence)
{
	PathToLevelSequence = FSoftObjectPath(InLevelSequence);
}

ULevelSequence* UAnimSequenceLevelSequenceLink::ResolveLevelSequence()
{
	UObject *Object = PathToLevelSequence.TryLoad();
	return Cast<ULevelSequence>(Object);
}


UAnimSequenceLevelSequenceLink::UAnimSequenceLevelSequenceLink(class FObjectInitializer const& ObjectInitializer)
	: Super(ObjectInitializer)
{

}
