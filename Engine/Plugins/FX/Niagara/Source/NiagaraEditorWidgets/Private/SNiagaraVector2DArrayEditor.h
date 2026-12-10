// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "SNiagaraPoint2DCanvas.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class IPropertyHandle;
class UNiagaraDataInterfaceArrayFloat2;

class SNiagaraVector2DArrayEditor : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraVector2DArrayEditor) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UNiagaraDataInterfaceArrayFloat2>, DataInterface)
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, ValuesHandle)
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, OriginHandle)
		SLATE_ARGUMENT(TSharedPtr<IPropertyHandle>, ExtentsHandle)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

private:
	UNiagaraDataInterfaceArrayFloat2* GetDataInterface() const;

	ENiagaraPoint2DCanvasShape GetCanvasShape() const;
	int32 GetValueCount() const;
	FVector2f GetValue(int32 Index) const;
	void SetValue(int32 Index, const FVector2f& NewValue);
	void InsertValue(int32 Index, const FVector2f& Value);
	void RemoveValue(int32 Index);

	int32 GetSelectedValue() const;
	void SetSelectedValue(int32 Index);
	bool HasValues() const;
	bool CanFitValues() const;

	FVector2f GetViewOrigin() const;
	FVector2f GetViewExtents() const;
	void SetViewComponent(const TSharedPtr<IPropertyHandle>& Handle, const FVector2D& CurrentValue, int32 Axis, float NewValue, bool bClampToZero);

	FReply OnFitView();
	FReply OnFitValues();

	void NotifyPreChange();
	void NotifyPostChange(EPropertyChangeType::Type ChangeType);
	void NotifyFinished();

	TWeakObjectPtr<UNiagaraDataInterfaceArrayFloat2> WeakDataInterface;
	TSharedPtr<IPropertyHandle> ValuesHandle;
	TSharedPtr<IPropertyHandle> OriginHandle;
	TSharedPtr<IPropertyHandle> ExtentsHandle;
	TSharedPtr<SNiagaraPoint2DCanvas> PointCanvas;

	int32 SelectedValue = INDEX_NONE;
};
