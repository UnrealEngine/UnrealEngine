// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// TraceServices
#include "TraceServices/Containers/Allocators.h" // for IStringStore

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagBudgetTagSet
{
public:
	FMemTagBudgetTagSet(const TCHAR* InCachedTagSetName)
	: CachedTagSetName(InCachedTagSetName)
	{
	}
	~FMemTagBudgetTagSet()
	{
		Reset();
	}

	void Reset();

	const TCHAR* GetName() const { return CachedTagSetName; }
	void SetName(const TCHAR* InCachedTagSetName) { CachedTagSetName = InCachedTagSetName; }

	const int64* FindValue(const TCHAR* InCachedTagName) const
	{
		return Values.Find(InCachedTagName);
	}

	void AddValue(const TCHAR* InCachedTagName, int64 Value)
	{
		Values.Add(InCachedTagName, Value);
	}

private:
	const TCHAR* CachedTagSetName = nullptr;
	TMap<const void*, int64> Values;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagBudgetTracker
{
public:
	FMemTagBudgetTracker(const TCHAR* InCachedTrackerName)
	: CachedTrackerName(InCachedTrackerName)
	{
	}
	~FMemTagBudgetTracker()
	{
		Reset();
	}

	void Reset();

	const TCHAR* GetName() const { return CachedTrackerName; }
	void SetName(const TCHAR* InCachedTrackerName) { CachedTrackerName = InCachedTrackerName; }

	void EnumerateTagSets(TFunctionRef<void(const TCHAR* InCachedTagSetName, const FMemTagBudgetTagSet& InTagSet)> Callback) const;
	const FMemTagBudgetTagSet* FindTagSet(const TCHAR* InCachedTagSetName) const;
	FMemTagBudgetTagSet& GetOrAddTagSet(const TCHAR* InCachedTagSetName);

private:
	const TCHAR* CachedTrackerName = nullptr;
	TMap<const void*, FMemTagBudgetTagSet*> TagSets;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagBudgetPlatform
{
public:
	FMemTagBudgetPlatform(const TCHAR* InCachedPlatformName)
		: CachedPlatformName(InCachedPlatformName)
	{
	}

	~FMemTagBudgetPlatform()
	{
		Reset();
	}

	void Reset();

	const TCHAR* GetName() const { return CachedPlatformName; }
	void SetName(const TCHAR* InCachedPlatformName) { CachedPlatformName = InCachedPlatformName; }

	void EnumerateTrackers(TFunctionRef<void(const TCHAR* InCachedTrackerName, const FMemTagBudgetTracker& InTracker)> Callback) const;
	const FMemTagBudgetTracker* FindTracker(const TCHAR* InCachedTrackerName) const;
	FMemTagBudgetTracker& GetOrAddTracker(const TCHAR* InCachedTrackerName);

	const FMemTagBudgetTagSet* FindTagSet(const TCHAR* InCachedTrackerName, const TCHAR* InCachedTagSetName) const;

private:
	const TCHAR* CachedPlatformName = nullptr;
	TMap<const void*, FMemTagBudgetTracker*> Trackers;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagBudgetMode
{
public:
	FMemTagBudgetMode(const TCHAR* InCachedModeName)
		: CachedModeName(InCachedModeName)
		, DefaultPlatform(nullptr)
	{
	}

	~FMemTagBudgetMode()
	{
		Reset();
	}

	void Reset();

	const TCHAR* GetName() const { return CachedModeName; }
	void SetName(const TCHAR* InCachedModeName) { CachedModeName = InCachedModeName; }

	void EnumeratePlatforms(TFunctionRef<void(const TCHAR* InCachedPlatformName, const FMemTagBudgetPlatform& InPlatform)> Callback) const;
	const FMemTagBudgetPlatform& GetDefaultPlatform() const { return DefaultPlatform; }
	void EnumeratePlatformOverrides(TFunctionRef<void(const TCHAR* InCachedPlatformName, const FMemTagBudgetPlatform& InPlatform)> Callback) const;
	const FMemTagBudgetPlatform* FindPlatformOverride(const TCHAR* InCachedPlatformName) const;
	FMemTagBudgetPlatform& GetDefaultPlatform() { return DefaultPlatform; }
	FMemTagBudgetPlatform& GetOrAddPlatformOverride(const TCHAR* InCachedPlatformName);

private:
	const TCHAR* CachedModeName = nullptr;
	FMemTagBudgetPlatform DefaultPlatform;
	TMap<const void*, FMemTagBudgetPlatform*> PlatformOverrides;
};
////////////////////////////////////////////////////////////////////////////////////////////////////

class FMemTagBudget
{
public:
	FMemTagBudget(TraceServices::IStringStore* InStringStore)
		: StringStore(InStringStore)
	{
	}

	~FMemTagBudget()
	{
		Reset();
	}

	void Reset();

	const TCHAR* FindString(const FStringView& InString) const;
	const TCHAR* StoreString(const FStringView& InString);

	void EnumerateModes(TFunctionRef<void(const TCHAR* InCachedModeName, const FMemTagBudgetMode& InMode)> Callback) const;
	const FMemTagBudgetMode* FindMode(const TCHAR* InCachedModeName) const;
	FMemTagBudgetMode& GetOrAddMode(const TCHAR* InCachedModeName);

	const FMemTagBudgetMode* FindMode(const FString& InModeName) const;
	FMemTagBudgetMode& GetOrAddMode(const FString& InModeName);

	const FString& GetName() const { return Name; }
	void SetName(const FString& InName) { Name = InName; }

	const FString& GetFilePath() const { return FilePath; }
	bool LoadFromFile(const FString& InFilePath);
	bool ReLoadFromFile();

private:
	TraceServices::IStringStore* StringStore = nullptr;
	FString Name;
	FString FilePath;
	TMap<const void*, FMemTagBudgetMode*> Modes;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler
