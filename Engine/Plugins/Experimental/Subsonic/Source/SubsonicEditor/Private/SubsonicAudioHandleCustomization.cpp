// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicAudioHandleCustomization.h"

#include "DetailWidgetRow.h"
#include "IPropertyUtilities.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SSubsonicAudioHandleSelector.h"
#include "SubsonicAudioHandleTypes.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicEventCollectionViews.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define LOCTEXT_NAMESPACE "SubsonicAudioHandleCustomization"


namespace UE::Subsonic::Editor
{
	namespace AudioHandleCustomizationPrivate
	{
		constexpr float MinValueWidth = 150.0f;

		// The view the Event Tree's Inspector shows, or null for a row shown anywhere else.
		USubsonicEventTreeDetailsView* FindEventTreeView(IPropertyTypeCustomizationUtils& Utils)
		{
			const TSharedPtr<IPropertyUtilities> PropertyUtilities = Utils.GetPropertyUtilities();
			if (!PropertyUtilities.IsValid())
			{
				return nullptr;
			}

			for (const TWeakObjectPtr<UObject>& Object : PropertyUtilities->GetSelectedObjects())
			{
				if (USubsonicEventTreeDetailsView* View = Cast<USubsonicEventTreeDetailsView>(Object.Get()))
				{
					return View;
				}
			}

			return nullptr;
		}

		// The action the Inspector shows, local or inherited. Looked up again on every read, as rows outlive the storage
		// they were built over.
		const Core::FSubsonicEventActionBase* FindAction(const USubsonicEventCollection* Collection, FName EventName, int32 ActionIndex)
		{
			const Core::FSubsonicEvent* Event = Collection ? Collection->GetDefinition().FindEffectiveEvent(EventName) : nullptr;
			const TArray<Core::FSubsonicEventActionDefinition>* Actions = Event ? &Event->GetActionCollection() : nullptr;
			return Actions && Actions->IsValidIndex(ActionIndex) ? (*Actions)[ActionIndex].GetAction().GetPtr() : nullptr;
		}

		// The path of the handle slot PropertyHandle shows, matched against the slots of ActionStruct from the member up
		// through the structs holding it. The longest match wins, so Settings.Handle is not taken for a top-level Handle.
		// NAME_None when it is none of them.
		FName FindSlotPath(const IPropertyHandle& PropertyHandle, const UScriptStruct& ActionStruct)
		{
			const FProperty* Property = PropertyHandle.GetProperty();
			if (!Property)
			{
				return NAME_None;
			}

			const TArray<AudioHandleTypes::FAudioHandleSlot> Slots = AudioHandleTypes::FindAudioHandleSlots(ActionStruct);
			FName FoundPath;
			FString Path = Property->GetName();
			TSharedPtr<IPropertyHandle> ParentHandle = PropertyHandle.GetParentHandle();
			while (true)
			{
				const AudioHandleTypes::FAudioHandleSlot* Slot = Slots.FindByPredicate([&Path](const AudioHandleTypes::FAudioHandleSlot& Candidate)
				{
					return Candidate.MemberPath.ToString() == Path;
				});
				if (Slot)
				{
					FoundPath = Slot->MemberPath;
				}

				const FProperty* ParentProperty = ParentHandle.IsValid() ? ParentHandle->GetProperty() : nullptr;
				if (!ParentProperty)
				{
					return FoundPath;
				}

				Path = ParentProperty->GetName() + TEXT(".") + Path;
				ParentHandle = ParentHandle->GetParentHandle();
			}
		}
	} // namespace AudioHandleCustomizationPrivate

	TSharedRef<IPropertyTypeCustomization> FSubsonicAudioHandleCustomization::MakeInstance()
	{
		return MakeShared<FSubsonicAudioHandleCustomization>();
	}

	void FSubsonicAudioHandleCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> PropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace AudioHandleCustomizationPrivate;

		const FStructProperty* StructProperty = CastField<FStructProperty>(PropertyHandle->GetProperty());
		const UScriptStruct* HandleType = StructProperty ? StructProperty->Struct.Get() : nullptr;

