// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Customizations/MathStructProxyCustomizations.h"

class FVerseRotationStructProxyCustomization
	: public FMathStructProxyCustomization
{
public:

	/** @return A new instance of this class */
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

protected:

	using NumericType = double;
	struct FEulerAngles
	{
		NumericType Left;
		NumericType Up;
		NumericType Forward;
	};
	using ProxyType = FEulerAngles;

	FVerseRotationStructProxyCustomization();
	
	virtual void MakeHeaderRow(TSharedRef<class IPropertyHandle>& InStructPropertyHandle, FDetailWidgetRow& Row) override;
	FIntVector4 GetSwizzle() const;
	TOptional<FQuat::FReal> GetValue(TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef<TProxyProperty<ProxyType, FQuat::FReal>> ProxyValue);

	virtual bool CacheValues(TWeakPtr<IPropertyHandle> PropertyHandlePtr) const override;
	virtual bool FlushValues(TWeakPtr<IPropertyHandle> PropertyHandlePtr) const override;

private:
	
	void OnValueCommitted( NumericType NewValue, ETextCommit::Type CommitType, TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef< TProxyProperty<ProxyType, NumericType> > ProxyValue );
	void OnValueChanged( NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef< TProxyProperty<ProxyType, NumericType> > ProxyValue );
	
	TOptional<NumericType> OnGetValue( TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef< TProxyProperty<ProxyType, NumericType> > ProxyValue ) const;

	void OnBeginSliderMovement();
	
	void OnEndSliderMovement( NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef< TProxyProperty<ProxyType, NumericType> > ProxyValue );

	
	/** Cached rotation values */
	mutable TSharedRef< TProxyValue<ProxyType> > CachedRotation;
	mutable TSharedRef< TProxyProperty<ProxyType, NumericType> > CachedRotationLeft;
	mutable TSharedRef< TProxyProperty<ProxyType, NumericType> > CachedRotationUp;
	mutable TSharedRef< TProxyProperty<ProxyType, NumericType> > CachedRotationForward;
};
