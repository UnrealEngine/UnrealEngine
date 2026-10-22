// Copyright Epic Games, Inc. All Rights Reserved.

#include "CharacterEditingSession.h"

// Core
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"

// CoreUObject
#include "UObject/Package.h"

// CharacterEditTools
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/CharacterEditToolBase.h"
#include "Tools/CharacterEditToolRegistry.h"

// CharacterEditing
#include "CharacterEditToolProvider.h"
#include "CharacterEditingLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterEditingSession)

void UCharacterEditingSession::Start(UObject* InAsset, const TSharedRef<FCharacterEditAssetLock>& InLock, TConstArrayView<UCharacterEditToolProvider*> InProviders)
{
	check(IsValid(InAsset));

	Asset = InAsset;
	AssetPackage = InAsset->GetPackage();
	Lock = InLock;

	for (UCharacterEditToolProvider* Provider : InProviders)
	{
		UCharacterEditToolRegistry* Registry = Provider->CreateTools(InAsset);
		if (!IsValid(Registry))
		{
			continue;
		}

		ToolsByProvider.Add(Provider, Registry);
		for (const FName ToolName : Registry->GetRegisteredToolNames())
		{
			UCharacterEditToolBase* Tool = Registry->Find(ToolName);
			if (!IsValid(Tool))
			{
				continue;
			}

			if (ToolsByName.Contains(ToolName))
			{
				UE_LOGFMT(LogCharacterEditing, Warning, "Provider {Provider} supplied a second tool named {ToolName} for {Asset}; the first is used.",
					("Provider", GetNameSafe(Provider)), ("ToolName", ToolName), ("Asset", GetPathNameSafe(InAsset)));
				continue;
			}

			ToolsByName.Add(ToolName, Tool);
			Tool->SetAssetLock(InLock);
		}
	}

	MarkUsed();
}

void UCharacterEditingSession::End()
{
	for (const TPair<FName, TObjectPtr<UCharacterEditToolBase>>& ToolPair : ToolsByName)
	{
		if (IsValid(ToolPair.Value))
		{
			ToolPair.Value->SetAssetLock(nullptr);
		}
	}

	UObject* LiveAsset = Asset.Get();
	for (const TPair<TObjectPtr<UCharacterEditToolProvider>, TObjectPtr<UCharacterEditToolRegistry>>& ProviderPair : ToolsByProvider)
	{
		if (IsValid(ProviderPair.Key) && IsValid(ProviderPair.Value))
		{
			ProviderPair.Key->ReleaseTools(LiveAsset, ProviderPair.Value);
		}
	}

	ToolsByProvider.Reset();
	ToolsByName.Reset();
	Lock.Reset();
}

UObject* UCharacterEditingSession::GetAsset() const
{
	return Asset.Get();
}

const UPackage* UCharacterEditingSession::GetAssetPackage() const
{
	return AssetPackage.Get();
}

UCharacterEditToolBase* UCharacterEditingSession::FindTool(FName InToolName) const
{
	return ToolsByName.FindRef(InToolName);
}

TArray<FName> UCharacterEditingSession::GetToolNames() const
{
	TArray<FName> SortedNames;
	ToolsByName.GetKeys(SortedNames);
	SortedNames.Sort(FNameLexicalLess());
	return SortedNames;
}

bool UCharacterEditingSession::IsBusy() const
{
	return Lock.IsValid() && Lock->IsHeld();
}

void UCharacterEditingSession::MarkUsed()
{
	LastUseTime = FPlatformTime::Seconds();
}

double UCharacterEditingSession::GetLastUseTime() const
{
	// Tools record their own use on the lock, since scripts often keep a tool rather than asking the subsystem again.
	return Lock.IsValid() ? FMath::Max(LastUseTime, Lock->GetLastUseTime()) : LastUseTime;
}
