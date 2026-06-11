// Copyright Epic Games, Inc. All Rights Reserved.

#include "Customizations/MovieSceneVerseEventCustomization.h"

#include "Channels/MovieSceneVerseEventChannel.h"
#include "DetailWidgetRow.h"
#include "EntityEditorStyle.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyTypeCustomization.h"
#include "IPropertyUtilities.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "PropertyCustomizationHelpers.h"
#include "Sections/MovieSceneVerseEventSection.h"
#include "ScopedTransaction.h"
#include "VerseVM/VVMVerseClass.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MovieSceneVerseEventCustomization"

TSharedRef<IPropertyTypeCustomization> FMovieSceneVerseEventCustomization::MakeInstance()
{
	return MakeShared<FMovieSceneVerseEventCustomization>();
}

TSharedRef<IPropertyTypeCustomization> FMovieSceneVerseEventCustomization::MakeInstance(UMovieSceneVerseEventSection* InSection)
{
	TSharedRef<FMovieSceneVerseEventCustomization> Customization = MakeShared<FMovieSceneVerseEventCustomization>();
	Customization->WeakExternalSection = InSection;
	return Customization;
}

void FMovieSceneVerseEventCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
}

void FMovieSceneVerseEventCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	PropertyHandle = InPropertyHandle;
	PropertyUtilities = CustomizationUtils.GetPropertyUtilities();

	ChildBuilder.AddCustomRow(FText())
	.NameContent()
	[
		SNew(STextBlock)
		.Font(CustomizationUtils.GetRegularFont())
		.Text(LOCTEXT("EndpointValueText", "Endpoint"))
	]
	.ValueContent()
	.MinDesiredWidth(200.f)
	[
		SNew(SHorizontalBox)

		+SHorizontalBox::Slot()
		[
			SNew(SComboButton)
			.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
			.ForegroundColor(FSlateColor::UseForeground())
			.OnGetMenuContent(this, &FMovieSceneVerseEventCustomization::GetEndpointMenuContent)
			.CollapseMenuOnParentFocus(true)
			.ContentPadding(FMargin(4.f, 0.f))
			.ButtonContent()
			[
				SNew(SHorizontalBox)

				+SHorizontalBox::Slot()
				.Padding(FMargin(0.f, 0.f, 4.f, 0.f))
				.VAlign(VAlign_Center)
				.AutoWidth()
				[
					SNew(SImage)
					.Image(this, &FMovieSceneVerseEventCustomization::GetEndpointIcon)
				]

				+SHorizontalBox::Slot()
				.Padding(FMargin(0.f, 0.f, 4.f, 0.f))
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Font(CustomizationUtils.GetRegularFont())
					.Text(this, &FMovieSceneVerseEventCustomization::GetEndpointName)
				]
			]
		]
	];
}

