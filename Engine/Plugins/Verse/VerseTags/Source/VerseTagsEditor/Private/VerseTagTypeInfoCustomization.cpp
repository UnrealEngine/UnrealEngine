// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTagTypeInfoCustomization.h"

#include "Containers/VersePath.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "IDetailChildrenBuilder.h"
#include "IVerseTagHolder.h"
#include "IVerseTagsModule.h"
#include "Modules/ModuleManager.h"
#include "PropertyHandle.h"
#include "SVerseTagEditWidget.h"
#include "TagRegistrationHandler.h"
#include "VerseTagTypeInfoContainer.h"
#include "Widgets/Input/SComboButton.h"

#define LOCTEXT_NAMESPACE "VerseTagTypeCustomization"

namespace VerseTagTypeInfoCustomizationLocals
{
	class FPropertyHandleTagHolderWrapper : public UE::VerseTagsEditorUIUtil::IVerseTagHolder
	{
	public:
		FPropertyHandleTagHolderWrapper(class UObject* InOwnerObj, TWeakPtr<IPropertyHandle> InPropertyHandle, FVerseTagTypeInfo* InTypeInfo)
			: TypeInfoOwner(InOwnerObj)
			, PropertyHandle(InPropertyHandle)
			, TagTypeInfo(InTypeInfo)
		{
		}
		virtual ~FPropertyHandleTagHolderWrapper() {};

		virtual bool IsValid() const override
		{
			return TypeInfoOwner.IsValid() && PropertyHandle.IsValid() && TagTypeInfo != nullptr;
		}

		virtual void MarkAsTransactionalForTagChange() override
		{
			if (TypeInfoOwner.IsValid())
			{
				TypeInfoOwner->SetFlags(RF_Transactional);
			}
		}

		virtual bool GetValidTagTypeInfos(TArray<FVerseTagTypeInfo>& TagTypeInfosOut) const override
		{
			TagTypeInfosOut.Reset();
			if (TypeInfoOwner.IsValid() && ensure(TagTypeInfo))
			{
				if (TagTypeInfo->IsValid())
				{
					TagTypeInfosOut.Add(*TagTypeInfo);
					return true;
				}
			}
			return false;
		}

		virtual bool ContainsTag(const FVerseTagTypeInfo& Tag) const override
		{
			if (TypeInfoOwner.IsValid() && ensure(TagTypeInfo))
			{
				return TagTypeInfo->MatchesTag(Tag);
			}
			return false;
		}

		virtual bool AddTag(const FVerseTagTypeInfo& Tag) override
		{
			if (IsValid())
			{
				TypeInfoOwner->Modify();
				PropertyHandle.Pin()->NotifyPreChange();

				*TagTypeInfo = Tag;

				PropertyHandle.Pin()->NotifyPostChange(EPropertyChangeType::Unspecified);
				PropertyHandle.Pin()->NotifyFinishedChangingProperties();
				return true;
			}
			return false;
		}

		virtual bool RemoveTag(const FVerseTagTypeInfo& Tag) override
		{
			if (IsValid() && TagTypeInfo->MatchesTag(Tag))
			{
				TypeInfoOwner->Modify();
				PropertyHandle.Pin()->NotifyPreChange();

				*TagTypeInfo = FVerseTagTypeInfo();

				PropertyHandle.Pin()->NotifyPostChange(EPropertyChangeType::Unspecified);
				PropertyHandle.Pin()->NotifyFinishedChangingProperties();
				return true;
			}
			return false;
		}

		virtual bool ClearTags() override
		{
			if (IsValid())
			{
				TypeInfoOwner->Modify();
				PropertyHandle.Pin()->NotifyPreChange();

				*TagTypeInfo = FVerseTagTypeInfo();

				PropertyHandle.Pin()->NotifyPostChange(EPropertyChangeType::Unspecified);
				PropertyHandle.Pin()->NotifyFinishedChangingProperties();
				return true;
			}
			return false;
		}

	private:
		/** Owning UObject of the tag being edited */
		TWeakObjectPtr<class UObject> TypeInfoOwner;

		/** Property handle for the property being edited */
		TWeakPtr<IPropertyHandle> PropertyHandle;

		/** Tag to edit */
		FVerseTagTypeInfo* TagTypeInfo;
	};
}

TSharedRef<IPropertyTypeCustomization> FVerseTagTypeInfoCustomization::MakeInstance()
{
	return MakeShareable(new FVerseTagTypeInfoCustomization);
}

