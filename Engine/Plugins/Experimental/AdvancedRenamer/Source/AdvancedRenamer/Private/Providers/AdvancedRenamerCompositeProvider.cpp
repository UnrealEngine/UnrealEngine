// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Providers/AdvancedRenamerCompositeProvider.h"

#include "Containers/UnrealString.h"
#include "Templates/TypeHash.h"

void FAdvancedRenamerCompositeProvider::AddProvider(const TSharedRef<IAdvancedRenamerProvider>& InProvider)
{
	SubProviders.Add(InProvider);
}

int32 FAdvancedRenamerCompositeProvider::Num() const
{
	int32 Total = 0;
	for (const TSharedRef<IAdvancedRenamerProvider>& SubProvider : SubProviders)
	{
		Total += SubProvider->Num();
	}
	return Total;
}

bool FAdvancedRenamerCompositeProvider::IsValidIndex(int32 InIndex) const
{
	int32 LocalIndex = INDEX_NONE;
	const int32 SubIndex = ResolveIndex(InIndex, LocalIndex);
	return SubProviders.IsValidIndex(SubIndex) && SubProviders[SubIndex]->IsValidIndex(LocalIndex);
}

uint32 FAdvancedRenamerCompositeProvider::GetHash(int32 InIndex) const
{
	int32 LocalIndex = INDEX_NONE;
	const int32 SubIndex = ResolveIndex(InIndex, LocalIndex);
	if (!SubProviders.IsValidIndex(SubIndex))
	{
		return 0;
	}
	// Combine with the sub-provider index so hashes stay unique across providers.
	return HashCombine(GetTypeHash(SubIndex), SubProviders[SubIndex]->GetHash(LocalIndex));
}

FString FAdvancedRenamerCompositeProvider::GetOriginalName(int32 InIndex) const
{
	int32 LocalIndex = INDEX_NONE;
	const int32 SubIndex = ResolveIndex(InIndex, LocalIndex);
	return SubProviders.IsValidIndex(SubIndex) ? SubProviders[SubIndex]->GetOriginalName(LocalIndex) : FString();
}

bool FAdvancedRenamerCompositeProvider::RemoveIndex(int32 InIndex)
{
	int32 LocalIndex = INDEX_NONE;
	const int32 SubIndex = ResolveIndex(InIndex, LocalIndex);
	return SubProviders.IsValidIndex(SubIndex) && SubProviders[SubIndex]->RemoveIndex(LocalIndex);
}

bool FAdvancedRenamerCompositeProvider::CanRename(int32 InIndex) const
{
	int32 LocalIndex = INDEX_NONE;
	const int32 SubIndex = ResolveIndex(InIndex, LocalIndex);
	return SubProviders.IsValidIndex(SubIndex) && SubProviders[SubIndex]->CanRename(LocalIndex);
}

bool FAdvancedRenamerCompositeProvider::PrepareRename(int32 InIndex, const FString& InNewName)
{
	int32 LocalIndex = INDEX_NONE;
	const int32 SubIndex = ResolveIndex(InIndex, LocalIndex);
	return SubProviders.IsValidIndex(SubIndex) && SubProviders[SubIndex]->PrepareRename(LocalIndex, InNewName);
}

bool FAdvancedRenamerCompositeProvider::BeginRename()
{
	bool bResult = true;
	for (const TSharedRef<IAdvancedRenamerProvider>& SubProvider : SubProviders)
	{
		bResult &= SubProvider->BeginRename();
	}
	return bResult;
}

bool FAdvancedRenamerCompositeProvider::ExecuteRename()
{
	bool bResult = true;
	for (const TSharedRef<IAdvancedRenamerProvider>& SubProvider : SubProviders)
	{
		bResult &= SubProvider->ExecuteRename();
	}
	return bResult;
}

bool FAdvancedRenamerCompositeProvider::EndRename()
{
	bool bResult = true;
	for (const TSharedRef<IAdvancedRenamerProvider>& SubProvider : SubProviders)
	{
		bResult &= SubProvider->EndRename();
	}
	return bResult;
}

int32 FAdvancedRenamerCompositeProvider::ResolveIndex(int32 InFlatIndex, int32& OutLocalIndex) const
{
	if (InFlatIndex >= 0)
	{
		int32 Remaining = InFlatIndex;
		for (int32 SubIndex = 0; SubIndex < SubProviders.Num(); ++SubIndex)
		{
			const int32 SubNum = SubProviders[SubIndex]->Num();
			if (Remaining < SubNum)
			{
				OutLocalIndex = Remaining;
				return SubIndex;
			}
			Remaining -= SubNum;
		}
	}
	OutLocalIndex = INDEX_NONE;
	return INDEX_NONE;
}
