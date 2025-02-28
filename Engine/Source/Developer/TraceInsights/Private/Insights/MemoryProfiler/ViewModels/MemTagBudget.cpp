// Copyright Epic Games, Inc. All Rights Reserved.

#include "MemTagBudget.h"

#include "Math/UnitConversion.h"
#include "Misc/Optional.h"
#include "XmlParser.h"

// TraceInsights
#include "Insights/MemoryProfiler/MemoryProfilerManager.h"

namespace UE::Insights::MemoryProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FMemTagBudgetTagSet
////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudgetTagSet::Reset()
{
	Values.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FMemTagBudgetTracker
////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudgetTracker::Reset()
{
	for (auto& KV : TagSets)
	{
		delete KV.Value;
	}
	TagSets.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudgetTracker::EnumerateTagSets(TFunctionRef<void(const TCHAR* InCachedTagSetName, const FMemTagBudgetTagSet& InTagSet)> Callback) const
{
	for (const auto& KV : TagSets)
	{
		Callback((const TCHAR*)KV.Key, *KV.Value);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FMemTagBudgetTagSet* FMemTagBudgetTracker::FindTagSet(const TCHAR* InCachedTagSetName) const
{
	FMemTagBudgetTagSet*const* Found = TagSets.Find(InCachedTagSetName);
	return Found ? *Found : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemTagBudgetTagSet& FMemTagBudgetTracker::GetOrAddTagSet(const TCHAR* InCachedTagSetName)
{
	FMemTagBudgetTagSet** Found = TagSets.Find(InCachedTagSetName);
	if (Found)
	{
		return **Found;
	}
	FMemTagBudgetTagSet* TagSet = new FMemTagBudgetTagSet(InCachedTagSetName);
	TagSets.Add(InCachedTagSetName, TagSet);
	return *TagSet;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FMemTagBudgetPlatform
////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudgetPlatform::Reset()
{
	for (auto& KV : Trackers)
	{
		delete KV.Value;
	}
	Trackers.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudgetPlatform::EnumerateTrackers(TFunctionRef<void(const TCHAR* InCachedTrackerName, const FMemTagBudgetTracker& InTracker)> Callback) const
{
	for (const auto& KV : Trackers)
	{
		Callback((const TCHAR*)KV.Key, *KV.Value);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FMemTagBudgetTracker* FMemTagBudgetPlatform::FindTracker(const TCHAR* InCachedTrackerName) const
{
	FMemTagBudgetTracker*const* Found = Trackers.Find(InCachedTrackerName);
	return Found ? *Found : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemTagBudgetTracker& FMemTagBudgetPlatform::GetOrAddTracker(const TCHAR* InCachedTrackerName)
{
	FMemTagBudgetTracker** Found = Trackers.Find(InCachedTrackerName);
	if (Found)
	{
		return **Found;
	}
	FMemTagBudgetTracker* Tracker = new FMemTagBudgetTracker(InCachedTrackerName);
	Trackers.Add(InCachedTrackerName, Tracker);
	return *Tracker;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FMemTagBudgetTagSet* FMemTagBudgetPlatform::FindTagSet(const TCHAR* InCachedTrackerName, const TCHAR* InCachedTagSetName) const
{
	const FMemTagBudgetTracker* Tracker = FindTracker(InCachedTrackerName);
	return Tracker ? Tracker->FindTagSet(InCachedTagSetName) : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FMemTagBudgetMode
////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudgetMode::Reset()
{
	DefaultPlatform.Reset();
	for (auto& KV : PlatformOverrides)
	{
		delete KV.Value;
	}
	PlatformOverrides.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudgetMode::EnumeratePlatforms(TFunctionRef<void(const TCHAR* InCachedPlatformName, const FMemTagBudgetPlatform& InPlatform)> Callback) const
{
	Callback(DefaultPlatform.GetName(), DefaultPlatform);

	for (const auto& KV : PlatformOverrides)
	{
		Callback((const TCHAR*)KV.Key, *KV.Value);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudgetMode::EnumeratePlatformOverrides(TFunctionRef<void(const TCHAR* InCachedPlatformName, const FMemTagBudgetPlatform& InPlatform)> Callback) const
{
	for (const auto& KV : PlatformOverrides)
	{
		Callback((const TCHAR*)KV.Key, *KV.Value);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FMemTagBudgetPlatform* FMemTagBudgetMode::FindPlatformOverride(const TCHAR* InCachedPlatformName) const
{
	FMemTagBudgetPlatform*const* Found = PlatformOverrides.Find(InCachedPlatformName);
	return Found ? *Found : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemTagBudgetPlatform& FMemTagBudgetMode::GetOrAddPlatformOverride(const TCHAR* InCachedPlatformName)
{
	FMemTagBudgetPlatform** Found = PlatformOverrides.Find(InCachedPlatformName);
	if (Found)
	{
		return **Found;
	}
	FMemTagBudgetPlatform* Platform = new FMemTagBudgetPlatform(InCachedPlatformName);
	PlatformOverrides.Add(InCachedPlatformName, Platform);
	return *Platform;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FMemTagBudget
////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudget::Reset()
{
	for (const auto& KV : Modes)
	{
		delete KV.Value;
	}
	Modes.Reset();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const TCHAR* FMemTagBudget::FindString(const FStringView& InString) const
{
	return StringStore ? StringStore->Find(InString) : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const TCHAR* FMemTagBudget::StoreString(const FStringView& InString)
{
	return StringStore ? StringStore->Store(InString) : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FMemTagBudget::EnumerateModes(TFunctionRef<void(const TCHAR* InCachedModeName, const FMemTagBudgetMode& InMode)> Callback) const
{
	for (const auto& KV : Modes)
	{
		Callback((const TCHAR*)KV.Key, *KV.Value);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FMemTagBudgetMode* FMemTagBudget::FindMode(const TCHAR* InCachedModeName) const
{
	FMemTagBudgetMode*const* Found = Modes.Find(InCachedModeName);
	return Found ? *Found : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemTagBudgetMode& FMemTagBudget::GetOrAddMode(const TCHAR* InCachedModeName)
{
	FMemTagBudgetMode** Found = Modes.Find(InCachedModeName);
	if (Found)
	{
		return **Found;
	}
	FMemTagBudgetMode* Mode = new FMemTagBudgetMode(InCachedModeName);
	Modes.Add(InCachedModeName, Mode);
	return *Mode;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FMemTagBudgetMode* FMemTagBudget::FindMode(const FString& InModeName) const
{
	return FindMode(FindString(InModeName));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FMemTagBudgetMode& FMemTagBudget::GetOrAddMode(const FString& InModeName)
{
	return GetOrAddMode(StoreString(InModeName));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FMemTagBudget::LoadFromFile(const FString& InFilePath)
{
	Reset();
	FilePath = InFilePath;
	return ReLoadFromFile();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FMemTagBudget::ReLoadFromFile()
{
	const TCHAR* DefaultCachedPlatformName = StoreString(FString(TEXT("Default")));

	const TCHAR* DefaultCachedTrackerName = StoreString(FString(TEXT("Default")));
	const TCHAR* PlatformCachedTrackerName = StoreString(FString(TEXT("Platform")));

	const TCHAR* SystemCachedTagSetName = StoreString(FString(TEXT("Systems")));
	const TCHAR* AssetCachedTagSetName = StoreString(FString(TEXT("Assets")));
	const TCHAR* AssetClassCachedTagSetName = StoreString(FString(TEXT("AssetClasses")));

	static const FString STR_Budget(TEXT("budget"));
	static const FString STR_Platform(TEXT("platform"));
	static const FString STR_Set(TEXT("set"));
	static const FString STR_Tracker(TEXT("tracker"));
	static const FString STR_Name(TEXT("name"));
	//static const FString STR_NameRegEx(TEXT("name_regex"));
	static const FString STR_Tag(TEXT("tag"));
	//static const FString STR_Tag(TEXT("group"));
	static const FString STR_TagMemMax(TEXT("mem-max"));

	FXmlFile XmlFile;
	if (!XmlFile.LoadFile(FilePath, EConstructMethod::ConstructFromFile))
	{
		UE_LOG(LogMemoryProfiler, Warning, TEXT("Could not load memory budget file: \"%s\""), *FilePath);
		return false;
	}

	FXmlNode* RootNode = XmlFile.GetRootNode();
	if (RootNode == nullptr)
	{
		UE_LOG(LogMemoryProfiler, Warning, TEXT("Could not parse memory budget file as an XML file, make sure it has only one root node"));
		return false;
	}

	const TArray<FXmlNode*>& BudgetNodes = RootNode->GetChildrenNodes();
	for (FXmlNode* BudgetNode : BudgetNodes)
	{
		if (BudgetNode->GetTag() == STR_Budget)
		{
			FString ModeName = BudgetNode->GetAttribute(STR_Name);
			FMemTagBudgetMode& BudgetMode = GetOrAddMode(ModeName);
			BudgetMode.GetDefaultPlatform().SetName(DefaultCachedPlatformName);

			auto ProcessTagNode = [&](FXmlNode* TagNode, FMemTagBudgetPlatform& BudgetPlatform)
				{
					FString TagName = TagNode->GetAttribute(STR_Name);
					const TCHAR* CachedTagName = StoreString(TagName);
					if (CachedTagName == nullptr)
					{
						UE_LOG(LogMemoryProfiler, Warning, TEXT("Ignoring budget value for tag \"%s\" (invalid name)."), *TagName);
						return;
					}

					//////////////////////////////////////////////////

					const TCHAR* CachedTrackerName = DefaultCachedTrackerName;
					FString TrackerName = TagNode->GetAttribute(STR_Tracker);
					if (!TrackerName.IsEmpty())
					{
						if (!FCString::Stricmp(*TrackerName, TEXT("Platform")))
						{
							CachedTrackerName = PlatformCachedTrackerName;
						}
						else if (!FCString::Stricmp(*TrackerName, TEXT("Default")))
						{
							CachedTrackerName = DefaultCachedTrackerName;
						}
						else
						{
							UE_LOG(LogMemoryProfiler, Warning, TEXT("Ignoring unknown tracker \"%s\"."), *TrackerName);
						}
						CachedTrackerName = StoreString(TrackerName);
					}
					FMemTagBudgetTracker& BudgetTracker = BudgetPlatform.GetOrAddTracker(CachedTrackerName);

					//////////////////////////////////////////////////

					const TCHAR* CachedTagSetName = SystemCachedTagSetName;
					FString TagSetName = TagNode->GetAttribute(STR_Set);
					if (!TagSetName.IsEmpty())
					{
						if (!FCString::Stricmp(*TagSetName, TEXT("Asset")) ||
							!FCString::Stricmp(*TagSetName, TEXT("Assets")))
						{
							CachedTagSetName = AssetCachedTagSetName;
						}
						else
						if (!FCString::Stricmp(*TagSetName, TEXT("AssetClass")) ||
							!FCString::Stricmp(*TagSetName, TEXT("AssetClasses")))
						{
							CachedTagSetName = AssetClassCachedTagSetName;
						}
						else
						if (!FCString::Stricmp(*TagSetName, TEXT("System")) ||
							!FCString::Stricmp(*TagSetName, TEXT("Systems")))
						{
							CachedTagSetName = SystemCachedTagSetName;
						}
						else
						{
							UE_LOG(LogMemoryProfiler, Warning, TEXT("Ignoring unknown tag set \"%s\"."), *TagSetName);
						}
					}
					FMemTagBudgetTagSet& BudgetTagSet = BudgetTracker.GetOrAddTagSet(CachedTagSetName);

					//////////////////////////////////////////////////

					if (BudgetTagSet.FindValue(CachedTagName) != nullptr)
					{
						UE_LOG(LogMemoryProfiler, Warning, TEXT("Ignoring budget value for tag \"%s\" (defined multiple times)."), *TagName);
						return;
					}

					FString Value = TagNode->GetAttribute(STR_TagMemMax);

					PRAGMA_DISABLE_UNSAFE_TYPECAST_WARNINGS
					TValueOrError<FNumericUnit<double>, FText> Result = FNumericUnit<double>::TryParseExpression(*Value, EUnit::Bytes, 0);
					if (Result.IsValid())
					{
						auto MemoryValueInBytes = Result.GetValue().ConvertTo(EUnit::Bytes);
						if (MemoryValueInBytes.IsSet())
						{
							BudgetTagSet.AddValue(CachedTagName, (int64)MemoryValueInBytes->Value);
						}
					}
					else
					{
						UE_LOG(LogMemoryProfiler, Warning, TEXT("%s"), *(Result.GetError().ToString()));
					}
					PRAGMA_RESTORE_UNSAFE_TYPECAST_WARNINGS
				};

			const TArray<FXmlNode*>& BudgetChildNodes = BudgetNode->GetChildrenNodes();
			for (FXmlNode* BudgetChildNode : BudgetChildNodes)
			{
				if (BudgetChildNode->GetTag() == STR_Platform)
				{
					FString PlatformName = BudgetChildNode->GetAttribute(STR_Name);
					const TCHAR* CachedPlatformName = StoreString(PlatformName);

					FMemTagBudgetPlatform& BudgetPlatform = BudgetMode.GetOrAddPlatformOverride(CachedPlatformName);
					const TArray<FXmlNode*>& PlatformChildNodes = BudgetChildNode->GetChildrenNodes();
					for (FXmlNode* PlatformChildNode : PlatformChildNodes)
					{
						if (PlatformChildNode->GetTag() == STR_Tag)
						{
							ProcessTagNode(PlatformChildNode, BudgetPlatform);
						}
					}
				}
				else if (BudgetChildNode->GetTag() == STR_Tag)
				{
					ProcessTagNode(BudgetChildNode, BudgetMode.GetDefaultPlatform());
				}
			}
		}
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler
