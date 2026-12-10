// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Customizations/MathStructProxyCustomizations.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

class FSpatialVectorPropertyTypeIdentifier : public IPropertyTypeIdentifier
{
public:
	FSpatialVectorPropertyTypeIdentifier() = default;
	virtual bool IsPropertyTypeCustomized(const IPropertyHandle& PropertyHandle) const override;
};

/**
 * Drop in replacement for FVector customization which supports swizzing and coordinate system changes to LUF
 * Currently only supports FVector
 */
class FSpatialVectorCustomization final
	: public FMathStructProxyCustomization
{
private:
	struct FPrivateToken { explicit FPrivateToken() = default; };
public:

	/** @return A new instance of this class */
	template<typename T>
	static TSharedRef<IPropertyTypeCustomization> MakeInstance();

	FSpatialVectorCustomization(FPrivateToken);

private:

	virtual void MakeHeaderRow(TSharedRef<class IPropertyHandle>& InStructPropertyHandle, FDetailWidgetRow& Row) override;

	void OnCopy();

	void OnPaste();

	/** IPropertyTypeCustomization interface */
	virtual void CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder, IPropertyTypeCustomizationUtils& StructCustomizationUtils) override;

	/** FMathStructCustomization interface */
	virtual void GetSortedChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, TArray<TSharedRef<IPropertyHandle>>& OutChildren) override;
	
	virtual bool CacheValues(TWeakPtr<IPropertyHandle> WeakHandlePtr) const override;
	virtual bool FlushValues(TWeakPtr<IPropertyHandle> WeakHandlePtr) const override;

	// Given the handle of the property, finds the display index for the component
	// Can be used to index into DisplayValuesProxyComponents and ComponentDisplayParams
	int32 FindDisplayComponentIndex(const TWeakPtr<IPropertyHandle>& HandlePtr) const;
	
private:

	using NumericType = FVector::FReal;
	constexpr static int32 NumComponents = 3;
	// Container for display values
	// Array used over FVector to avoid confusion with X, Y and Z
	using FDisplayValueContainer = TStaticArray<FVector::FReal, NumComponents>;
	
	// Convert from the underlying value to the display value
	NumericType FromUnderlying(NumericType UnderlyingValue, const TSharedPtr<IPropertyHandle>& PropertyHandle) const;

	// Convert from the display value to the underlying value
	NumericType FromDisplayValue(NumericType DisplayValue, const TSharedPtr<IPropertyHandle>& PropertyHandle) const;

	// True if the struct property this customization is attached to is tagged meta=(SpatialScale).
	bool IsScaleProperty() const;

protected:
	virtual TSharedRef<SWidget>	MakeChildWidget(TSharedRef<IPropertyHandle>& StructurePropertyHandle, TSharedRef<IPropertyHandle>& PropertyHandle) override;

private:

	struct FComponentDisplayParams
	{
		EAxisList::Type Axis;
	};
	
	// Cached values that are used to display values to UI
	// Not using FVector to avoid confusion with X, Y and Z
	
	using ProxyValue = TProxyValue<FDisplayValueContainer>;
	using ProxyComponent = TProxyProperty<FDisplayValueContainer, NumericType >;

	// To look up indicies of DisplayValuesProxyComponents and ComponentDisplayParams
	mutable TStaticArray<TWeakPtr<IPropertyHandle>, NumComponents> PropertyHandles;
	mutable TWeakPtr<IPropertyHandle> StructurePropertyHandle;

	// Cached value for display purposes
	mutable TSharedPtr< ProxyValue > DisplayValues;
	// Components of the cached values - used to interface with underlying MathStructProxyCustomization
	mutable TStaticArray<TSharedPtr<ProxyComponent>, NumComponents> DisplayValuesComponents;
	// Metadata for each component
	mutable TStaticArray<FComponentDisplayParams, NumComponents> ComponentDisplayParams;
	
	// Used for initialization of ProxyValue
	// ProxyValue will hold mutable reference so this is preferable to using a global
	FDisplayValueContainer DummyValue;
};

template <typename T>
TSharedRef<IPropertyTypeCustomization> FSpatialVectorCustomization::MakeInstance()
{
	static_assert(std::is_same_v<T, FVector>, "FSpatialVectorCustomization can only be used for FVector at this time");
	return MakeShared<FSpatialVectorCustomization>(FPrivateToken());
}
