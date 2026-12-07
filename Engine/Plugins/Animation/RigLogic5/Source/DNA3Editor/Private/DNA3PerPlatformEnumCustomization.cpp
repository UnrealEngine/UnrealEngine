// Copyright Epic Games, Inc. All Rights Reserved.

#include "DNA3PerPlatformEnumCustomization.h"

#include "DNA3Asset.h"
#include "RL5Configuration.h"
#include "RL5Settings.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "PerPlatformPropertyCustomization.h"
#include "PropertyHandle.h"
#include "SEnumCombo.h"
#include "ScopedTransaction.h"
#include "UObject/Class.h"
#include "UObject/PerPlatformProperties.h"
#include "Widgets/SNullWidget.h"

#define LOCTEXT_NAMESPACE "DNA3PerPlatformEnumCustomization"

namespace UE::DNA3Editor::Private
{
	// The index among the map's children of PlatformGroupName's entry; INDEX_NONE where it has none.
	int32 FindPlatformEntry(const IPropertyHandle& MapHandle, FName PlatformGroupName)
	{
		uint32 NumChildren = 0;
		MapHandle.GetNumChildren(NumChildren);
		for (uint32 Child = 0; Child < NumChildren; ++Child)
		{
			const TSharedPtr<IPropertyHandle> Entry = MapHandle.GetChildHandle(Child);
			const TSharedPtr<IPropertyHandle> Key = Entry.IsValid() ? Entry->GetKeyHandle() : nullptr;
			FName KeyName;
			if (Key.IsValid() && Key->GetValue(KeyName) == FPropertyAccess::Success && KeyName == PlatformGroupName)
			{
				return static_cast<int32>(Child);
			}
		}
		return INDEX_NONE;
	}

	// The platforms any of the edited objects holds a value for.
	TArray<FName> PlatformOverrideNames(TSharedRef<IPropertyHandle> StructHandle)
	{
		TArray<FName> Names;
		const TSharedPtr<IPropertyHandle> MapHandle = StructHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPerPlatformInt, PerPlatform));
		TArray<const void*> RawData;
		if (MapHandle.IsValid())
		{
			MapHandle->AccessRawData(RawData);
		}
		for (const void* Data : RawData)
		{
			if (Data != nullptr)
			{
				for (const TPair<FName, int32>& Entry : *static_cast<const TMap<FName, int32>*>(Data))
				{
					Names.AddUnique(Entry.Key);
				}
			}
		}
		return Names;
	}

	// The enum's dropdown over the integer the property holds for Platform, nothing where it holds none.
	TSharedRef<SWidget> MakeEnumWidget(const UEnum* Enum, TSharedRef<IPropertyHandle> StructHandle, FName Platform)
	{
		const TSharedPtr<IPropertyHandle> Value = FindPerPlatformValue(StructHandle, Platform);
		if (!Value.IsValid())
		{
			return SNullWidget::NullWidget;
		}
		return SNew(SEnumComboBox, Enum)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.CurrentValue_Lambda([Value]()
			{
				int32 Held = 0;
				Value->GetValue(Held);
				return Held;
			})
			.OnEnumSelectionChanged_Lambda([Value](int32 Chosen, ESelectInfo::Type)
			{
				Value->SetValue(Chosen);
			});
	}

	class FDNA3PerPlatformEnumCustomization : public IPropertyTypeCustomization
	{
	public:
		explicit FDNA3PerPlatformEnumCustomization(const UEnum* InEnum)
			: Enum(InEnum)
		{
		}

		// The rows of the per-platform builder name the property; the header adds nothing.
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils) override
		{
		}

		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils) override
		{
			FPerPlatformPropertyCustomNodeBuilderArgs Args;
			Args.FilterText = PropertyHandle->GetPropertyDisplayName();
			Args.OnGenerateNameWidget = FOnGetContent::CreateLambda([PropertyHandle]() { return PropertyHandle->CreatePropertyNameWidget(); });
			Args.PlatformOverrideNames = TAttribute<TArray<FName>>::Create(TAttribute<TArray<FName>>::FGetter::CreateLambda([PropertyHandle]() { return PlatformOverrideNames(PropertyHandle); }));
			Args.OnAddPlatformOverride = FOnPlatformOverrideAction::CreateLambda([PropertyHandle](FName Platform) { return AddPlatformOverride(PropertyHandle, Platform); });
			Args.OnRemovePlatformOverride = FOnPlatformOverrideAction::CreateLambda([PropertyHandle](FName Platform) { return RemovePlatformOverride(PropertyHandle, Platform); });
			Args.OnGenerateWidgetForPlatformRow = FOnGenerateWidget::CreateLambda([Enum = Enum, PropertyHandle](FName Platform) { return MakeEnumWidget(Enum, PropertyHandle, Platform); });
			Args.IsEnabled = TAttribute<bool>::CreateLambda([PropertyHandle]() { return PropertyHandle->IsEditable(); });
			ChildBuilder.AddCustomBuilder(MakeShared<FPerPlatformPropertyCustomNodeBuilder>(MoveTemp(Args)));
		}

	private:
		const UEnum* Enum;
	};
}

