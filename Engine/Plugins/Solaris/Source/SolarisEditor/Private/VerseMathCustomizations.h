// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Customizations/MathStructProxyCustomizations.h"
#include "Math/Quat.h"
#include "Misc/Optional.h"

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

	void OnCopy( TWeakPtr<IPropertyHandle> WeakHandlePtr );
	void OnPaste( TWeakPtr<IPropertyHandle> WeakHandlePtr );

	void PasteText( const FString& InText, TWeakPtr<IPropertyHandle> WeakHandlePtr );

	void FlushEulerDegrees( NumericType Left, NumericType Up, NumericType Forward, TWeakPtr<IPropertyHandle> WeakHandlePtr );
	void FlushQuaternion( const FQuat& Quaternion, TWeakPtr<IPropertyHandle> WeakHandlePtr );

	/** Cached rotation values */
	mutable TSharedRef< TProxyValue<ProxyType> > CachedRotation;
	mutable TSharedRef< TProxyProperty<ProxyType, NumericType> > CachedRotationLeft;
	mutable TSharedRef< TProxyProperty<ProxyType, NumericType> > CachedRotationUp;
	mutable TSharedRef< TProxyProperty<ProxyType, NumericType> > CachedRotationForward;
};
