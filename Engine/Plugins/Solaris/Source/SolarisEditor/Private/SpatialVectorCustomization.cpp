// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SpatialVectorCustomization.h"
#include "Algo/ForEach.h"
#include "Containers/StaticArray.h"
#include "Customizations/VerseLiteralClipboard.h"
#include "DetailWidgetRow.h"
#include "Framework/Commands/UIAction.h"
#include "HAL/PlatformApplicationMisc.h"
#include "PropertyHandle.h"
#include "UObject/PropertyPortFlags.h"
#include "Editor.h"
#include "IPropertyTypeCustomization.h"
#include "Editor/EditorEngine.h"
#include "IPropertyUtilities.h"
#include "Misc/AxisDisplayInfo.h"
#include "Math/Axis.h"
#include "UObject/OverridableManager.h"
#include "Widgets/Input/SNumericEntryBox.h"

bool FSpatialVectorPropertyTypeIdentifier::IsPropertyTypeCustomized(const IPropertyHandle& PropertyHandle) const
{
	return PropertyHandle.HasMetaData(TEXT("Spatial")) || PropertyHandle.HasMetaData(TEXT("SpatialScale"));
}

FSpatialVectorCustomization::FSpatialVectorCustomization(FPrivateToken)
{
	DummyValue = {0.0, 0.0, 0.0};
	DisplayValues = MakeShared<ProxyValue>(DummyValue);
	for (int32 Index = 0; Index < DisplayValuesComponents.Num(); Index++)
	{
		DisplayValuesComponents[Index] = MakeShared<ProxyComponent>(DisplayValues.ToSharedRef(), DisplayValues->Get()[Index]);
	}
}

void FSpatialVectorCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> StructPropertyHandle, IDetailChildrenBuilder& StructBuilder,
                                                            IPropertyTypeCustomizationUtils& StructCustomizationUtils)
{
	FMathStructProxyCustomization::CustomizeChildren(StructPropertyHandle, StructBuilder, StructCustomizationUtils);
}

void FSpatialVectorCustomization::GetSortedChildren(TSharedRef<IPropertyHandle> StructPropertyHandle,
	TArray<TSharedRef<IPropertyHandle>>& OutChildren)
{
	// 
	struct FComponentSetupParams
	{
		FName PropertyName;
		EAxisList::Type Axis;
		int32 DisplayIndex;
	};
	const TStaticArray<FComponentSetupParams, NumComponents> ComponentData = []()
	{
		const bool bUsingLuf = AxisDisplayInfo::GetAxisDisplayCoordinateSystem() == EAxisList::LeftUpForward;
		TStaticArray<FComponentSetupParams, NumComponents> Properties;

		// TODO: There is some clever way to get the reverse map of AxisDisplayInfo::GetTransformAxisSwizzle
		// to avoid the hardcoded values in DisplayIndex
		Properties[0].PropertyName = FName("X");
		Properties[0].Axis = bUsingLuf ? EAxisList::Forward : EAxisList::X;
		Properties[0].DisplayIndex = bUsingLuf ? 2 : 0;

		Properties[1].PropertyName = FName("Y");
		Properties[1].Axis = bUsingLuf ? EAxisList::Left : EAxisList::Y;
		Properties[1].DisplayIndex = bUsingLuf ? 0 : 1;

		Properties[2].PropertyName = FName("Z");
		Properties[2].Axis = bUsingLuf ? EAxisList::Up : EAxisList::Z;
		Properties[2].DisplayIndex = bUsingLuf ? 1 : 2;

		return Properties;
	}();

	auto FindSetupParams = [](const FName& PropertyName, const TStaticArray<FComponentSetupParams, NumComponents>& ComponentProperties) -> const FComponentSetupParams*
	{
		return Algo::FindByPredicate(ComponentProperties, [PropertyName](const FComponentSetupParams& Property) { return Property.PropertyName == PropertyName; });
	};

	TStaticArray<TSharedPtr<IPropertyHandle>, NumComponents> VectorChildren;

	uint32 NumChildren;
	StructPropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		TSharedRef<IPropertyHandle> ChildHandle = StructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef();
		const FName PropertyName = ChildHandle->GetProperty()->GetFName();

		const FComponentSetupParams* SetupParams = FindSetupParams(PropertyName, ComponentData);
		if (ensureMsgf(SetupParams, TEXT("Could not find params for parameter named '%s'"), *PropertyName.ToString()))
		{
			ChildHandle->SetPropertyDisplayName(AxisDisplayInfo::GetAxisDisplayName(SetupParams->Axis));
			ChildHandle->SetToolTipText(AxisDisplayInfo::GetAxisToolTip(SetupParams->Axis));

			VectorChildren[SetupParams->DisplayIndex] = ChildHandle;
		}
	}

	for (int32 Index = 0; Index < VectorChildren.Num(); ++Index)
	{
		if (ensureMsgf(VectorChildren[Index] != nullptr, TEXT("Did not find required property for vector struct customization")))
		{
			FName PropertyName = VectorChildren[Index]->GetProperty()->GetFName();
			const FComponentSetupParams* SetupParams = FindSetupParams(PropertyName, ComponentData);
			ComponentDisplayParams[OutChildren.Num()] = FComponentDisplayParams
			{
				.Axis = SetupParams->Axis,
			};
			PropertyHandles[OutChildren.Num()] = VectorChildren[Index];
			OutChildren.Add(VectorChildren[Index].ToSharedRef());
		}
	}

	StructurePropertyHandle = StructPropertyHandle;
}

