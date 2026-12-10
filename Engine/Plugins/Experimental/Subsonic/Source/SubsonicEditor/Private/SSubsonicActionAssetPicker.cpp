// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SSubsonicActionAssetPicker.h"

#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "Internationalization/Internationalization.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SubsonicActionAssetPicker"


namespace UE::Subsonic::Editor
{
	namespace ActionAssetPickerPrivate
	{
		// The width of a handle selector, so the header's widgets line up.
		constexpr float MinPickerWidth = 120.0f;
		constexpr float MaxPickerWidth = 240.0f;

		const Core::FSubsonicEventActionDefinition* FindDefinition(const FActionEventViewContext& Context)
		{
			const USubsonicEventCollection* Collection = Context.Collection.Get();
			return Collection ? FindEffectiveAction(*Collection, Context.ActionHandle) : nullptr;
		}

		// Re-resolved on every read: rows outlive the storage they were built over.
		Core::BindingUtils::FResolvedActionProperty ResolveMember(const FActionEventViewContext& Context, FName PropertyPath)
		{
			const Core::FSubsonicEventActionDefinition* Definition = FindDefinition(Context);
			if (!Definition)
			{
				return { };
			}

			const TInstancedStruct<Core::FSubsonicEventActionBase>& Action = Definition->GetAction();
			return Core::BindingUtils::ResolvePropertyByPath(Action.GetMemory(), Action.GetScriptStruct(), PropertyPath);
		}

		// The property of the member's objects: its own, or its elements' for a set.
		const FObjectPropertyBase* GetObjectProperty(const FProperty* Property)
		{
			if (const FSetProperty* SetProperty = CastField<FSetProperty>(Property))
			{
				return CastField<FObjectPropertyBase>(SetProperty->ElementProp);
			}

			return CastField<FObjectPropertyBase>(Property);
		}

		// What the member at ValueAddress holds: its object, if set, or every element of a set, empty ones included.
		TArray<UObject*> GetObjects(const FProperty& Property, const void* ValueAddress)
		{
			TArray<UObject*> Objects;
			if (const FSetProperty* SetProperty = CastField<FSetProperty>(&Property))
			{
				const FObjectPropertyBase* ElementProperty = CastField<FObjectPropertyBase>(SetProperty->ElementProp);
				FScriptSetHelper SetHelper(SetProperty, ValueAddress);
				for (FScriptSetHelper::FIterator It = SetHelper.CreateIterator(); It; ++It)
				{
					Objects.Add(ElementProperty ? ElementProperty->GetObjectPropertyValue(SetHelper.GetElementPtr(It)) : nullptr);
				}
			}
			else if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(&Property))
			{
				if (UObject* Object = ObjectProperty->GetObjectPropertyValue(ValueAddress))
				{
					Objects.Add(Object);
				}
			}

			return Objects;
		}

