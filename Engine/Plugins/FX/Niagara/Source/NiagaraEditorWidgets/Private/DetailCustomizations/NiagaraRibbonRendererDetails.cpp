// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraRibbonRendererDetails.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "DetailWidgetRow.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyHandle.h"
#include "Widgets/Layout/SExpandableArea.h"

#include "NiagaraRibbonRendererProperties.h"
#include "SNiagaraRibbonShapeEditor.h"

#define LOCTEXT_NAMESPACE "NiagaraRibbonRendererDetails"

TSharedRef<IDetailCustomization> FNiagaraRibbonRendererDetails::MakeInstance()
{
	return MakeShared<FNiagaraRibbonRendererDetails>();
}

void FNiagaraRibbonRendererDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	static const FName OrderedCategories[] =
	{
		FName("Ribbon Rendering"),
		FName("Ribbon Shape"),
		FName("Ribbon Tessellation"),
		FName("Sorting"),
		FName("Visibility"),
	};

	static const FName CollapsedCategories[] =
	{
		FName("Bindings"),
		FName("Rendering"),
		FName("Scalability"),
	};

	SetupCategories(DetailBuilder, MakeArrayView(OrderedCategories), MakeArrayView(CollapsedCategories));

#if WITH_EDITORONLY_DATA
	const TArray<TWeakObjectPtr<UObject>>& Selected = DetailBuilder.GetSelectedObjects();
	if (Selected.Num() == 1)
	{
		if (UNiagaraRibbonRendererProperties* RendererProperties = Cast<UNiagaraRibbonRendererProperties>(Selected[0].Get()))
		{
			const FName NAME_CustomVertices				= GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, CustomVertices);
			const FName NAME_CustomShapeClosed			= GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, bCustomShapeClosed);
			const FName NAME_AutoGenerateCustomTextureV	= GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, bAutoGenerateCustomTextureV);
			const FName NAME_AutoGenerateCustomNormals	= GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, bAutoGenerateCustomNormals);

			IDetailCategoryBuilder& ShapeCategory = DetailBuilder.EditCategory(FName("Ribbon Shape"));

			TArray<TSharedRef<IPropertyHandle>> ShapeProperties;
			ShapeCategory.GetDefaultProperties(ShapeProperties);

			for (const TSharedRef<IPropertyHandle>& PropertyHandle : ShapeProperties)
			{
				const FName PropertyName = PropertyHandle->GetProperty() ? PropertyHandle->GetProperty()->GetFName() : NAME_None;
				if (PropertyName == NAME_CustomShapeClosed || PropertyName == NAME_AutoGenerateCustomTextureV || PropertyName == NAME_AutoGenerateCustomNormals)
				{
					DetailBuilder.HideProperty(PropertyHandle);
				}
				else if (PropertyName == NAME_CustomVertices)
				{
					TSharedRef<IPropertyHandle> ShapeClosedHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, bCustomShapeClosed));
					TSharedRef<IPropertyHandle> AutoGenerateVHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, bAutoGenerateCustomTextureV));
					TSharedRef<IPropertyHandle> AutoGenerateNormalsHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraRibbonRendererProperties, bAutoGenerateCustomNormals));

					ShapeCategory.AddProperty(PropertyHandle)
						.Visibility(TAttribute<EVisibility>::CreateLambda([PropertyHandle]() { return PropertyHandle->IsEditable() ? EVisibility::Visible : EVisibility::Collapsed; }))
						.CustomWidget(/*bShowChildren=*/false)
						.WholeRowContent()
						[
							SNew(SNiagaraRibbonShapeEditor)
								.Properties(RendererProperties)
								.CustomVerticesHandle(PropertyHandle)
								.ShapeClosedHandle(ShapeClosedHandle)
								.AutoGenerateVHandle(AutoGenerateVHandle)
								.AutoGenerateNormalsHandle(AutoGenerateNormalsHandle)
						];
				}
				else
				{
					ShapeCategory.AddProperty(PropertyHandle);
				}
			}
		}
	}
#endif
}

#undef LOCTEXT_NAMESPACE