bool FSpatialVectorCustomization::CacheValues(TWeakPtr<IPropertyHandle> PropertyHandleWeak) const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandleWeak.Pin();

	if (!PropertyHandle.IsValid())
	{
		return false;
	}

	// Access the underlying data for the vector's properties
	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	// Keep a cache of the first underlying value
	// The following will check
	bool bIsEqual = true;
	const NumericType* FirstUnderlyingValue = nullptr;
	for(void* RawDataPtr : RawData)
	{
		const NumericType* UnderlyingValue = reinterpret_cast<const NumericType*>(RawDataPtr);
		if (UnderlyingValue == nullptr)
		{
			return false;
		}
		if (FirstUnderlyingValue)
		{
			if (!FMath::IsNearlyEqual(*UnderlyingValue, *FirstUnderlyingValue, UE_KINDA_SMALL_NUMBER))
			{
				bIsEqual = false;
			}
			break;
		}
		else
		{
			FirstUnderlyingValue = UnderlyingValue;
		}
	}

	if (!bIsEqual)
	{
		return false;
	}

	if (FirstUnderlyingValue)
	{
		// Convert from underlying value to display value if needed
		NumericType NewDisplayValue = FromUnderlying(*FirstUnderlyingValue, PropertyHandle);
		
		int32 DisplayComponentIndex = FindDisplayComponentIndex(PropertyHandle);
		DisplayValuesComponents[DisplayComponentIndex]->Set(NewDisplayValue);
		return true;
	}
	
	return false;
}

bool FSpatialVectorCustomization::FlushValues(TWeakPtr<IPropertyHandle> PropertyHandleWeak) const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandleWeak.Pin();

	if (!PropertyHandle.IsValid())
	{
		return false;
	}

	if (!DisplayValues->IsSet())
	{
		// No new values set - don't flush back to data
		return true;
	}

	int32 DisplayComponentIndex = FindDisplayComponentIndex(PropertyHandle);

	if (DisplayComponentIndex == INDEX_NONE)
	{
		return false;
	}
	
	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	if (RawData.IsEmpty())
	{
		return false;
	}

	// Convert display values to the underlying representation
	// Note not taking the DisplayValuesComponents directly for this reason
	//const FDisplayValueContainer NewValueVector = FromDisplayValue();
	const NumericType NewValue = DisplayValues->Get().operator[](DisplayComponentIndex);
	
	bool bValueChanged = false;
	// Check that all properties are valid and that the new value sufficiently differs from the previous one
	for(void* RawDataPtr : RawData)
	{
		const NumericType* UnderlyingValue = reinterpret_cast<NumericType*>(RawDataPtr);
		if (UnderlyingValue == nullptr)
		{
			return false;
		}
		
		if (!FMath::IsNearlyEqual(NewValue, *UnderlyingValue, UE_KINDA_SMALL_NUMBER))
		{
			bValueChanged = true;
			break;
		}
	}

	if (!bValueChanged)
	{
		return true;
	}
	
	if (!bIsUsingSlider)
	{
		GEditor->BeginTransaction(FText::Format(NSLOCTEXT("FVectorStructProxyCustomization", "SetPropertyValue", "Set {0}"), PropertyHandle->GetPropertyDisplayName()));
	}
	PropertyHandle->NotifyPreChange();
	
	// Set the new values
	NumericType NewUnderlyingValue = FromDisplayValue(NewValue, PropertyHandle);
	for (int32 ValueIndex = 0; ValueIndex < RawData.Num(); ValueIndex++)
	{
		NumericType* UnderlyingValue = reinterpret_cast<NumericType*>(RawData[ValueIndex]);

		// Flush the cached value that is displayed back to the underlying value
		*UnderlyingValue = NewUnderlyingValue;
	}
	
	TArray<UObject*> OuterObjects;
	PropertyHandle->GetOuterObjects(OuterObjects);
	
	PropertyHandle->NotifyPostChange(this->bIsUsingSlider ? EPropertyChangeType::Interactive : EPropertyChangeType::ValueSet);

	if (!bIsUsingSlider)
	{
		GEditor->EndTransaction();
	}

	if (PropertyUtilities.IsValid())
	{
		FPropertyChangedEvent ChangeEvent(PropertyHandle->GetProperty(), EPropertyChangeType::ValueSet, OuterObjects);
		this->PropertyUtilities->NotifyFinishedChangingProperties(ChangeEvent);
	}
	
	return true;
}

int32 FSpatialVectorCustomization::FindDisplayComponentIndex(const TWeakPtr<IPropertyHandle>& HandlePtr) const
{
	TWeakPtr<IPropertyHandle>* FoundElement = Algo::Find(PropertyHandles, HandlePtr);
	return FoundElement ? static_cast<int32>(FoundElement - PropertyHandles.GetData()) : INDEX_NONE;
}

FSpatialVectorCustomization::NumericType FSpatialVectorCustomization::FromUnderlying(
	FSpatialVectorCustomization::NumericType UnderlyingValue,
	const TSharedPtr<IPropertyHandle>& PropertyHandle) const
{
	const bool bUsingLuf = AxisDisplayInfo::GetAxisDisplayCoordinateSystem() == EAxisList::LeftUpForward;
	if (!bUsingLuf || IsScaleProperty())
	{
		return UnderlyingValue;
	}
	else
	{
		static const FName YProperty = FName("Y");

		// TODO: This could be more generic.  Instead of using hardcoded property name, it would be better
		// to pass in a transformation that gets applied to convert from underlying to display values
		FName PropertyName = PropertyHandle->GetProperty()->GetFName();
		if (PropertyName == YProperty)
		{
			// Small QOL to prevent -0.0
			if (FMath::IsNearlyEqual(UnderlyingValue, 0.0))
			{
				return 0.0;
			}
			return -1.0 * UnderlyingValue;
		}
		else
		{
			return UnderlyingValue;
		}
	}
}

