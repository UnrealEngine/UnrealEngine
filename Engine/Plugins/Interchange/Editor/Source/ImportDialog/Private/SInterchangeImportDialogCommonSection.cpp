// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInterchangeImportDialogCommonSection.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailsView.h"
#include "InterchangeImportDialogUtils.h"
#include "InterchangeImportDialogWithPreset.h"
#include "InterchangeImportDialogStyle.h"
#include "InterchangePipelineBase.h"
#include "IDetailCustomization.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "ObjectEditorUtils.h"
#include "PropertyEditorDelegates.h"
#include "PropertyHandle.h"
#include "SInterchangeImportDialogWithPreset.h"
#include "UObject/UnrealType.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Interchange::ImportDialog
{
	/** The only categories this section shows. Everything else the pipelines declare belongs to another one. */
	static const TSet<FName>& GetCommonSectionCategories()
	{
		static const TSet<FName> Categories = {"Common"};
		return Categories;
	}

	/**
	 * Customize the Pipeline Settings category on top of the Common category
	 */
	class FCommonSectionDetailsCustomization : public IDetailCustomization
	{
	public:
		/** IDetailCustomization interface */
		virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
		{
			const TSharedRef<IPropertyHandle> PipelinesHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UInterchangeImportDialogPipelines, Pipelines));
			DetailBuilder.HideProperty(PipelinesHandle);

			// Taking the name off the container's own property keeps the section to one top level category
			const FName ParentCategoryName = FObjectEditorUtils::GetCategoryFName(PipelinesHandle->GetProperty());
			IDetailCategoryBuilder& ParentCategory = DetailBuilder.EditCategory(ParentCategoryName);

			ParentCategory
				.InitiallyCollapsed(true)
				.HeaderContent(
					SNew(STextBlock)
					.Text(ParentCategory.GetDisplayName())
					.Font(FInterchangeImportDialogStyle::Get().GetFontStyle("FontStyle.NormalBoldFont")),
					/*bWholeRowContent*/ true);

			AddPipelineCategoryGroups(DetailBuilder, ParentCategory);
		}
		/** End IDetailCustomization interface */

	private:
		/**
		 * Adds every pipeline property belonging to one of the section's categories to a group named after that category.
		 * This Detail view is customizing the container of the Pipelines not the pipelines,
		 * so we need to add their properties as external objects.
		 */
		void AddPipelineCategoryGroups(IDetailLayoutBuilder& DetailBuilder, IDetailCategoryBuilder& ParentCategory) const
		{
			TArray<TWeakObjectPtr<UObject>> EditingObjects;
			DetailBuilder.GetObjectsBeingCustomized(EditingObjects);

			TMap<FName, IDetailGroup*> CategoryGroups;
			TSet<const UObject*> VisitedPipelines;

			for (const TWeakObjectPtr<UObject>& EditingObject : EditingObjects)
			{
				const UInterchangeImportDialogPipelines* PipelineContainer = Cast<UInterchangeImportDialogPipelines>(EditingObject.Get());
				if (!PipelineContainer)
				{
					continue;
				}

				for (const TObjectPtr<UInterchangePipelineBase>& Pipeline : PipelineContainer->Pipelines)
				{
					const bool bIsReimportContext = Pipeline && Pipeline->IsReimportContext();
					FSectionHelper::ForEachPipelineProperty(Pipeline, VisitedPipelines,
						[&ParentCategory, &CategoryGroups, bIsReimportContext](UObject& Owner, const FProperty& Property, const FName& CategoryName)
						{
							if (FSectionHelper::IsPipelinePropertyVisible(Owner, Property, bIsReimportContext))
							{
								AddCommonProperty(Owner, Property, CategoryName, ParentCategory, CategoryGroups);
							}
						});
				}
			}
		}

		/** Adds the property to the group of its category when that category is one the section shows. */
		static void AddCommonProperty(UObject& Owner, const FProperty& Property, FName CategoryName, IDetailCategoryBuilder& ParentCategory, TMap<FName, IDetailGroup*>& CategoryGroups)
		{
			if (!GetCommonSectionCategories().Contains(CategoryName))
			{
				return;
			}

			IDetailGroup*& CategoryGroup = CategoryGroups.FindOrAdd(CategoryName);
			if (!CategoryGroup)
			{
				CategoryGroup = &ParentCategory.AddGroup(CategoryName, FObjectEditorUtils::GetCategoryText(CategoryName), /*bForAdvanced = */false, /*bStartExpanded = */true);

				// Allows us to have the header of a category nested into another one
				CategoryGroup->SetDisplayMode(EDetailGroupDisplayMode::Category);
			}

			const TArray<UObject*> OwnerAsArray{ &Owner };
			IDetailPropertyRow& PropertyRow = CategoryGroup->AddExternalObjectProperty(OwnerAsArray, Property.GetFName(), EPropertyLocation::Default, FAddPropertyParams());
			if (FSectionHelper::IsPipelinePropertyLocked(Owner, Property))
			{
				FSectionHelper::LockPropertyRow(PropertyRow);
			}
		}
	};

	SInterchangeImportDialogCommonSection::SInterchangeImportDialogCommonSection()
	{
	}

	SInterchangeImportDialogCommonSection::~SInterchangeImportDialogCommonSection()
	{
	}

	TSharedRef<IDetailCustomization> SInterchangeImportDialogCommonSection::MakeInstance()
	{
		return MakeShared<FCommonSectionDetailsCustomization>();
	}

	bool SInterchangeImportDialogCommonSection::IsSectionEmpty() const
	{
		if (!PresetAsset.IsValid())
		{
			return true;
		}

		const UInterchangeImportDialogPipelines* PipelineContainer = GetPipelineContainer();
		return !PipelineContainer || PipelineContainer->Pipelines.IsEmpty();
	}

	UInterchangeImportDialogPipelines* SInterchangeImportDialogCommonSection::GetPipelineContainer() const
	{
		FImportDialogWithPresetPtr OwnerWidget = OwnerWidgetWeakPtr.Pin();
		return OwnerWidget.IsValid() ? OwnerWidget->GetPipelines() : nullptr;
	}

	void SInterchangeImportDialogCommonSection::Construct(const FArguments& InArgs, FImportDialogWithPresetWeak& InOwnerWidgetWeakPtr, UInterchangeImportPresetAsset* InPresetAsset)
	{
		SImportDialogSectionBase::Construct(SImportDialogSectionBase::FArguments(), InOwnerWidgetWeakPtr, InPresetAsset);

		if (!OwnerWidgetWeakPtr.IsValid() || !ensure(PresetAsset.IsValid()))
		{
			return;
		}

		PipelineObjectsDetailsView = FSectionHelper::CreateDetailView(/*bShowScrollBar = */false, TEXT("InterchangeImportDialog.CommonSection"));

		PipelineObjectsDetailsView->OnFinishedChangingProperties().AddLambda([this](const FPropertyChangedEvent& PropertyChangedEvent)
			{
				if (FImportDialogWithPresetPtr OwnerWidget = this->OwnerWidgetWeakPtr.Pin())
				{
					OwnerWidget->OnPresetModified();
				}
			});

		// The dialog puts this section and the translator section in one scrolling area, so the section brings no
		// scroll box of its own: the two sets of categories read as a single list under a single scroll bar.
		ChildSlot
		[
			PipelineObjectsDetailsView.ToSharedRef()
		];

		UpdateDetailView();
	}

	void SInterchangeImportDialogCommonSection::SetPresetAsset(UInterchangeImportPresetAsset* NewPresetAsset)
	{
		if (!NewPresetAsset || !OwnerWidgetWeakPtr.IsValid())
		{
			return;
		}

		SImportDialogSectionBase::SetPresetAsset(NewPresetAsset);

		UpdateDetailView();
	}

	void SInterchangeImportDialogCommonSection::SetSearchText(const FText& InSearchText)
	{
		SearchText = InSearchText;

		if (PipelineObjectsDetailsView.IsValid())
		{
			PipelineObjectsDetailsView->SetSearchText(SearchText);
		}
	}

	void SInterchangeImportDialogCommonSection::UpdateDetailView()
	{
		if (!PipelineObjectsDetailsView.IsValid())
		{
			return;
		}

		UInterchangeImportDialogPipelines* PipelineContainer = GetPipelineContainer();
		if (!PipelineContainer || PipelineContainer->Pipelines.IsEmpty())
		{
			PipelineObjectsDetailsView->SetObject(nullptr, /* bForceRefresh=*/true);
			return;
		}

		// Customize the container, since that is the object this view edits. Registering here is per instance,
		// so the customization returned by MakeInstance() takes the place of the container's registered class layout
		PipelineObjectsDetailsView->RegisterInstancedCustomPropertyLayout(UInterchangeImportDialogPipelines::StaticClass(),
			FOnGetDetailCustomizationInstance::CreateLambda([this]() -> TSharedRef<IDetailCustomization>
				{
					return this->MakeInstance();
				}));

		PipelineObjectsDetailsView->SetObject(PipelineContainer, /* bForceRefresh=*/true);

		if (!SearchText.IsEmpty())
		{
			PipelineObjectsDetailsView->SetSearchText(SearchText);
		}
	}
}
