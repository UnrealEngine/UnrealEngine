// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagContainerCustomizationBase.h"

#include "Containers/VersePath.h"
#include "Editor.h"
#include "Editor/EditorEngine.h" // FAssetReferenceFilterContext
#include "PropertyHandle.h"
#include "DetailWidgetRow.h"
#include "TagRegistrationHandler.h"
#include "IPropertyUtilities.h"
#include "IVerseTagHolder.h"
#include "IVerseTagsModule.h"
#include "Modules/ModuleManager.h"
#include "SVerseTagDisplayAndEditWidget.h"
#include "VerseTagClipboard.h"

#define LOCTEXT_NAMESPACE "VerseTagContainerCustomizationBase"

FVerseTagContainerCustomizationBase::~FVerseTagContainerCustomizationBase()
{
	GEditor->UnregisterForUndo(this);

	IVerseTagsModule& Module = FModuleManager::GetModuleChecked<IVerseTagsModule>("VerseTags");
	if (UTagRegistrationHandler* TagRegistrationHandler = Module.GetTagRegistrationHandler())
	{
		TagRegistrationHandler->OnRootTagsGathered.RemoveAll(this);
	}
}


void FVerseTagContainerCustomizationBase::CustomizeHeader(TSharedRef<class IPropertyHandle> InStructPropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	using namespace UE::VerseTagsEditorUIUtil;

	StructPropertyHandle = InStructPropertyHandle;

	PropertyUtilitiesWeak = StructCustomizationUtils.GetPropertyUtilities();

	TArray<TSharedPtr<IVerseTagHolder>> TagHolders = MakeTagHolders();
	if (TagHolders.IsEmpty())
	{
		return;
	}

	FSimpleDelegate OnTagContainerChanged = FSimpleDelegate::CreateSP(this, &FVerseTagContainerCustomizationBase::RefreshTagList);
	StructPropertyHandle->SetOnPropertyValueChanged(OnTagContainerChanged);

	HeaderRow
		.NameContent()
		[
			StructPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MaxDesiredWidth(512)
		[
			SAssignNew(TagWidget, SVerseTagDisplayAndEditWidget, TagHolders)
				.ReadOnly(StructPropertyHandle->IsEditConst())
				.InitializeAssetReferenceFilterContext(
					SVerseTagDisplayAndEditWidget::FInitializeAssetReferenceFilterContext::CreateSPLambda(this,
						[this](FAssetReferenceFilterContext& AssetReferenceFilterContext) 
					{
						AssetReferenceFilterContext.AddReferencingAssetsFromPropertyHandle(StructPropertyHandle);
					}))
		]
		.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseTagContainerCustomizationBase::CopyTags)))
		.PasteAction(FUIAction(
			FExecuteAction::CreateSP(this, &FVerseTagContainerCustomizationBase::PasteTags),
			FCanExecuteAction::CreateSP(this, &FVerseTagContainerCustomizationBase::CanPasteTags)));

	GEditor->RegisterForUndo(this);

	// Bind to any changes (e.g. script recompile)
	IVerseTagsModule& Module = FModuleManager::GetModuleChecked<IVerseTagsModule>("VerseTags");
	if (UTagRegistrationHandler* TagRegistrationHandler = Module.GetTagRegistrationHandler())
	{
		TagRegistrationHandler->OnRootTagsGathered.AddSP(this, &FVerseTagContainerCustomizationBase::OnNewRootTagsSet);
	}
}


void FVerseTagContainerCustomizationBase::PostUndo(bool bSuccess)
{
	if (bSuccess && PropertyUtilitiesWeak.IsValid())
	{
		PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
	}
}


void FVerseTagContainerCustomizationBase::PostRedo(bool bSuccess)
{
	if (bSuccess && PropertyUtilitiesWeak.IsValid())
	{
		PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
	}
}

void FVerseTagContainerCustomizationBase::OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags)
{
	if (TagWidget.IsValid())
	{
		TagWidget.Pin()->OnNewRootTagsSet(RootTags);
	}
}

void FVerseTagContainerCustomizationBase::RefreshTagList()
{
	if (TagWidget.IsValid())
	{
		TagWidget.Pin()->RefreshTagList();
	}
}

void FVerseTagContainerCustomizationBase::CopyTags()
{
	UE::VerseTagsEditorUIUtil::Clipboard::CopyTagTypes(MakeTagHolders());
}

void FVerseTagContainerCustomizationBase::PasteTags()
{
	if (UE::VerseTagsEditorUIUtil::Clipboard::PasteTagTypes(MakeTagHolders()))
	{
		RefreshTagList();
	}
}

bool FVerseTagContainerCustomizationBase::CanPasteTags() const
{
	return StructPropertyHandle && !StructPropertyHandle->IsEditConst() && UE::VerseTagsEditorUIUtil::Clipboard::CanPasteTagTypes();
}

#undef LOCTEXT_NAMESPACE