		// Makes the member at ValueAddress hold Object alone, or nothing when Object is null.
		void SetObject(const FProperty& Property, void* ValueAddress, UObject* Object)
		{
			if (const FSetProperty* SetProperty = CastField<FSetProperty>(&Property))
			{
				FScriptSetHelper SetHelper(SetProperty, ValueAddress);
				SetHelper.EmptyElements();
				if (Object)
				{
					const TObjectPtr<UObject> Element = Object;
					SetHelper.AddElement(&Element);
				}
			}
			else if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(&Property))
			{
				ObjectProperty->SetObjectPropertyValue(ValueAddress, Object);
			}
		}

		FName GetBoundParameter(const FActionEventViewContext& Context, FName PropertyPath)
		{
			const Core::FSubsonicEventActionBase* Action = Context.FindAction<Core::FSubsonicEventActionBase>();
			return Action ? Action->GetBoundParameterForProperty(PropertyPath) : NAME_None;
		}
	} // namespace ActionAssetPickerPrivate

	void SSubsonicActionAssetPicker::Construct(const FArguments& InArgs)
	{
		using namespace ActionAssetPickerPrivate;

		Context = InArgs._Context;
		PropertyPath = InArgs._PropertyPath;

		const FObjectPropertyBase* ObjectProperty = GetObjectProperty(ResolveMember(Context, PropertyPath).Property);
		const UClass* AllowedClass = ObjectProperty ? ObjectProperty->PropertyClass.Get() : UObject::StaticClass();

		ChildSlot
		[
			SNew(SBox)
			.MinDesiredWidth(MinPickerWidth)
			.MaxDesiredWidth(MaxPickerWidth)
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex(this, &SSubsonicActionAssetPicker::GetModeIndex)
				+ SWidgetSwitcher::Slot()
				[
					SNew(SObjectPropertyEntryBox)
					.AllowedClass(AllowedClass)
					.ObjectPath(this, &SSubsonicActionAssetPicker::GetObjectPath)
					.OnObjectChanged(this, &SSubsonicActionAssetPicker::HandleObjectChanged)
					.DisplayBrowse(false)
					.DisplayThumbnail(false)
					.DisplayUseSelected(false)
				]
				+ SWidgetSwitcher::Slot()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 10))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text(this, &SSubsonicActionAssetPicker::GetListText)
					.ToolTipText(LOCTEXT("ListToolTip", "Holds several assets. Edit them in the Inspector."))
				]
				+ SWidgetSwitcher::Slot()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Font(FCoreStyle::GetDefaultFontStyle("Italic", 10))
					.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text(this, &SSubsonicActionAssetPicker::GetBoundText)
					.ToolTipText(this, &SSubsonicActionAssetPicker::GetBoundToolTipText)
				]
			]
		];
	}

	SSubsonicActionAssetPicker::EMode SSubsonicActionAssetPicker::GetMode() const
	{
		using namespace ActionAssetPickerPrivate;

		if (!GetBoundParameter(Context, PropertyPath).IsNone())
		{
			return EMode::Bound;
		}

		const Core::BindingUtils::FResolvedActionProperty Member = ResolveMember(Context, PropertyPath);
		const bool bHoldsSeveral = CastField<FSetProperty>(Member.Property) && GetObjects(*Member.Property, Member.ValueAddress).Num() > 1;
		return bHoldsSeveral ? EMode::List : EMode::Picker;
	}

	int32 SSubsonicActionAssetPicker::GetModeIndex() const
	{
		return static_cast<int32>(GetMode());
	}

	FString SSubsonicActionAssetPicker::GetObjectPath() const
	{
		using namespace ActionAssetPickerPrivate;

		const Core::BindingUtils::FResolvedActionProperty Member = ResolveMember(Context, PropertyPath);
		const TArray<UObject*> Objects = Member.Property ? GetObjects(*Member.Property, Member.ValueAddress) : TArray<UObject*>();
		return Objects.Num() == 1 && Objects[0] ? Objects[0]->GetPathName() : FString();
	}

	FText SSubsonicActionAssetPicker::GetListText() const
	{
		using namespace ActionAssetPickerPrivate;

		const Core::BindingUtils::FResolvedActionProperty Member = ResolveMember(Context, PropertyPath);
		const TArray<UObject*> Objects = Member.Property ? GetObjects(*Member.Property, Member.ValueAddress) : TArray<UObject*>();
		return FText::FromString(FString::JoinBy(Objects, TEXT(", "), [](const UObject* Object)
		{
			return Object ? Object->GetName() : FString(TEXT("None"));
		}));
	}

	FText SSubsonicActionAssetPicker::GetBoundText() const
	{
		return FText::Format(LOCTEXT("BoundText", "parameter {0}"), FText::FromName(ActionAssetPickerPrivate::GetBoundParameter(Context, PropertyPath)));
	}

	FText SSubsonicActionAssetPicker::GetBoundToolTipText() const
	{
		return FText::Format(
			LOCTEXT("BoundToolTip", "The parameter {0} drives this. Unbind it in the Inspector to pick an asset here."),
			FText::FromName(ActionAssetPickerPrivate::GetBoundParameter(Context, PropertyPath)));
	}

	void SSubsonicActionAssetPicker::HandleObjectChanged(const FAssetData& AssetData)
	{
		using namespace ActionAssetPickerPrivate;

		// An asset that fails to load is ignored rather than clearing the member.
		UObject* Object = AssetData.IsValid() ? AssetData.GetAsset() : nullptr;
		if (AssetData.IsValid() && !Object)
		{
			return;
		}

		const Core::FSubsonicEventActionDefinition* Definition = FindDefinition(Context);
		const UScriptStruct* ActionStruct = Definition ? Definition->GetAction().GetScriptStruct() : nullptr;
		const Core::BindingUtils::FResolvedActionProperty Member = ResolveMember(Context, PropertyPath);
		if (!ActionStruct || !Member.Property)
		{
			return;
		}

		const TArray<UObject*> HeldObjects = GetObjects(*Member.Property, Member.ValueAddress);
		const bool bIsHeld = Object ? HeldObjects.Num() == 1 && HeldObjects[0] == Object : HeldObjects.IsEmpty();
		if (bIsHeld)
		{
			return;
		}

		FScopedActionEdit Edit(Context, FText::Format(LOCTEXT("SetAssetTransaction", "Set {0}"), Member.Property->GetDisplayNameText()), EActionEventViewMutation::Value);
		if (Core::FSubsonicEventActionBase* Action = Edit.GetMutableAction<Core::FSubsonicEventActionBase>())
		{
			const Core::BindingUtils::FResolvedActionProperty MutableMember = Core::BindingUtils::ResolvePropertyByPath(Action, ActionStruct, PropertyPath);
			if (MutableMember.Property)
			{
				SetObject(*MutableMember.Property, const_cast<void*>(MutableMember.ValueAddress), Object);
			}
		}
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
