// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseVM/VVMVerseModuleClass.h"

#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMPersistence.h"
#include "VerseVM/VVMVerse.h"

void UVerseModuleClass::PostLoad()
{
	Super::PostLoad();

	if (bHasPersistentMaps)
	{
		if (Verse::IEngineEnvironment* Environment = Verse::VerseVM::GetEngineEnvironment())
		{
			Environment->GetPersistence()->OnPersistentMapsPairable().Broadcast();
		}
	}
}