void FVerseTagTypeInfoCustomization::CustomizeHeader(TSharedRef<class IPropertyHandle> InStructPropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	TagContainer = MakeShareable(new FVerseTagTypeInfoContainer);
	StructPropertyHandle = InStructPropertyHandle;

	FSimpleDelegate OnTagChanged = FSimpleDelegate::CreateSP(this, &FVerseTagTypeInfoCustomization::OnPropertyValueChanged);
	StructPropertyHandle->SetOnPropertyValueChanged(OnTagChanged);

	BuildTagHolders();
	if (!ensure(!TagHolders.IsEmpty()))
	{
		return;
	}

	HeaderRow
	.NameContent()
	[
		StructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	.MaxDesiredWidth(512)
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SAssignNew(EditButton, SComboButton)
			.OnGetMenuContent(this, &FVerseTagTypeInfoCustomization::GetListContent)
			.OnMenuOpenChanged(this, &FVerseTagTypeInfoCustomization::OnTagListMenuOpenStateChanged)
			.ContentPadding(FMargin(2.0f, 2.0f))
			.MenuPlacement(MenuPlacement_BelowAnchor)
			.ButtonContent()
			[
				SNew(STextBlock)
				.Text(LOCTEXT("TagCustomization_Edit", "Edit"))
			]
		]
		
		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SBorder)
			.Padding(4.0f)
			[
				SNew(STextBlock)
				.Text(this, &FVerseTagTypeInfoCustomization::GetSelectedTagText)
				.ToolTipText(this, &FVerseTagTypeInfoCustomization::GetSelectedTagToolTipText)
			]
		]
	];

	// Bind to any changes (e.g. script recompile)
	IVerseTagsModule& Module = FModuleManager::GetModuleChecked<IVerseTagsModule>("VerseTags");
	if (UTagRegistrationHandler* TagRegistrationHandler = Module.GetTagRegistrationHandler())
	{
		TagRegistrationHandler->OnRootTagsGathered.AddSP(this, &FVerseTagTypeInfoCustomization::OnNewRootTagsSet);
	}
}

void FVerseTagTypeInfoCustomization::OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags)
{
	OnPropertyValueChanged();
}

TSharedRef<SWidget> FVerseTagTypeInfoCustomization::GetListContent()
{
	using namespace UE::VerseTagsEditorUIUtil;

	BuildTagHolders();
	
	TSharedRef<SVerseTagEditWidget> TagWidget =
		SNew(SVerseTagEditWidget, TagHolders)
		.ReadOnly(StructPropertyHandle->IsEditConst())
		.MultiSelect(false)
		.OnTagChanged(this, &FVerseTagTypeInfoCustomization::OnPropertyValueChanged)
		.InitializeAssetReferenceFilterContext(
			SVerseTagEditWidget::FInitializeAssetReferenceFilterContext::CreateSPLambda(this,
				[this](FAssetReferenceFilterContext& AssetReferenceFilterContext)
				{
					AssetReferenceFilterContext.AddReferencingAssetsFromPropertyHandle(StructPropertyHandle);
				}));

	LastTagWidget = TagWidget;

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.MaxHeight(400)
		[
			TagWidget
		];
}

void FVerseTagTypeInfoCustomization::OnTagListMenuOpenStateChanged(bool bIsOpened)
{
	if (bIsOpened)
	{
		TSharedPtr<UE::VerseTagsEditorUIUtil::SVerseTagEditWidget> TagWidget = LastTagWidget.Pin();
		if (TagWidget.IsValid())
		{
			EditButton->SetMenuContentWidgetToFocus(TagWidget->GetWidgetToFocusOnOpen());
		}
	}
}

void FVerseTagTypeInfoCustomization::OnPropertyValueChanged()
{
	SelectedTag = {};
	if (StructPropertyHandle.IsValid() && StructPropertyHandle->GetProperty() && TagHolders.Num() > 0)
	{
		TArray<void*> RawStructData;
		StructPropertyHandle->AccessRawData(RawStructData);
		if (RawStructData.Num() > 0)
		{
			const FVerseTagTypeInfo* Tag = (FVerseTagTypeInfo*)(RawStructData[0]);
			if (Tag && Tag->IsInstantiable())
			{
				SelectedTag = *Tag;
			}			
		}
	}
}

FVerseTagTypeInfoCustomization::~FVerseTagTypeInfoCustomization()
{
	IVerseTagsModule& Module = FModuleManager::GetModuleChecked<IVerseTagsModule>("VerseTags");
	if (UTagRegistrationHandler* TagRegistrationHandler = Module.GetTagRegistrationHandler())
	{
		TagRegistrationHandler->OnRootTagsGathered.RemoveAll(this);
	}
}

void FVerseTagTypeInfoCustomization::BuildTagHolders()
{
	using namespace VerseTagTypeInfoCustomizationLocals;

	TagHolders.Reset();
	if (!StructPropertyHandle)
	{
		return;
	}

	TArray<UObject*> OuterObjects;
	StructPropertyHandle->GetOuterObjects(OuterObjects);

	FStructProperty* StructProperty = CastField<FStructProperty>(StructPropertyHandle->GetProperty());
	if (StructProperty && StructProperty->Struct->IsChildOf(FVerseTagTypeInfo::StaticStruct()))
	{
		StructPropertyHandle->EnumerateRawData([this, StructProperty, &OuterObjects](void* RawData, const int32 Index, const int32 /*NumDatas*/)
		{
			if (ensureMsgf(OuterObjects.IsValidIndex(Index), TEXT("Expecting OuterObjects to be aligned with indices gotten in EnumerateRawData")))
			{
				TagHolders.Add(MakeShared<FPropertyHandleTagHolderWrapper>(OuterObjects[Index], StructPropertyHandle, static_cast<FVerseTagTypeInfo*>(RawData)));
			}
			return true;
		});
	}

	OnPropertyValueChanged();
}

FText FVerseTagTypeInfoCustomization::GetSelectedTagText() const
{
	if (SelectedTag.IsInstantiable())
	{
		return SelectedTag.GetTagDisplayName();
	}
	return LOCTEXT("None", "None");
}

FText FVerseTagTypeInfoCustomization::GetSelectedTagToolTipText() const
{
	if (SelectedTag.IsInstantiable())
	{
		return SelectedTag.GetTagVersePath().AsText();
	}
	return FText::GetEmpty();
}

#undef LOCTEXT_NAMESPACE
