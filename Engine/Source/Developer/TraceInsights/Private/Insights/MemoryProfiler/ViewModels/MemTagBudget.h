// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagBudgetValueSet
{
public:
	FMemTagBudgetValueSet() {}

	const int64* FindValue(const FString& Name) const
	{
		return Values.Find(Name);
	}

	void AddValue(const FString& Name, int64 Value)
	{
		Values.Add(Name, Value);
	}

private:
	TMap<FString, int64> Values;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagBudgetMode
{
public:
	FMemTagBudgetMode(const FString& InName)
		: Name(InName)
		, DefaultValues(MakeShared<FMemTagBudgetValueSet>())
		, PlatformOverrides()
	{
	}

	const FString& GetName() const
	{
		return Name;
	}

	const FMemTagBudgetValueSet& GetDefaultValues() const
	{
		return *DefaultValues;
	}

	FMemTagBudgetValueSet& GetDefaultValues()
	{
		return *DefaultValues;
	}

	void GetPlatforms(TArray<FString> &OutPlatforms)
	{
		PlatformOverrides.GetKeys(OutPlatforms);
	}

	void EnumeratePlatforms(TFunctionRef<void(const FString& Platform, const FMemTagBudgetValueSet& Set)> Callback) const
	{
		for (const auto& KV : PlatformOverrides)
		{
			Callback(KV.Key, *KV.Value);
		}
	}

	const FMemTagBudgetValueSet* FindPlatform(const FString& Platform) const
	{
		const TSharedRef<FMemTagBudgetValueSet>* Found = PlatformOverrides.Find(Platform);
		return Found ? &**Found : nullptr;
	}

	TSharedRef<FMemTagBudgetValueSet>& GetOrAddPlatform(const FString& Platform)
	{
		TSharedRef<FMemTagBudgetValueSet>* Found = PlatformOverrides.Find(Platform);
		if (Found)
		{
			return *Found;
		}
		return PlatformOverrides.Add(Platform, MakeShared<FMemTagBudgetValueSet>());
	}

private:
	FString Name;
	TSharedRef<FMemTagBudgetValueSet> DefaultValues;
	TMap<FString, TSharedRef<FMemTagBudgetValueSet>> PlatformOverrides;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagBudget
{
public:
	FMemTagBudget(const FString& InName)
		: Name(InName)
	{
	}

	void Reset()
	{
		Name.Reset();
		Modes.Reset();
	}

	const FString& GetName() const
	{
		return Name;
	}

	const FString& GetFilePath() const
	{
		return FilePath;
	}

	TArray<TSharedRef<FMemTagBudgetMode>>& GetModes() { return Modes; }

	const FMemTagBudgetMode* FindMode(const FString& InModeName) const
	{
		const TSharedRef<FMemTagBudgetMode>* FoundBudgetMode = Modes.FindByPredicate(
			[&InModeName](const TSharedRef<const FMemTagBudgetMode>& BudgetMode)
			{
				return InModeName.Equals(BudgetMode->GetName(), ESearchCase::CaseSensitive);
			});
		return (FoundBudgetMode) ? &**FoundBudgetMode : nullptr;
	}

	FMemTagBudgetMode& GetOrAddMode(const FString& InModeName)
	{
		TSharedRef<FMemTagBudgetMode>* FoundBudgetMode = Modes.FindByPredicate(
			[&InModeName](const TSharedRef<const FMemTagBudgetMode>& BudgetMode)
			{
				return InModeName.Equals(BudgetMode->GetName(), ESearchCase::CaseSensitive);
			});
		if (FoundBudgetMode)
		{
			return **FoundBudgetMode;
		}
		return *Modes.Add_GetRef(MakeShared<FMemTagBudgetMode>(InModeName));
	}

	bool LoadFromFile(const FString& InFilePath);
	bool ReLoadFromFile();

private:
	FString Name;
	FString FilePath;
	TArray<TSharedRef<FMemTagBudgetMode>> Modes;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler
