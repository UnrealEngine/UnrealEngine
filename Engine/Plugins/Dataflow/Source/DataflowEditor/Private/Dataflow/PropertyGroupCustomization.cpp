// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/PropertyGroupCustomization.h"
#include "Dataflow/DataflowGraphEditor.h"
#include "Dataflow/DataflowNode.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "DetailWidgetRow.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "PropertyGroupCustomization"

namespace UE::Dataflow::Private
{
	static FText JoinGroupNames(const TArray<FName>& GroupNames)
	{
		return FText::FromString(FString::JoinBy(GroupNames, TEXT(", "), [](const FName& GroupName) { return GroupName.ToString(); }));
	}
}

namespace UE::Dataflow
{
	bool FPropertyGroupCustomization::MakeGroupName(FString& InOutString)
	{
		const FString SourceString = InOutString;
		InOutString = SlugStringForValidName(InOutString, TEXT("_")).Replace(TEXT("\\"), TEXT("_"));
		bool bCharsWereRemoved;
		do { InOutString.TrimCharInline(TEXT('_'), &bCharsWereRemoved); } while (bCharsWereRemoved);
		return InOutString.Equals(SourceString);
	}

	TSharedRef<IPropertyTypeCustomization> FPropertyGroupCustomization::MakeInstance()
	{
		return MakeShareable(new FPropertyGroupCustomization);
	}

	bool FPropertyGroupCustomization::MakeValidListName(FString& InOutString, FText& OutErrorMessage) const
	{
		const bool bIsValidGroupName = MakeGroupName(InOutString);
		if (!bIsValidGroupName)
		{
			OutErrorMessage =
				LOCTEXT("NotAValidGroupName",
					"To be a valid group name, this text string musn't start by an underscore,\n"
					"contain whitespaces, or any of the following character: \"',/.:|&!~@#(){}[]=;^%$`");
		}
		return bIsValidGroupName;
	}

	FText FPropertyGroupCustomization::GetPropertyToolTipText(const TSharedRef<IPropertyHandle>& PropertyHandle) const
	{
		const FText ToolTipText = PropertyHandle->GetToolTipText();
		const TArray<FName> GroupFilter = GetGroupFilter();
		if (GroupFilter.IsEmpty())
		{
			return ToolTipText;
		}
		return FText::Format(LOCTEXT("GroupFilterToolTip", "{0}\n\nSupported groups: {1}"),
			ToolTipText,
			Private::JoinGroupNames(GroupFilter));
	}

	FText FPropertyGroupCustomization::GetListNameError(const FString& ListName) const
	{
		const TArray<FName> GroupFilter = GetGroupFilter();
		if (ListName.IsEmpty() || GroupFilter.IsEmpty() || GroupFilter.Contains(FName(*ListName)))
		{
			return FText::GetEmpty();
		}
		return FText::Format(LOCTEXT("GroupNotInFilter", "Group \"{0}\" is not supported by this property. Supported groups: {1}"),
			FText::FromString(ListName),
			Private::JoinGroupNames(GroupFilter));
	}

	TArray<FName> FPropertyGroupCustomization::GetGroupFilter() const
	{
		TArray<FName> GroupFilter;
		const TSharedPtr<IPropertyHandle>& NamePropertyHandle = GetChildPropertyHandle();
		if (const TSharedPtr<IPropertyHandle> PropertyHandle = NamePropertyHandle ? NamePropertyHandle->GetParentHandle() : nullptr)
		{
			static const FName GroupFilterMetaDataName(TEXT("GroupFilter"));
			if (PropertyHandle->HasMetaData(GroupFilterMetaDataName))
			{
				TArray<FString> GroupNames;
				constexpr bool bCullEmpty = true;
				PropertyHandle->GetMetaData(GroupFilterMetaDataName).ParseIntoArray(GroupNames, TEXT(","), bCullEmpty);
				GroupFilter.Reserve(GroupNames.Num());
				for (const FString& GroupName : GroupNames)
				{
					GroupFilter.Emplace(*GroupName.TrimStartAndEnd());
				}
			}
		}
		return GroupFilter;
	}

	TArray<FName> FPropertyGroupCustomization::GetListNames(const FManagedArrayCollection& Collection) const
	{
		// Find all group names in the parent node's collection
		TArray<FName> TargetGroupNames = GetTargetGroupNames(Collection);
		const TArray<FName> GroupFilter = GetGroupFilter();
		if (!GroupFilter.IsEmpty())
		{
			TargetGroupNames.RemoveAll([&GroupFilter](const FName& GroupName) { return !GroupFilter.Contains(GroupName); });
		}
		if (Collection.IsEmpty())
		{
			// if the collection is empty, no filtering 
			// this may happen if the graph is in manual evaluation and will return empty collection
			return TargetGroupNames;
		}

		// Find all group names in the parent selection node's collection
		TArray<FName> CollectionGroupNames;
		CollectionGroupNames.Reserve(TargetGroupNames.Num());
		for (const FName& GroupName : Collection.GroupNames())
		{
			if (TargetGroupNames.Contains(GroupName))
			{
				CollectionGroupNames.Add(GroupName);
			}
		}
		return CollectionGroupNames;
	}
}  // End namespace UE::Chaos::ClothAsset

#undef LOCTEXT_NAMESPACE
