// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Data/PCGToolData.h"

#include "GameFramework/Actor.h"
#include "Graph/PCGSourceDataContainer.h"
#include "StructUtils/SharedStruct.h"

FName FPCGInteractiveToolWorkingBaseData::GetWorkingDataIdentifier() const
{
	return WorkingDataIdentifier;
}

FPCGGraphToolData::FPCGGraphToolData()
	: InitialActorClassToSpawn(AActor::StaticClass())
{

}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
#if WITH_EDITOR
void FPCGInteractiveToolDataContainer::MoveToSourceDataContainer(FPCGSourceDataContainer& OutContainer)
{
	// Copy existing structures into shared structures to be stored in the OutContainer
	for (const TInstancedStruct<FPCGInteractiveToolWorkingBaseData>& Data : ToolData)
	{
		if (const FPCGInteractiveToolWorkingBaseData* DataPtr = Data.GetPtr<FPCGInteractiveToolWorkingBaseData>())
		{
			OutContainer.Store(FPCGSourceDataStorageKey{DataPtr->GetWorkingDataIdentifier()}, Data);
		}
	}
	
	ToolData.Empty();
}
#endif // WITH_EDITOR

const TInstancedStruct<FPCGInteractiveToolWorkingBaseData>* FPCGInteractiveToolDataContainer::FindToolDataStruct(FName WorkingDataIdentifier) const
{
	for (const TInstancedStruct<FPCGInteractiveToolWorkingBaseData>& Data : ToolData)
	{
		if (const FPCGInteractiveToolWorkingBaseData* DataPtr = Data.GetPtr<FPCGInteractiveToolWorkingBaseData>(); DataPtr && DataPtr->GetWorkingDataIdentifier().IsEqual(WorkingDataIdentifier))
		{
			return &Data;
		}
	}

	return nullptr;
}

TInstancedStruct<FPCGInteractiveToolWorkingBaseData>* FPCGInteractiveToolDataContainer::FindMutableToolDataStruct(FName WorkingDataIdentifier)
{
	for (TInstancedStruct<FPCGInteractiveToolWorkingBaseData>& Data : ToolData)
	{
		if (const FPCGInteractiveToolWorkingBaseData* DataPtr = Data.GetPtr<FPCGInteractiveToolWorkingBaseData>(); DataPtr && DataPtr->GetWorkingDataIdentifier().IsEqual(WorkingDataIdentifier))
		{
			return &Data;
		}
	}

	return nullptr;
}

int32 FPCGInteractiveToolDataContainer::RemoveToolData(FName WorkingDataIdentifier)
{
	int32 Result = 0;
	for (auto It = ToolData.CreateIterator(); It; ++It)
	{
		if (const FPCGInteractiveToolWorkingBaseData* DataPtr = It->GetPtr<FPCGInteractiveToolWorkingBaseData>(); DataPtr && DataPtr->GetWorkingDataIdentifier().IsEqual(WorkingDataIdentifier))
		{
			It.RemoveCurrent();
			Result++;
		}
	}

	return Result;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS