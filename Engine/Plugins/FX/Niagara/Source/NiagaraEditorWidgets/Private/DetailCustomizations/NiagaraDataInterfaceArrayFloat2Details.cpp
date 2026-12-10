// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DetailCustomizations/NiagaraDataInterfaceArrayFloat2Details.h"

#include "NiagaraDataInterfaceArrayFloat.h"
#include "SNiagaraVector2DArrayEditor.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "NiagaraDataInterfaceArrayFloat2Details"

TSharedRef<IDetailCustomization> FNiagaraDataInterfaceArrayFloat2Details::MakeInstance()
{
	return MakeShared<FNiagaraDataInterfaceArrayFloat2Details>();
}

void FNiagaraDataInterfaceArrayFloat2Details::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	FNiagaraDataInterfaceDetailsBase::CustomizeDetails(DetailBuilder);

	TArray<TWeakObjectPtr<UObject>> ObjectsBeingCustomized;
	DetailBuilder.GetObjectsBeingCustomized(ObjectsBeingCustomized);
	if (ObjectsBeingCustomized.Num() != 1)
	{
		return;
	}

	UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = Cast<UNiagaraDataInterfaceArrayFloat2>(ObjectsBeingCustomized[0].Get());
	if (ArrayDataInterface == nullptr)
	{
		return;
	}
	WeakDataInterface = ArrayDataInterface;

	TSharedRef<IPropertyHandle> ValuesHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraDataInterfaceArrayFloat2, FloatData), UNiagaraDataInterfaceArrayFloat2::StaticClass());
	if (!ValuesHandle->IsValidHandle())
	{
		return;
	}

	// Surfaced on the canvas toolbar instead, where they read next to the plot they frame.
	TSharedRef<IPropertyHandle> OriginHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraDataInterfaceArrayFloat2, CanvasOrigin), UNiagaraDataInterfaceArrayFloat2::StaticClass());
	TSharedRef<IPropertyHandle> ExtentsHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UNiagaraDataInterfaceArrayFloat2, CanvasExtents), UNiagaraDataInterfaceArrayFloat2::StaticClass());
	if (OriginHandle->IsValidHandle())
	{
		OriginHandle->MarkHiddenByCustomization();
	}
	if (ExtentsHandle->IsValidHandle())
	{
		ExtentsHandle->MarkHiddenByCustomization();
	}

	IDetailCategoryBuilder& ArrayCategory = DetailBuilder.EditCategory("Array");
	ArrayCategory.AddCustomRow(LOCTEXT("CanvasFilterText", "Canvas"))
		.Visibility(TAttribute<EVisibility>::CreateSP(this, &FNiagaraDataInterfaceArrayFloat2Details::GetCanvasVisibility))
		.WholeRowContent()
		[
			SNew(SNiagaraVector2DArrayEditor)
			.DataInterface(ArrayDataInterface)
			.ValuesHandle(ValuesHandle)
			.OriginHandle(OriginHandle)
			.ExtentsHandle(ExtentsHandle)
		];
}

EVisibility FNiagaraDataInterfaceArrayFloat2Details::GetCanvasVisibility() const
{
	const UNiagaraDataInterfaceArrayFloat2* ArrayDataInterface = WeakDataInterface.Get();
	const bool bShowCanvas = ArrayDataInterface != nullptr && ArrayDataInterface->EditMode != ENiagaraVector2DArrayEditMode::List;
	return bShowCanvas ? EVisibility::Visible : EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
