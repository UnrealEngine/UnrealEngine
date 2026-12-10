// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Customizations/MathStructProxyCustomizations.h"
#include "SpatialMath/Rotation.h"

class FVerseTransformStructCustomization
	: public FMatrixStructCustomization<FTransform::FReal>
{
public:

	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	FVerseTransformStructCustomization();

protected:

	virtual void CustomizeHeader(TSharedRef<class IPropertyHandle> PropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils) override;
	virtual void CustomizeChildren(TSharedRef<class IPropertyHandle> PropertyHandle, class IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils) override;

	virtual bool CacheValues(TWeakPtr<IPropertyHandle> PropertyHandleWeak) const override;
	virtual bool FlushValues(TWeakPtr<IPropertyHandle> PropertyHandleWeak) const override;

private:

	static const FName TranslationPropertyName;
	static const FName RotationPropertyName;
	static const FName ScalePropertyName;

	bool CacheTranslation(TSharedRef<IPropertyHandle> PropertyHandle) const;
	bool CacheRotation(TSharedRef<IPropertyHandle> PropertyHandle) const;
	bool CacheScale(TSharedRef<IPropertyHandle> PropertyHandle) const;

	void OnCopy(FTransformField::Type Type, TWeakPtr<IPropertyHandle> PropertyHandlePtr);
	void OnPaste(FTransformField::Type Type, TWeakPtr<IPropertyHandle> PropertyHandlePtr);

	void OnCopyTransform(TWeakPtr<IPropertyHandle> PropertyHandlePtr);
	void OnPasteTransform(TWeakPtr<IPropertyHandle> PropertyHandlePtr);

	template<typename NumericType>
	void SetPropertyValue(NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr, FTransformField::Type PropertyType, EAxisList::Type Axis);

	template<typename ProxyType, typename NumericType>
	TOptional<NumericType> OnGetValue(TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef<TProxyProperty<ProxyType, NumericType>> ProxyValue) const;

	template<typename NumericType>
	void OnValueChanged(NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr, FTransformField::Type PropertyType, EAxisList::Type Axis);

	template<typename NumericType>
	void OnValueCommitted(NumericType NewValue, ETextCommit::Type CommitType, TWeakPtr<IPropertyHandle> WeakHandlePtr, FTransformField::Type PropertyType, EAxisList::Type Axis);

	void OnBeginSliderMovement(FTransformField::Type PropertyType);

	template<typename NumericType>
	void OnEndSliderMovement(NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr, FTransformField::Type PropertyType, EAxisList::Type Axis);

	const FSlateBrush* GetPreserveScaleRatioImage() const;
	ECheckBoxState IsPreserveScaleRatioChecked() const;
	void OnPreserveScaleRatioToggled(ECheckBoxState NewState);

	bool bPreserveScaleRatio;
	FVector SliderScaleRatio;

	/** After FlushValues writes a rotation, post-change processing may modify the quaternion.
	 *  We capture the rotation on the first CacheRotation call after the write.
	 *  Subsequent calls compare its quat and authored Euler: if both match, we keep the cached euler.
	 *  If either differs, an external change occurred and we re-derive. */
	mutable TOptional<FVRotation> ExpectedRotation;
	mutable bool bRotationJustFlushed = false;

	/** Set during the final commit of a slider drag so FlushValues reuses the cached euler values.
	 *  The transaction end itself only happens when bIsUsingSlider is false. */
	bool bUseCachedEulerForFinalFlush = false;
};
