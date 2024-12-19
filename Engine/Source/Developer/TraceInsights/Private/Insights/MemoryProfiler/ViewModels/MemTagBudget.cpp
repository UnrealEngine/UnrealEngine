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

bool FMemTagBudget::LoadFromFile(const FString& InFilePath)
{
	Reset();
	FilePath = InFilePath;
	return ReLoadFromFile();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FMemTagBudget::ReLoadFromFile()
{
	static const FString STR_Budget(TEXT("budget"));
	static const FString STR_Platform(TEXT("platform"));
	//static const FString STR_Set(TEXT("set"));
	//static const FString STR_Tracker(TEXT("tracker"));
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

			auto ProcessTagNode = [&](FXmlNode* GroupNode, FMemTagBudgetValueSet& Set)
				{
					FString TagName = GroupNode->GetAttribute(STR_Name);
					if (Set.FindValue(TagName) != nullptr)
					{
						UE_LOG(LogMemoryProfiler, Warning, TEXT("Ignoring budget value for tag \"%s\" (defined multiple times)."), *TagName);
						return;
					}
					FString Value = GroupNode->GetAttribute(STR_TagMemMax);

					PRAGMA_DISABLE_UNSAFE_TYPECAST_WARNINGS
					TValueOrError<FNumericUnit<double>, FText> Result = FNumericUnit<double>::TryParseExpression(*Value, EUnit::Bytes, 0);
					if (Result.IsValid())
					{
						auto MemoryValueInBytes = Result.GetValue().ConvertTo(EUnit::Bytes);
						if (MemoryValueInBytes.IsSet())
						{
							Set.AddValue(TagName, (int64)MemoryValueInBytes->Value);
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
					FMemTagBudgetValueSet& BudgetPlatform = *BudgetMode.GetOrAddPlatform(PlatformName);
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
					ProcessTagNode(BudgetChildNode, BudgetMode.GetDefaultValues());
				}
			}
		}
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler
