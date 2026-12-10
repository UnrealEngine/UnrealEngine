// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseMessageCustomizations.h"

#include "Editor.h"
#include "DetailWidgetRow.h"
#include "Framework/Views/TableViewMetadata.h"
#include "IPropertyUtilities.h"
#include "Localization/VerseMessage.h"
#include "Misc/Optional.h"
#include "PropertyHandle.h"
#include "ULangUEUtils.h"
#include "UObject/UObjectIterator.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/IToolTip.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"

#define LOCTEXT_NAMESPACE "VersePropertyEditor"

namespace VerseMessageCustomizationsLocal
{
	TArray<TSharedRef<IVerseInstanceMessagePathProvider>>& GetInstancePathProviders()
	{
		static TArray<TSharedRef<IVerseInstanceMessagePathProvider>> Providers;
		return Providers;
	}
}

struct FInstanceVersePathIterator
{
	enum class EIterationState
	{
		Invalid,    // encountered something that prevents a full path (eg. a container property)
		InProgress,
		Successful, // Iteration was completed successfully
	};

	FInstanceVersePathIterator(const UObject* InStartingObject, FName InStartingObjectPropertyName)
		: CurrentObject(InStartingObject)
		, CurrentPropertyName(InStartingObjectPropertyName)
	{
	}

	/**
	 * Iterator advance
	 */
	inline void operator++()
	{
		Advance();
	}

	bool operator==(const FInstanceVersePathIterator& Rhs) const { return CurrentObject == Rhs.CurrentObject; }
	bool operator!=(const FInstanceVersePathIterator& Rhs) const { return CurrentObject != Rhs.CurrentObject; }

	/** Conversion to "bool" returning true if the iterator is valid. */
	inline explicit operator bool() const
	{
		return State == EIterationState::InProgress;
	}
	inline bool operator !() const
	{
		return !(bool)*this;
	}

	inline const UObject* GetCurrentObject() const
	{
		return CurrentObject;
	}

	inline FName GetCurrentPropertyName() const
	{
		return CurrentPropertyName;
	}

	inline bool IsValid() const
	{
		return State != EIterationState::Invalid;
	}

	inline bool IsAtRoot() const
	{
		return bHasFoundRoot;
	}

private:
	void Advance()
	{
		if (State != EIterationState::InProgress)
		{
			// Once we've hit a conclusion, we're done
			return;
		}

		// if the previous go-round hit the root
		if (bHasFoundRoot)
		{
			State = EIterationState::Successful;
			return;
		}

		bool bHasAdvanced = false;

		for (const TSharedRef<IVerseInstanceMessagePathProvider>& Provider : VerseMessageCustomizationsLocal::GetInstancePathProviders())
		{
			FName ContainingPropertyName;
			const UObject* ContainingObject = nullptr;
			if (Provider->TryAdvance(CurrentObject, ContainingPropertyName, ContainingObject))
			{
				CurrentPropertyName = ContainingPropertyName;
				CurrentObject = ContainingObject;
				bHasAdvanced = true;
				break;
			}
		}

		if (!bHasAdvanced)
		{
			// general property case
			UObject* ReferencingObject = CurrentObject->GetOuter();
			const UClass* ReferencingClass = ReferencingObject->GetClass();
			ULANG_ASSERT(ReferencingClass);

			for (const FProperty* Property = ReferencingClass->PropertyLink; Property; Property = Property->PropertyLinkNext)
			{
				if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
				{
					if (CurrentObject->GetClass()->IsChildOf(ObjectProperty->PropertyClass))
					{
						TObjectPtr<UObject> PropertyValue;
						ObjectProperty->GetValue_InContainer(ReferencingObject, &PropertyValue);
						if (PropertyValue.Get() == CurrentObject)
						{
							CurrentPropertyName = ObjectProperty->GetFName();
							CurrentObject = ReferencingObject;
							bHasAdvanced = true;
							break;
						}
					}
				}
			}
		}

		if (bHasAdvanced)
		{
			bHasFoundRoot = FoundRoot();
		}
		else
		{
			// We didn't advance, so we'll call this whole path invalid
			State = EIterationState::Invalid;
		}
	}

	bool FoundRoot() const
	{
		for (const TSharedRef<IVerseInstanceMessagePathProvider>& Provider : VerseMessageCustomizationsLocal::GetInstancePathProviders())
		{
			switch (Provider->ClassifyRoot(CurrentObject))
			{
			case EVerseInstancePathRoot::Root:
				return true;
			case EVerseInstancePathRoot::NotRoot:
				return false;
			case EVerseInstancePathRoot::Unhandled:
			default:
				break;
			}
		}

		// Standard case: Verse classes should generally continue - non-verse classes should stop
		return Cast<UVerseClass>(CurrentObject->GetClass()) == nullptr;
	}

	bool TestObjectProperty(const FObjectProperty* ObjectProperty, const UObject* Outer, const UObject* Value)
	{
		if (Value->GetClass()->IsChildOf(ObjectProperty->PropertyClass))
		{
			TObjectPtr<UObject> PropertyValue;
			ObjectProperty->GetValue_InContainer(Outer, &PropertyValue);
			if (PropertyValue.Get() == Value)
			{
				return true;
			}
		}

		return false;
	}

private:
	const UObject* CurrentObject = nullptr;
	FName CurrentPropertyName = NAME_None;

	EIterationState State = EIterationState::InProgress;
	bool bHasFoundRoot = false;
};

// ---------------------------

TOptional<uLang::CUTF8String> FVerseMessageCustomization::GetVerseClassPathString(const UObject* Object)
{
	// Verse paths are just returned
	if (const UVerseClass* VerseClass = Cast<UVerseClass>(Object->GetClass()))
	{
		return TOptional<uLang::CUTF8String>(FULangConversionUtils::FStringToULangStr(VerseClass->GetVersePath().ToString()));
	}

	// Empty string on failure
	return TOptional<uLang::CUTF8String>();
}

FVerseMessageCustomization::FGetCurrentProjectVersePath FVerseMessageCustomization::GetCurrentProjectVersePathDelegate;

void FVerseMessageCustomization::RegisterGetCurrentProjectVersePath(const FGetCurrentProjectVersePath& InDelegate)
{
	GetCurrentProjectVersePathDelegate = InDelegate;
}

void FVerseMessageCustomization::UnregisterGetCurrentProjectVersePath()
{
	GetCurrentProjectVersePathDelegate.Unbind();
}

void FVerseMessageCustomization::RegisterInstancePathProvider(const TSharedRef<IVerseInstanceMessagePathProvider>& InProvider)
{
	VerseMessageCustomizationsLocal::GetInstancePathProviders().AddUnique(InProvider);
}

void FVerseMessageCustomization::UnregisterInstancePathProvider(const TSharedRef<IVerseInstanceMessagePathProvider>& InProvider)
{
	VerseMessageCustomizationsLocal::GetInstancePathProviders().Remove(InProvider);
}

TSharedRef<IPropertyTypeCustomization> FVerseMessageCustomization::MakeInstance()
{
	return MakeShareable(new FVerseMessageCustomization);
}

bool FVerseMessageCustomization::ShouldUseMessageSelector() const
{
	// Checking if the object path to get here includes something we can't represent in a versepath. e.g. arrays or other containers

	UObject* CurrentObj = nullptr;
	FPropertyAccess::Result Result = VerseMessagePropertyHandle->GetValue(CurrentObj);
	if (Result == FPropertyAccess::Result::MultipleValues)
	{
		// Multiple value situations can only select
		return true;
	}

	// No message-key means we can't edit inline. We can only select from existing messages
	return UniqueMessageKey.IsEmpty();
}

// New message selected from selector of existing messages
void FVerseMessageCustomization::OnSelectNewMessage(verse::message* InNewMessage, ESelectInfo::Type SelectType)
{
	GEditor->BeginTransaction(FText::Format(NSLOCTEXT("FVerseMessageCustomization", "SetPropertyValue", "Set {0}"), VerseMessagePropertyHandle->GetPropertyDisplayName()));

	VerseMessagePropertyHandle->NotifyPreChange();

	// Set by path so the write also lands on EditInlineNew nodes
	VerseMessagePropertyHandle->SetValueFromFormattedString(InNewMessage ? InNewMessage->GetPathName() : TEXT("None"));
	
	VerseMessagePropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	VerseMessagePropertyHandle->NotifyFinishedChangingProperties();

	GEditor->EndTransaction();

	if (TSharedPtr<IPropertyUtilities> Pinned = PropertyUtils.Pin())
	{
		Pinned->RequestForceRefresh();
	}
}

void FVerseMessageCustomization::CalculateUniqueMessagePathKey()
{
	UObject* CurrentObj = nullptr;
	FPropertyAccess::Result Result = VerseMessagePropertyHandle->GetValue(CurrentObj);
	if (Result != FPropertyAccess::Result::Success)
	{
		// Multiple values are not supported for directly editing and assigning new keys
		return;
	}

	FProperty* Property = VerseMessagePropertyHandle->GetProperty()->GetOwnerProperty();
	if (!Property->IsA<FObjectProperty>())
	{
		// Early out if the message reference property isn't an object-property. Eg. []message
		return;
	}
	
	FName PropName = Property->GetFName();
	if (PropName != NAME_None)
	{
		TUtf8StringBuilder<256> KeyBuilder;

		FInstanceVersePathIterator PathIter(SelectedObject, PropName);
		for (;PathIter; ++PathIter)
		{
			if (PathIter.IsAtRoot())
			{
				//if (const UObject* RootObject = PathIter.GetCurrentObject())
				const FName RootObjectName = PathIter.GetCurrentPropertyName();
				if (RootObjectName != NAME_None)
				{
					// Now that we're done, add in the level path part
					KeyBuilder.Prepend(FULangConversionUtils::FStringToULangStr(RootObjectName.ToString()).AsCString());
					KeyBuilder.Prepend("/");

					TOptional<FString> ProjectVersePath;
					if (GetCurrentProjectVersePathDelegate.IsBound())
					{
						ProjectVersePath = GetCurrentProjectVersePathDelegate.Execute();
					}

					if (ProjectVersePath.IsSet())
					{
						KeyBuilder.Prepend(FULangConversionUtils::FStringToULangStr(ProjectVersePath.GetValue()).AsCString());
					}
					else
					{
						// No project
						KeyBuilder.Prepend("/InvalidProject");
					}
				}
			}
			else
			{
				if (const UObject* CurrentObject = PathIter.GetCurrentObject())
				{
					const uLang::CUTF8String UnmangledPropertyName = FULangConversionUtils::FStringToULangStr(Verse::Names::UEPropToVerseName(PathIter.GetCurrentPropertyName()));

					if (TOptional<uLang::CUTF8String> TypeVerseString = GetVerseClassPathString(CurrentObject))
					{
						// Add a new segment to the path with type-qualifier
						KeyBuilder.Prepend(Verse::Names::GetDecoratedName(
							FULangConversionUtils::ULangStrToFUtf8StringView(*TypeVerseString),
							FULangConversionUtils::ULangStrToFUtf8StringView(UnmangledPropertyName)));
						KeyBuilder.Prepend("/");
					}
					else
					{
						// without type-qualifier
						KeyBuilder.Prepend(FULangConversionUtils::ULangStrToFUtf8StringView(UnmangledPropertyName));
						KeyBuilder.Prepend("/");
					}
				}
			}
		}

		if (PathIter.IsValid())
		{
			UniqueMessageKey = KeyBuilder.ToView();
		}
	}
}

#include "UObject/UObjectGlobals.h"

FVerseMessageCustomization::FVerseMessageCustomization()
{
	VerseKeyPropertyName = FName(Verse::Names::VersePropToUEName(TEXT("Key"), TEXT("Key")));
	VerseDefaultTextPropertyName = FName(Verse::Names::VersePropToUEName(TEXT("DefaultText"), TEXT("DefaultText")));
	VerseSubstitutionsPropertyName = FName(Verse::Names::VersePropToUEName(TEXT("Substitutions"), TEXT("Substitutions")));
}

void FVerseMessageCustomization::CustomizeHeader(TSharedRef<class IPropertyHandle> PropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	VerseMessagePropertyHandle = PropertyHandle;
	PropertyUtils = CustomizationUtils.GetPropertyUtilities();

	TArray<UObject*> OuterObjects;
	VerseMessagePropertyHandle->GetOuterObjects(OuterObjects);
	if (OuterObjects.Num() != 1)
	{
		return;
	}

	SelectedObject = OuterObjects[0];

	CalculateUniqueMessagePathKey();

	if (ShouldUseMessageSelector())
	{
		// If we're using a selector, we need to populate a list of possibilities.
		const UPackage* SelectedObjectPackage = SelectedObject->GetPackage();

		for (TObjectIterator<verse::message> MsgIter; MsgIter; ++MsgIter)
		{
			verse::message* Message = *MsgIter;

			// TODO: Better, more meaningful filtering
			const UPackage* MessagePackage = Message->GetPackage();
			if (SelectedObjectPackage == MessagePackage)
			{
				SelectableMessages.Add(Message);
			}
		}

		verse::message* SelectedMessage = nullptr;
		UObject* CurrentObj = nullptr;
		if (VerseMessagePropertyHandle->GetValue(CurrentObj) == FPropertyAccess::Success)
		{
			SelectedMessage = Cast<verse::message>(CurrentObj);
		}

		verse::string FirstLabelString = SelectedMessage ? SelectedMessage->DefaultText.Get() : verse::string("Missing Message");

		TSharedRef<SWidget> Picker = SNew(SComboBox<verse::message*>)
			.OptionsSource(&SelectableMessages)
			.InitiallySelectedItem(SelectedMessage)
			.ToolTipText_Static(&FVerseMessageCustomization::GetValueTooltip, VerseMessagePropertyHandle)
			.OnGenerateWidget_Lambda([this](verse::message* Item)
				{
					return SNew(SBox)
						.MaxDesiredWidth(600.0f)
						[
							SNew(STextBlock)
								.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
								.Text(FText::FromString(FUtf8String::Printf("Message: \"%s\"", *Item->DefaultText.Get())))
						];
				})
			.IsEnabled_Lambda([this]() -> bool
				{
					return VerseMessagePropertyHandle->IsEditable();
				})
			.OnSelectionChanged(this, &FVerseMessageCustomization::OnSelectNewMessage)
			[
				SNew(STextBlock)
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					.Text(FText::FromString(FUtf8String::Printf("Message: \"%s\"", *FirstLabelString)))
			];

		HeaderRow
			.NameContent()
			[
				VerseMessagePropertyHandle->CreatePropertyNameWidget(VerseMessagePropertyHandle->GetPropertyDisplayName())
			]
			.ValueContent()
			[
				Picker
			];

		return;
	}
	else 
	{
		// Use inline text editing
		static const FName NAME_MaxLength = "MaxLength";
		static const FName NAME_MultiLine = "MultiLine";

		bIsMultiLine = VerseMessagePropertyHandle->GetBoolMetaData(NAME_MultiLine);
		MaxLength = VerseMessagePropertyHandle->GetIntMetaData(NAME_MaxLength);

		if (bIsMultiLine)
		{
			HeaderRow
				.NameContent()
				[
					VerseMessagePropertyHandle->CreatePropertyNameWidget(VerseMessagePropertyHandle->GetPropertyDisplayName())
				]
				.ValueContent()
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						[
							SNew(SMultiLineEditableTextBox)
								.Text(this, &FVerseMessageCustomization::GetValueAsText)
								.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
								.SelectAllTextWhenFocused(false)
								.ClearKeyboardFocusOnCommit(false)
								.OnTextCommitted(this, &FVerseMessageCustomization::OnTextCommitted)
								.MaximumLength(MaxLength)
								.SelectAllTextOnCommit(false)
								.AutoWrapText(true)
								.ModiferKeyForNewLine(EModifierKey::Shift)
								.IsReadOnly(this, &FVerseMessageCustomization::IsReadOnly)
								.ToolTipText_Static(&FVerseMessageCustomization::GetValueTooltip, VerseMessagePropertyHandle)

						]
				];
		}
		else
		{
			HeaderRow
				.NameContent()
				[
					VerseMessagePropertyHandle->CreatePropertyNameWidget(VerseMessagePropertyHandle->GetPropertyDisplayName())
				]
				.ValueContent()
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						[
							SNew(SEditableTextBox)
								.Text(this, &FVerseMessageCustomization::GetValueAsText)
								.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
								.SelectAllTextWhenFocused(true)
								.ClearKeyboardFocusOnCommit(false)
								.OnTextCommitted(this, &FVerseMessageCustomization::OnTextCommitted)
								.MaximumLength(MaxLength)
								.SelectAllTextOnCommit(true)
								.IsReadOnly(this, &FVerseMessageCustomization::IsReadOnly)
								.ToolTipText_Static(&FVerseMessageCustomization::GetValueTooltip, VerseMessagePropertyHandle)
						]
				];
		}
	}
}