TArray<FDNA3PerPlatformEnum> UE::DNA3Editor::PerPlatformEnums()
{
	return {
		{FPerPlatformDNA3CookedContent::StaticStruct(), StaticEnum<EDNA3CookedContent>()},
		{FPerPlatformRL5FloatingPointType::StaticStruct(), StaticEnum<ERL5CookedFloatingPointType>()},
		{FPerPlatformRL5FloatingPointModel::StaticStruct(), StaticEnum<ERL5FloatingPointModel>()},
		{FPerPlatformRL5InstructionSet::StaticStruct(), StaticEnum<ERL5InstructionSet>()},
		{FPerPlatformRL5JointsLayout::StaticStruct(), StaticEnum<ERL5CookedJointsLayout>()},
	};
}

TSharedRef<IPropertyTypeCustomization> UE::DNA3Editor::MakePerPlatformEnumCustomization(const UEnum* Enum)
{
	return MakeShared<Private::FDNA3PerPlatformEnumCustomization>(Enum);
}

TSharedPtr<IPropertyHandle> UE::DNA3Editor::FindPerPlatformValue(const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName)
{
	if (PlatformGroupName == NAME_None)
	{
		return StructHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPerPlatformInt, Default));
	}
	const TSharedPtr<IPropertyHandle> MapHandle = StructHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPerPlatformInt, PerPlatform));
	const int32 Entry = MapHandle.IsValid() ? Private::FindPlatformEntry(*MapHandle, PlatformGroupName) : INDEX_NONE;
	return Entry != INDEX_NONE ? MapHandle->GetChildHandle(static_cast<uint32>(Entry)) : nullptr;
}

bool UE::DNA3Editor::AddPlatformOverride(const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName)
{
	const FScopedTransaction Transaction(LOCTEXT("AddPlatformOverride", "Add Platform Override"));
	const TSharedPtr<IPropertyHandle> MapHandle = StructHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPerPlatformInt, PerPlatform));
	const TSharedPtr<IPropertyHandle> DefaultHandle = StructHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPerPlatformInt, Default));
	const TSharedPtr<IPropertyHandleMap> Map = MapHandle.IsValid() ? MapHandle->AsMap() : nullptr;
	if (!Map.IsValid() || !DefaultHandle.IsValid() || Map->AddItem() != FPropertyAccess::Success)
	{
		return false;
	}
	// The added entry is the one whose key is still NAME_None.
	const int32 Added = Private::FindPlatformEntry(*MapHandle, NAME_None);
	const TSharedPtr<IPropertyHandle> Entry = Added != INDEX_NONE ? MapHandle->GetChildHandle(static_cast<uint32>(Added)) : nullptr;
	int32 Default = 0;
	return Entry.IsValid() && Entry->GetKeyHandle().IsValid() && Entry->GetKeyHandle()->SetValue(PlatformGroupName) == FPropertyAccess::Success
		&& DefaultHandle->GetValue(Default) == FPropertyAccess::Success && Entry->SetValue(Default) == FPropertyAccess::Success;
}

bool UE::DNA3Editor::RemovePlatformOverride(const TSharedRef<IPropertyHandle>& StructHandle, FName PlatformGroupName)
{
	const FScopedTransaction Transaction(LOCTEXT("RemovePlatformOverride", "Remove Platform Override"));
	const TSharedPtr<IPropertyHandle> MapHandle = StructHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPerPlatformInt, PerPlatform));
	const TSharedPtr<IPropertyHandleMap> Map = MapHandle.IsValid() ? MapHandle->AsMap() : nullptr;
	const int32 Entry = Map.IsValid() ? Private::FindPlatformEntry(*MapHandle, PlatformGroupName) : INDEX_NONE;
	return Entry != INDEX_NONE && Map->DeleteItem(Entry) == FPropertyAccess::Success;
}

#undef LOCTEXT_NAMESPACE