FSpatialVectorCustomization::NumericType FSpatialVectorCustomization::FromDisplayValue(
	FSpatialVectorCustomization::NumericType DisplayValue,
	const TSharedPtr<IPropertyHandle>& PropertyHandle) const
{
	const bool bUsingLuf = AxisDisplayInfo::GetAxisDisplayCoordinateSystem() == EAxisList::LeftUpForward;
	if (!bUsingLuf || IsScaleProperty())
	{
		return DisplayValue;
	}
	else
	{
		// TODO: This could be more generic.  Instead of using hardcoded property name, it would be better
		// to pass in a transformation that gets applied to convert from underlying to display values
		static const FName YProperty = FName("Y");
		FName PropertyName = PropertyHandle->GetProperty()->GetFName();
		if (PropertyName ==YProperty)
		{
			// Small QOL to prevent -0.0
			if (FMath::IsNearlyEqual(DisplayValue, 0.0))
			{
				return 0.0;
			}
			return -1.0 * DisplayValue;
		}
		else
		{
			return DisplayValue;
		}
	}
}

bool FSpatialVectorCustomization::IsScaleProperty() const
{
	const TSharedPtr<IPropertyHandle> StructHandle = StructurePropertyHandle.Pin();
	return StructHandle.IsValid() && StructHandle->HasMetaData(TEXT("SpatialScale"));
}

TSharedRef<SWidget> FSpatialVectorCustomization::MakeChildWidget(
	TSharedRef<IPropertyHandle>& InStructurePropertyHandle, TSharedRef<IPropertyHandle>& PropertyHandle)
{
	int32 Index = FindDisplayComponentIndex(PropertyHandle);

	if (Index == INDEX_NONE)
	{
		return SNullWidget::NullWidget;
	}

	TSharedRef<TProxyProperty<FDisplayValueContainer, NumericType>> ComponentProxyRef = DisplayValuesComponents[Index].ToSharedRef();

	constexpr bool bRotationInDegrees = false;
	return FMathStructProxyCustomization::MakeNumericProxyWidget<FDisplayValueContainer, NumericType>(
		PropertyHandle,
		ComponentProxyRef,
		PropertyHandle->GetToolTipText(),
		bRotationInDegrees,
		AxisDisplayInfo::GetAxisColor(ComponentDisplayParams[Index].Axis));
}

void FSpatialVectorCustomization::MakeHeaderRow(TSharedRef<class IPropertyHandle>& InStructPropertyHandle, FDetailWidgetRow& Row)
{
	// Skip the FMathStructProxyCustomization, it is overloaded and empty
	FMathStructCustomization::MakeHeaderRow(InStructPropertyHandle, Row);

	Row.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FSpatialVectorCustomization::OnCopy)));
	Row.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FSpatialVectorCustomization::OnPaste)));
}

void FSpatialVectorCustomization::OnCopy()
{
	TSharedPtr<IPropertyHandle> Handle = StructurePropertyHandle.Pin();
	if (!Handle.IsValid())
	{
		return;
	}

	FString Value;
	if (Handle->GetValueAsFormattedString(Value, PPF_Copy) == FPropertyAccess::Success)
	{
		FPlatformApplicationMisc::ClipboardCopy(*Value);
	}
}

void FSpatialVectorCustomization::OnPaste()
{
	TSharedPtr<IPropertyHandle> Handle = StructurePropertyHandle.Pin();
	if (!Handle.IsValid())
	{
		return;
	}

	FString Pasted;
	FPlatformApplicationMisc::ClipboardPaste(Pasted);
	if (Pasted.IsEmpty())
	{
		return;
	}

	double Left = 0.0, Up = 0.0, Forward = 0.0;
	if (VerseLiteralClipboard::TryParseVector3(Pasted, Left, Up, Forward))
	{
		const FVector Value = VerseLiteralClipboard::MakeEngineVectorFromLUF<FVector::FReal>(Left, Up, Forward, /*bFlipY=*/!IsScaleProperty());
		Handle->SetValueFromFormattedString(FString::Printf(TEXT("(X=%s,Y=%s,Z=%s)"), *LexToString(Value.X), *LexToString(Value.Y), *LexToString(Value.Z)));
	}
	else
	{
		Handle->SetValueFromFormattedString(Pasted);
	}
}
