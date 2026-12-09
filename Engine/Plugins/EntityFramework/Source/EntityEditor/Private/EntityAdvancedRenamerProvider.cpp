// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "EntityAdvancedRenamerProvider.h"

#include "EntityNameHelpers.h"
#include "SceneGraphUtil.h"

DEFINE_LOG_CATEGORY_STATIC(LogEntityAdvancedRenamer, Log, All);

FEntityAdvancedRenamerProvider::FEntityAdvancedRenamerProvider()
{
}

FEntityAdvancedRenamerProvider::~FEntityAdvancedRenamerProvider()
{
}

void FEntityAdvancedRenamerProvider::SetEntityList(const TArray<TWeakObjectPtr<verse::entity>>& InEntities)
{
	Entities.Empty();
	Entities.Append(InEntities);
}

verse::entity* FEntityAdvancedRenamerProvider::GetEntity(int32 InIndex) const
{
	if (!Entities.IsValidIndex(InIndex))
	{
		return nullptr;
	}

	return Entities[InIndex].Get();
}

int32 FEntityAdvancedRenamerProvider::Num() const
{
	return Entities.Num();
}

bool FEntityAdvancedRenamerProvider::IsValidIndex(int32 InIndex) const
{
	return Entities.IsValidIndex(InIndex) && Entities[InIndex].IsValid();
}

uint32 FEntityAdvancedRenamerProvider::GetHash(int32 InIndex) const
{
	verse::entity* Entity = GetEntity(InIndex);

	if (!IsValid(Entity))
	{
		return 0;
	}

	return GetTypeHash(Entity);
}

FString FEntityAdvancedRenamerProvider::GetOriginalName(int32 InIndex) const
{
	const verse::entity* Entity = GetEntity(InIndex);
	if (!IsValid(Entity))
	{
		return FString();
	}

	const FName FullName = Entity->GetFName();
	UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
	if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(FullName, &Result))
	{
		return Result.PlainName.Left(Result.SuffixIndex);
	}
	return Entity->GetName();
}

bool FEntityAdvancedRenamerProvider::RemoveIndex(int32 InIndex)
{
	if (!Entities.IsValidIndex(InIndex))
	{
		return false;
	}
	Entities.RemoveAt(InIndex);
	return true;
}

bool FEntityAdvancedRenamerProvider::CanRename(int32 InIndex) const
{
	const verse::entity* Entity = GetEntity(InIndex);
	return IsValid(Entity) && UE::SceneGraphUtil::CanRenameEntity(Entity);
}

bool FEntityAdvancedRenamerProvider::BeginRename()
{
	EntityToNewNameList.Reset(Num());
	return true;
}

bool FEntityAdvancedRenamerProvider::PrepareRename(int32 InIndex, const FString& InNewName)
{
	verse::entity* Entity = GetEntity(InIndex);
	if (!IsValid(Entity))
	{
		return false;
	}
	EntityToNewNameList.Add({ Entity , InNewName });
	return true;
}

bool FEntityAdvancedRenamerProvider::ExecuteRename()
{
	bool bAllSucceeded = true;
	for (const TTuple<TWeakObjectPtr<verse::entity>, FString>& EntityToNewName : EntityToNewNameList)
	{
		verse::entity* Entity = EntityToNewName.Key.Get();
		if (!IsValid(Entity))
		{
			UE_LOGF(LogEntityAdvancedRenamer, Warning, "Failed to rename an entity to '%ls': the entity no longer exists.", *EntityToNewName.Value);
			bAllSucceeded = false;
			continue;
		}

		if (!UE::SceneGraphUtil::CanRenameEntity(Entity))
		{
			UE_LOGF(LogEntityAdvancedRenamer, Warning, "Failed to rename entity '%ls' to '%ls': entities that belong to a prefab can't be renamed.",
				*UE::EntityNameHelpers::GetEntityNameWithoutGuid(Entity->GetFName()).ToString(), *EntityToNewName.Value);
			bAllSucceeded = false;
			continue;
		}

		// Preserve the GUID suffix
		FString FullNewName = EntityToNewName.Value;
		const FName CurrentName = Entity->GetFName();
		UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
		if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(CurrentName, &Result))
		{
			FullNewName += CurrentName.ToString().RightChop(Result.SuffixIndex);
		}

		FText ErrorMessage;
		if (!UE::SceneGraphUtil::RenameEntity(Entity, FullNewName, &ErrorMessage))
		{
			UE_LOGF(LogEntityAdvancedRenamer, Warning, "Failed to rename entity '%ls' to '%ls': %ls", *UE::EntityNameHelpers::GetEntityNameWithoutGuid(Entity->GetFName()).ToString(), *EntityToNewName.Value,
				ErrorMessage.IsEmpty() ? TEXT("the name is already in use or isn't a valid object name.") : *ErrorMessage.ToString());
			bAllSucceeded = false;
		}
	}
	return bAllSucceeded;
}

bool FEntityAdvancedRenamerProvider::EndRename()
{
	EntityToNewNameList.Empty();
	return true;
}
