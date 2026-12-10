// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeImportDialogPipelinesCustomization.h"

#include "InterchangeImportDialogUtils.h"
#include "InterchangeImportDialogWithPreset.h"

#include "InterchangePipelineBase.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailPropertyRow.h"
#include "PropertyHandle.h"
#include "UObject/UnrealType.h"

TSharedRef<IDetailCustomization> FInterchangeImportDialogPipelinesCustomization::MakeInstance()
{
	return MakeShared<FInterchangeImportDialogPipelinesCustomization>();
}

void FInterchangeImportDialogPipelinesCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TSharedRef<IPropertyHandle> PipelinesHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UInterchangeImportDialogPipelines, Pipelines));
	DetailBuilder.HideProperty(PipelinesHandle);

	TArray<TWeakObjectPtr<UObject>> EditingObjects;
	DetailBuilder.GetObjectsBeingCustomized(EditingObjects);

	TSet<const UObject*> VisitedPipelines;

	// The pipelines are not the object this details view is customizing (the container is), so their
	// properties have to be added as external objects.
	auto AddPipelineProperty = [&DetailBuilder](UObject& Owner, const FProperty& Property, FName CategoryName)
	{
		const TArray<UObject*> OwnerAsArray{ &Owner };
		IDetailPropertyRow* PropertyRow = DetailBuilder.EditCategory(CategoryName).AddExternalObjectProperty(OwnerAsArray, Property.GetFName());
		if (PropertyRow && UE::Interchange::ImportDialog::FSectionHelper::IsPipelinePropertyLocked(Owner, Property))
		{
			UE::Interchange::ImportDialog::FSectionHelper::LockPropertyRow(*PropertyRow);
		}
	};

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
			UE::Interchange::ImportDialog::FSectionHelper::ForEachPipelineProperty(Pipeline, VisitedPipelines,
				[&AddPipelineProperty, bIsReimportContext](UObject& Owner, const FProperty& Property, const FName& CategoryName)
				{
					if (UE::Interchange::ImportDialog::FSectionHelper::IsPipelinePropertyVisible(Owner, Property, bIsReimportContext))
					{
						AddPipelineProperty(Owner, Property, CategoryName);
					}
				});
		}
	}
}