		// The row reads as the handle's type, such as "Generator Source", rather than as the member, unless the member names
		// itself, as a play's handle reads "Name" beside the sound its card picks.
		static const FName DisplayNameKey(TEXT("DisplayName"));
		const FText Label = HandleType && !PropertyHandle->HasMetaData(DisplayNameKey) ? AudioHandleTypes::GetDisplayName(HandleType) : PropertyHandle->GetPropertyDisplayName();
		HeaderRow.FilterString(Label);
		HeaderRow.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget(Label)
		];
		USubsonicEventTreeDetailsView* View = FindEventTreeView(Utils);
		USubsonicEventCollection* Collection = View ? View->GetCollection() : nullptr;
		const FName EventName = View ? View->Event : NAME_None;
		const int32 ActionIndex = View ? View->ActionIndex : INDEX_NONE;

		const Core::FSubsonicEventActionDefinition* ActionDefinition = nullptr;
		if (const Core::FSubsonicEvent* Event = Collection ? Collection->GetDefinition().FindEffectiveEvent(EventName) : nullptr)
		{
			ActionDefinition = Event->GetActionCollection().IsValidIndex(ActionIndex) ? &Event->GetActionCollection()[ActionIndex] : nullptr;
		}

		const UScriptStruct* ActionStruct = ActionDefinition ? ActionDefinition->GetAction().GetScriptStruct() : nullptr;
		const FName MemberPath = ActionStruct ? FindSlotPath(*PropertyHandle, *ActionStruct) : NAME_None;
		if (!Collection || !HandleType || MemberPath.IsNone())
		{
			return;
		}

		const TWeakObjectPtr<USubsonicEventCollection> WeakCollection(Collection);
		const bool bIsLocalEvent = Collection->GetDefinition().GetEvents().Contains(EventName);

		// A rename reaches only the collection's own events, so an inherited action would keep the name it renamed.
		SSubsonicAudioHandleSelector::FOnNameRenamed OnNameRenamed;
		if (bIsLocalEvent)
		{
			OnNameRenamed = SSubsonicAudioHandleSelector::FOnNameRenamed::CreateLambda([WeakCollection, HandleType](FName OldName, FName NewName)
			{
				if (USubsonicEventCollection* RenamedCollection = WeakCollection.Get())
				{
					AudioHandleTypes::RenameHandle(*RenamedCollection, *HandleType, OldName, NewName);
				}
			});
		}

		HeaderRow.ValueContent()
		.MinDesiredWidth(MinValueWidth)
		[
			SNew(SSubsonicAudioHandleSelector)
			.HandleType(HandleType)
			.IsEnabled(bIsLocalEvent)
			.SelectedName_Lambda([WeakCollection, EventName, ActionIndex, MemberPath]()
			{
				const Core::FSubsonicEventActionBase* Action = FindAction(WeakCollection.Get(), EventName, ActionIndex);
				return Action ? AudioHandleTypes::GetSlotName(*Action, MemberPath) : FName();
			})
			.OnGetNames_Lambda([WeakCollection, HandleType]()
			{
				const USubsonicEventCollection* NamedCollection = WeakCollection.Get();
				return NamedCollection ? AudioHandleTypes::GetNamesToOffer(*NamedCollection, *HandleType) : TArray<FName>();
			})
			.OnGetNameError_Lambda([WeakCollection, HandleType](const FString& Text, FName RenamedName)
			{
				const USubsonicEventCollection* NamedCollection = WeakCollection.Get();
				if (!NamedCollection)
				{
					return AudioHandleTypes::GetNameError(Text);
				}

				return RenamedName.IsNone()
					? AudioHandleTypes::GetNewNameError(NamedCollection->GetDefinition(), *HandleType, Text)
					: AudioHandleTypes::GetRenameError(NamedCollection->GetDefinition(), Text, RenamedName);
			})
			.OnGetHandleDescription_Lambda([WeakCollection](FName Name)
			{
				const USubsonicEventCollection* NamedCollection = WeakCollection.Get();
				return NamedCollection ? AudioHandleTypes::GetHandleDescription(NamedCollection->GetDefinition(), Name) : FText::GetEmpty();
			})
			.OnNameCommitted_Lambda([PropertyHandle, WeakCollection, EventName, ActionIndex, MemberPath, HandleType](FName NewName)
			{
				USubsonicEventCollection* NamedCollection = WeakCollection.Get();
				const Core::FSubsonicEventActionBase* Action = FindAction(NamedCollection, EventName, ActionIndex);
				// Compared with case: picking the spelling the list offers corrects an action's display.
				if (!Action || AudioHandleTypes::GetSlotName(*Action, MemberPath).IsEqual(NewName, ENameCase::CaseSensitive))
				{
					return;
				}

				FScopedTransaction Transaction(FText::Format(LOCTEXT("SetActionAudioHandleTransaction", "Set {0}"), AudioHandleTypes::GetDisplayName(HandleType)));
				NamedCollection->Modify();
				const Core::FActionHandle ActionHandle { .Event = { .Collection = NamedCollection->GetHandle(), .EventName = EventName }, .Index = ActionIndex };
				Core::FSubsonicEventActionDefinition* MutableAction = NamedCollection->GetMutableDefinition().FindMutableAction(ActionHandle);
				Core::FSubsonicEventActionBase* MutableActionBase = MutableAction ? MutableAction->GetMutableActionBase() : nullptr;
				if (!MutableActionBase)
				{
					Transaction.Cancel();
					return;
				}

				// Notified through the member's handle so the collection and the editor see the edit as one made in the Inspector.
				PropertyHandle->NotifyPreChange();
				AudioHandleTypes::SetSlotName(*MutableActionBase, MemberPath, NewName);
				NamedCollection->GetMutableDefinition().BindAllParameters();
				PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
				AudioHandleTypes::NoteNameUsed(*HandleType, NewName);
			})
			.OnNameRenamed(OnNameRenamed)
			.OnCanRenameName_Lambda([WeakCollection, HandleType](FName Name)
			{
				const USubsonicEventCollection* RenamedCollection = WeakCollection.Get();
				return RenamedCollection && AudioHandleTypes::IsLocalHandle(RenamedCollection->GetDefinition(), *HandleType, Name);
			})
		];
	}

	void FSubsonicAudioHandleCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> PropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& Utils)
	{
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