void FVerseMessageCustomization::OnTextCommitted(const FText& NewMsgText, ETextCommit::Type CommitInfo)
{
	if (!VerseMessagePropertyHandle.IsValid() || SelectedObject == nullptr)
	{
		return;
	}

	// VerseDevices/Classes/ASCriptDevice
	UObject* CurrentObj = nullptr;

	VerseMessagePropertyHandle->GetValue(CurrentObj);

	verse::string NewDefaultTextStr = FStringToVerseString(NewMsgText.ToString());
	
	bool bReplaceObject = false;
	if (CurrentObj == nullptr )
	{
		// non concrete case, property has nullptr to subobject verse::message
		if ((CommitInfo == ETextCommit::OnUserMovedFocus || CommitInfo == ETextCommit::Default) && NewMsgText.IsEmpty())
		{
			// Don't replace in this case, it feels weird to set the override state with an empty text box
			// when tabbing through or deselecting
		}
		else
		{
			// Hit when using enter or escape to commit the value
			bReplaceObject = true;
		}
	}
	else if (verse::message* CurrentMsg = Cast<verse::message>(CurrentObj))
	{
		// In this case, moving focus is viable for committing strings (ie. tabbing through a set of them)
		// Replace only when object has a different value for the text than the new text
		if (!CurrentMsg->DefaultText->Equals(NewDefaultTextStr))
		{
			bReplaceObject = true;
		}
	}

	if (bReplaceObject)
	{
		GEditor->BeginTransaction(FText::Format(NSLOCTEXT("FVerseMessageCustomization", "SetPropertyValue", "Set {0}"), VerseMessagePropertyHandle->GetPropertyDisplayName()));

		const EObjectFlags ObjectFlags = SelectedObject->GetMaskedFlags(RF_PropagateToSubObjects);
		verse::message* NewMessage = NewObject<verse::message>(SelectedObject, NAME_None, ObjectFlags);
		
		NewMessage->Key.Init(UniqueMessageKey, NewMessage);
		NewMessage->DefaultText.Init(NewDefaultTextStr, NewMessage);

		VerseMessagePropertyHandle->NotifyPreChange();

		// Set by path so the write also lands on EditInlineNew nodes
		VerseMessagePropertyHandle->SetValueFromFormattedString(NewMessage->GetPathName());

		VerseMessagePropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
		VerseMessagePropertyHandle->NotifyFinishedChangingProperties();
		
		GEditor->EndTransaction();
	}
}

FText FVerseMessageCustomization::GetValueAsText() const
{
	FText Text;

	if (VerseMessagePropertyHandle.IsValid())
	{
		UObject* CurrentObj = nullptr;
		if (VerseMessagePropertyHandle->GetValue(CurrentObj) == FPropertyAccess::Success)
		{
			if (verse::message* CurrentMsg = Cast<verse::message>(CurrentObj))
			{
				Text = FText::FromString(VerseStringToFString(*CurrentMsg->DefaultText));
			}
		}
		else if (VerseMessagePropertyHandle->GetValueAsFormattedText(Text) == FPropertyAccess::MultipleValues)
		{
			Text = LOCTEXT("MultipleValues", "Multiple Values");
		}
	}

	return Text;
}

FText FVerseMessageCustomization::GetValueTooltip(TSharedPtr<IPropertyHandle> PropertyHandle)
{
	FText Result;

	if (PropertyHandle.IsValid())
	{
		UObject* CurrentObj = nullptr;
		if (PropertyHandle->GetValue(CurrentObj) == FPropertyAccess::Success)
		{
			if (verse::message* CurrentMsg = Cast<verse::message>(CurrentObj))
			{
				Result = FText::FromString(FString::Printf(TEXT("Text: '%s'\r\nKey: `%s`"), *VerseStringToFString(CurrentMsg->DefaultText), *VerseStringToFString(CurrentMsg->Key)));
			}
		}
		else if (PropertyHandle->GetValueAsFormattedText(Result) == FPropertyAccess::MultipleValues)
		{
			Result = LOCTEXT("MultipleValues", "Multiple Values");
		}
	}

	return Result;
}

bool FVerseMessageCustomization::IsReadOnly() const
{
	return VerseMessagePropertyHandle.IsValid() && VerseMessagePropertyHandle->IsEditConst();
}

#undef LOCTEXT_NAMESPACE