TSharedRef<SWidget> FMovieSceneVerseEventCustomization::GetEndpointMenuContent()
{
	UMovieSceneSequence* Sequence = GetCommonSequence();
	if (!Sequence)
	{
		return SNullWidget::NullWidget;
	}

	TArray<UMovieSceneVerseEventSection*> EditObjects;
	GetEditSections(EditObjects);

	TArray<UClass*> BoundObjectClasses;
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	for (UMovieSceneVerseEventSection* Obj : EditObjects)
	{
		FGuid ObjectBindingID;
		UMovieSceneTrack* CurTrack = Obj ? Obj->GetTypedOuter<UMovieSceneTrack>() : nullptr;
		if (CurTrack)
		{
			MovieScene->FindTrackBinding(*CurTrack, ObjectBindingID);
		}

		BoundObjectClasses.Add(const_cast<UClass*>(MovieSceneHelpers::GetBoundObjectClass(Sequence, ObjectBindingID)));
	}

	FMenuBuilder MenuBuilder(true, nullptr, nullptr, true);

	MenuBuilder.AddMenuEntry(
			LOCTEXT("ClearEndpoint", "Clear"),
			LOCTEXT("ClearEndpointTooltip", "Unbind Verse function"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.Delete")),
			FUIAction(
				FExecuteAction::CreateSP(
					this,
					&FMovieSceneVerseEventCustomization::ExecuteBindToEndpoint,
					FVerseFunctionDescriptor()))
			);

	UClass* CommonClass = UClass::FindCommonBase(BoundObjectClasses);
	if (UVerseClass* VerseClass = Cast<UVerseClass>(CommonClass))
	{
		MenuBuilder.BeginSection(NAME_None, VerseClass->GetDisplayNameText());

		VerseClass->ForEachVerseFunction(
				[this, VerseClass, &MenuBuilder](FVerseFunctionDescriptor FuncDesc)
				{
					if (ShouldShowVerseEndpoint(VerseClass, FuncDesc))
					{
						MenuBuilder.AddMenuEntry(
								FText::FromName(FuncDesc.DisplayName),
								FText::Format(
									LOCTEXT("BindToEndpointTooltip", "Bind to this Verse function (mangled name: {0})"),
									FText::FromName(FuncDesc.UEName)),
								FSlateIcon(),
								FUIAction(
									FExecuteAction::CreateSP(
										this, 
										&FMovieSceneVerseEventCustomization::ExecuteBindToEndpoint,
										FuncDesc))
								);
					}
					return true;
				});

		MenuBuilder.EndSection();
	}

	return MenuBuilder.MakeWidget();
}

const FSlateBrush* FMovieSceneVerseEventCustomization::GetEndpointIcon() const
{
	FMovieSceneVerseEventPayload Payload;
	ECommonPayloadResult Result = GetCommonEventPayload(Payload);
	switch (Result)
	{
		case ECommonPayloadResult::None:
		default:
			return FAppStyle::GetBrush("Sequencer.UnboundEvent");
		case ECommonPayloadResult::Success:
			return FEntityEditorStyle::Get().GetBrush("Icons.Verse");
		case ECommonPayloadResult::MultipleValues:
			return FAppStyle::GetBrush("Sequencer.MultipleEvents");
	}
}

FText FMovieSceneVerseEventCustomization::GetEndpointName() const
{
	FMovieSceneVerseEventPayload Payload;
	ECommonPayloadResult Result = GetCommonEventPayload(Payload);
	switch (Result)
	{
		case ECommonPayloadResult::None:
		default:
			return LOCTEXT("UnboundText", "Unbound");
		case ECommonPayloadResult::Success:
			return FText::FromName(Payload.EventDisplayName);
		case ECommonPayloadResult::MultipleValues:
			return LOCTEXT("MultipleValuesText", "Multiple Values");
	}
}

void FMovieSceneVerseEventCustomization::ExecuteBindToEndpoint(FVerseFunctionDescriptor FuncDesc)
{
	FScopedTransaction Transaction(LOCTEXT("BindToEndpoint_Transaction", "Set Verse Endpoint"));

	// Flag the parent sections as modified.
	TArray<UMovieSceneVerseEventSection*> EditObjects;
	GetEditSections(EditObjects);
	for (UMovieSceneVerseEventSection* EditObject : EditObjects)
	{
		EditObject->Modify();
	}

	PropertyHandle->NotifyPreChange();

	// Set the endpoint names.
	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);
	for (int32 Index = 0; Index < RawData.Num(); ++Index)
	{
		FMovieSceneVerseEventPayload* EventPayload = static_cast<FMovieSceneVerseEventPayload*>(RawData[Index]);
		EventPayload->EventDisplayName = FuncDesc.DisplayName;
		EventPayload->EventMangledName = FuncDesc.UEName;
		EventPayload->EventOwnerClass = FuncDesc.Function ? FuncDesc.Function->GetTypedOuter<UVerseClass>() : nullptr;
	}

	PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	PropertyHandle->NotifyFinishedChangingProperties();

	if (PropertyUtilities.IsValid())
	{
		PropertyUtilities->ForceRefresh();
	}
}

void FMovieSceneVerseEventCustomization::GetEditSections(TArray<UMovieSceneVerseEventSection*>& OutEditSections) const
{
	TArray<UObject*> EditObjects;
	PropertyHandle->GetOuterObjects(EditObjects);

	if (EditObjects.Num() > 0)
	{
		for (UObject* EditObject : EditObjects)
		{
			if (UMovieSceneVerseEventSection* EventSection = Cast<UMovieSceneVerseEventSection>(EditObject))
			{
				OutEditSections.Add(EventSection);
			}
		}
	}
	else if (WeakExternalSection.IsValid())
	{
		OutEditSections.Add(WeakExternalSection.Get());
	}
}

UMovieSceneSequence* FMovieSceneVerseEventCustomization::GetCommonSequence() const
{
	TArray<UMovieSceneVerseEventSection*> EditObjects;
	GetEditSections(EditObjects);

	UMovieSceneSequence* CommonSequence = nullptr;
	for (UMovieSceneVerseEventSection* Obj : EditObjects)
	{
		UMovieSceneSequence* CurSequence = Obj ? Obj->GetTypedOuter<UMovieSceneSequence>() : nullptr;
		if (CommonSequence && CommonSequence != CurSequence)
		{
			return nullptr;
		}

		CommonSequence = CurSequence;
	}
	return CommonSequence;
}

FMovieSceneVerseEventCustomization::ECommonPayloadResult 
FMovieSceneVerseEventCustomization::GetCommonEventPayload(FMovieSceneVerseEventPayload& OutPayload) const
{
	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);
	if (RawData.Num() == 0)
	{
		return ECommonPayloadResult::None;
	}

	OutPayload = *static_cast<FMovieSceneVerseEventPayload*>(RawData[0]);
	for (int32 Index = 1; Index < RawData.Num(); ++Index)
	{
		const FMovieSceneVerseEventPayload& CurPayload = *static_cast<FMovieSceneVerseEventPayload*>(RawData[Index]);
		if (CurPayload != OutPayload)
		{
			return ECommonPayloadResult::MultipleValues;
		}
	}
	return ECommonPayloadResult::Success;
}

bool FMovieSceneVerseEventCustomization::ShouldShowVerseEndpoint(UVerseClass* VerseClass, const FVerseFunctionDescriptor& FuncDesc) const
{
	if (ensure(VerseClass))
	{
		return VerseClass->CanMemberFunctionBeCalledFromGameplaySystems(FuncDesc.DisplayName);
	}
	return false;
}

#undef LOCTEXT_NAMESPACE

