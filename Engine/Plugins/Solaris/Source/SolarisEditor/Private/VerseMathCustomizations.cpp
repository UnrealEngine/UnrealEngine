// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseMathCustomizations.h"

#include "Customizations/VerseLiteralClipboard.h"
#include "DetailLayoutBuilder.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IPropertyUtilities.h"
#include "Misc/AxisDisplayInfo.h"
#include "UObject/OverridableManager.h"

#define LOCTEXT_NAMESPACE "VerseRotationStructCustomization"

namespace VerseMathCustomization::Private
{
	/**
	 * Workaround for SNumericEntryBox's implementation of ignoring the IndcateNearlyInteger
	 * on the NumericInterface::Tick.  If GetIndicateNearlyInteger() returns false, SNumericEntryBox
	 * will set it to true if not in game layer
	 */
	struct FRoundedNumericTypeInterface : public TDefaultNumericTypeInterface<double>
	{
		virtual FString ToString(const double& Value) const override
		{
			constexpr bool bForcedIndicateNearlyInteger = false;
			const FNumberFormattingOptions NumberFormattingOptions = FNumberFormattingOptions()
				.SetUseGrouping(false)
				.SetMinimumFractionalDigits(MinFractionalDigits)
				.SetMaximumFractionalDigits(FMath::Max(MaxFractionalDigits, MinFractionalDigits))
				.SetIndicateNearlyInteger(bForcedIndicateNearlyInteger);
			return FastDecimalFormat::NumberToString(Value, ExpressionParser::GetLocalizedNumberFormattingRules(), NumberFormattingOptions);
		}
	};
}

TSharedRef<IPropertyTypeCustomization> FVerseRotationStructProxyCustomization::MakeInstance()
{
	return MakeShareable(new FVerseRotationStructProxyCustomization);
}

FVerseRotationStructProxyCustomization::FVerseRotationStructProxyCustomization()
	: CachedRotation(new TProxyValue<FEulerAngles>({0.0, 0.0, 0.0}))
	, CachedRotationLeft(new TProxyProperty(CachedRotation, CachedRotation->Get().Left))
	, CachedRotationUp(new TProxyProperty(CachedRotation, CachedRotation->Get().Up))
	, CachedRotationForward(new TProxyProperty(CachedRotation, CachedRotation->Get().Forward))
{
}

void FVerseRotationStructProxyCustomization::MakeHeaderRow(TSharedRef<class IPropertyHandle>& InStructPropertyHandle, FDetailWidgetRow& Row)
{
	constexpr int32 NumComponents = 3;

	auto MakeNumericProxyWidget = [this](
		TSharedRef<class IPropertyHandle>& InStructPropertyHandle,
		TSharedRef< TProxyProperty<ProxyType, NumericType> >& ProxyValue,
		const FText& Label,
		const FText& ToolTipText,
		const FLinearColor& LabelBackgroundColor)
	{

		const FString& RotationDeltaString = InStructPropertyHandle->GetMetaData("Delta");
		FRotator::FReal RotationDelta = 1.0;
		if (!RotationDeltaString.IsEmpty())
		{
			TTypeFromString<FRotator::FReal>::FromString(RotationDelta, *RotationDeltaString);
		}

		const FString& RotationMinString = InStructPropertyHandle->GetMetaData("UIMin");
		TOptional<FRotator::FReal> RotationMin;
		if (!RotationMinString.IsEmpty())
		{
			FRotator::FReal OutRotationMin;
			TTypeFromString<FRotator::FReal>::FromString(OutRotationMin, *RotationMinString);
			RotationMin = OutRotationMin;
		}

		const FString& RotationMaxString = InStructPropertyHandle->GetMetaData("UIMax");
		TOptional<FRotator::FReal> RotationMax;
		if (!RotationMaxString.IsEmpty())
		{
			FRotator::FReal OutRotationMax;
			TTypeFromString<FRotator::FReal>::FromString(OutRotationMax, *RotationMaxString);
			RotationMax = OutRotationMax;
		}

		TWeakPtr<IPropertyHandle> WeakHandlePtr = InStructPropertyHandle;
		
		return
			SNew(SNumericEntryBox<double>)
			.IsEnabled(this, &FMathStructProxyCustomization::IsValueEnabled, WeakHandlePtr)
			.Value(this, &FVerseRotationStructProxyCustomization::OnGetValue, WeakHandlePtr, ProxyValue)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.TypeInterface(MakeShared<VerseMathCustomization::Private::FRoundedNumericTypeInterface>())
			.UndeterminedString(NSLOCTEXT("PropertyEditor", "MultipleValues", "Multiple Values"))
			.OnValueCommitted(this, &FVerseRotationStructProxyCustomization::OnValueCommitted, WeakHandlePtr, ProxyValue)
			.OnValueChanged(this, &FVerseRotationStructProxyCustomization::OnValueChanged, WeakHandlePtr, ProxyValue)
			.OnBeginSliderMovement(this, &FVerseRotationStructProxyCustomization::OnBeginSliderMovement)
			.OnEndSliderMovement(this, &FVerseRotationStructProxyCustomization::OnEndSliderMovement, WeakHandlePtr, ProxyValue)
			// Only allow spin on handles with one object.  Otherwise it is not clear what value to spin
			.AllowSpin(InStructPropertyHandle->GetNumOuterObjects() == 1)
			.MinFractionalDigits(1)
			.MaxFractionalDigits(3)
			.Delta(1)
			.LinearDeltaSensitivity(1)
			.MinValue(TOptional<NumericType>())
			.MaxValue(TOptional<NumericType>())
			.MinSliderValue(TOptional<NumericType>())
			.MaxSliderValue(TOptional<NumericType>())
			.LabelPadding(FMargin(3))
			.ToolTipTextFormat(this->OnGetValueToolTipTextFormat(ToolTipText))
			.LabelLocation(SNumericEntryBox<NumericType>::ELabelLocation::Inside)
			.Label()
			[
				SNumericEntryBox<NumericType>::BuildNarrowColorLabel(LabelBackgroundColor)
			];
	};

	TStaticArray<TFunction<TSharedRef<SWidget>()>, NumComponents> ComponentConstructors = {
		[this, &InStructPropertyHandle, &MakeNumericProxyWidget]()->TSharedRef<SWidget>
		{
			return MakeNumericProxyWidget(
				InStructPropertyHandle,
				CachedRotationLeft,
				AxisDisplayInfo::GetRotationAxisNameShort(EAxisList::Left),
				AxisDisplayInfo::GetRotationAxisToolTip(EAxisList::Left),
				AxisDisplayInfo::GetAxisColor(EAxisList::Left));
		},
		[this, &InStructPropertyHandle, &MakeNumericProxyWidget]()->TSharedRef<SWidget>
		{
			return MakeNumericProxyWidget(
				InStructPropertyHandle,
				CachedRotationUp,
				AxisDisplayInfo::GetRotationAxisNameShort(EAxisList::Up),
				AxisDisplayInfo::GetRotationAxisToolTip(EAxisList::Up),
				AxisDisplayInfo::GetAxisColor(EAxisList::Up));
		},
		[this, &InStructPropertyHandle, &MakeNumericProxyWidget]()->TSharedRef<SWidget>
		{
			return MakeNumericProxyWidget(
				InStructPropertyHandle,
				CachedRotationForward,
				AxisDisplayInfo::GetRotationAxisNameShort(EAxisList::Forward),
				AxisDisplayInfo::GetRotationAxisToolTip(EAxisList::Forward),
				AxisDisplayInfo::GetAxisColor(EAxisList::Forward));
		}
	};
	const TStaticArray<FMargin, NumComponents> Paddings =
	{
		FMargin(0.0f, 2.0f, 3.0f, 2.0f),
		FMargin(0.0f, 2.0f, 3.0f, 2.0f),
		FMargin(0.0f, 2.0f, 0.0f, 2.0f)
	};

	TSharedRef<SHorizontalBox> HBox = MakeShared<SHorizontalBox>();
	for (int32 ComponentIndex = 0; ComponentIndex < NumComponents; ComponentIndex++)
	{
		TSharedRef<SWidget> Widget = SNullWidget::NullWidget;
		Widget = ComponentConstructors[ComponentIndex]();

		HBox->AddSlot()
			.Padding(Paddings[ComponentIndex])
			[
				Widget
			];
	}
	
	TWeakPtr<IPropertyHandle> WeakStructHandlePtr = InStructPropertyHandle;

	Row
	.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseRotationStructProxyCustomization::OnCopy, WeakStructHandlePtr)))
	.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseRotationStructProxyCustomization::OnPaste, WeakStructHandlePtr)))
	.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget(InStructPropertyHandle->GetPropertyDisplayName())
	]
	.ValueContent()
	.MinDesiredWidth(375.0f)
	.MaxDesiredWidth(375.0f)
	[
		HBox
	];
}

TOptional<FQuat::FReal> FVerseRotationStructProxyCustomization::GetValue(TWeakPtr<IPropertyHandle> WeakHandlePtr,
	TSharedRef<TProxyProperty<ProxyType, FQuat::FReal>> ProxyValue)
{
	if(CacheValues(WeakHandlePtr))
	{
		return ProxyValue->Get();
	}
	return TOptional<FQuat::FReal>();
}

namespace VerseRotationStructProxyCustomization::Private
{
	FQuat::FReal FlushDenormal(FQuat::FReal Val)
	{
		return FMath::IsNearlyZero(Val) ? 0.0 : Val;
	};
}

bool FVerseRotationStructProxyCustomization::CacheValues(TWeakPtr<IPropertyHandle> PropertyHandlePtr) const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();

	if (!PropertyHandle.IsValid())
	{
		return false;
	}

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	if (RawData.Num() == 1)
	{
		if (!bIsUsingSlider)
		{
			UE::Math::TQuat<FQuat::FReal>* QuatValue = reinterpret_cast<UE::Math::TQuat<FQuat::FReal>*>(RawData[0]);
			if (QuatValue != NULL)
			{
				using namespace VerseRotationStructProxyCustomization;
				const auto Euler = QuatValue->ToLUFEuler();

				this->CachedRotationLeft->Set(Private::FlushDenormal(FMath::RadiansToDegrees(Euler.Get<0>())));
				this->CachedRotationUp->Set(Private::FlushDenormal(FMath::RadiansToDegrees(Euler.Get<1>())));
				this->CachedRotationForward->Set(Private::FlushDenormal(FMath::RadiansToDegrees(Euler.Get<2>())));
				return true;
			}
		}
		return true;
	}

	return false;
}

bool FVerseRotationStructProxyCustomization::FlushValues(TWeakPtr<IPropertyHandle> PropertyHandlePtr) const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();

	if (!PropertyHandle.IsValid())
	{
		return false;
	}

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	TArray<UObject*> OuterObjects;
	PropertyHandle->GetOuterObjects(OuterObjects);

	// The object array should either be empty or the same size as the raw data array.
	check(!OuterObjects.Num() || OuterObjects.Num() == RawData.Num());

	// Persistent flag that's set when we're in the middle of an interactive change (note: assumes multiple interactive changes do not occur in parallel).
	static bool bIsInteractiveChangeInProgress = false;

	bool bNotifiedPreChange = false;
	for (int32 ValueIndex = 0; ValueIndex < RawData.Num(); ValueIndex++)
	{
		UE::Math::TQuat<FQuat::FReal>* QuatValue = reinterpret_cast<UE::Math::TQuat<FQuat::FReal>*>(RawData[ValueIndex]);
		if (QuatValue != NULL)
		{
			// In some cases the UE::Math::TQuat<FQuat::FReal> pointed to in RawData is no longer aligned to 16 bytes.
			// Make a local copy to guarantee the alignment criterions of the vector intrinsics inside UE::Math::TQuat<FQuat::FReal>::Equals
			const UE::Math::TQuat<FQuat::FReal> PreviousValue = *QuatValue;
			const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> PreviousEulerRads = PreviousValue.ToLUFEuler();

			using namespace VerseRotationStructProxyCustomization;
			TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> NewEulerRads
			{
				Private::FlushDenormal(this->CachedRotationLeft->IsSet() ? FMath::DegreesToRadians(this->CachedRotationLeft->Get()) : PreviousEulerRads.Get<0>()),
				Private::FlushDenormal(this->CachedRotationUp->IsSet() ? FMath::DegreesToRadians(this->CachedRotationUp->Get()) : PreviousEulerRads.Get<1>()),
				Private::FlushDenormal(this->CachedRotationForward->IsSet() ? FMath::DegreesToRadians(this->CachedRotationForward->Get()) : PreviousEulerRads.Get<2>())
			};
			
			const UE::Math::TQuat<FQuat::FReal> NewValue = UE::Math::TQuat<FQuat::FReal>::MakeFromLUFEuler(NewEulerRads).GetNormalized();

			if (!bNotifiedPreChange && (!PreviousValue.Equals(NewValue) || (!this->bIsUsingSlider && bIsInteractiveChangeInProgress)))
			{
				if (!bIsInteractiveChangeInProgress)
				{
					GEditor->BeginTransaction(FText::Format(NSLOCTEXT("FQuatStructCustomization", "SetPropertyValue", "Set {0}"), PropertyHandle->GetPropertyDisplayName()));
				}

				PropertyHandle->NotifyPreChange();
				bNotifiedPreChange = true;

				bIsInteractiveChangeInProgress = this->bIsUsingSlider;
			}

			// Set the new value.
			*QuatValue = NewValue;
		}
	}

	if (bNotifiedPreChange)
	{
		PropertyHandle->NotifyPostChange(this->bIsUsingSlider ? EPropertyChangeType::Interactive : EPropertyChangeType::ValueSet);

		if (!this->bIsUsingSlider)
		{
			GEditor->EndTransaction();
			bIsInteractiveChangeInProgress = false;
		}
	}

	if (this->PropertyUtilities.IsValid() && !bIsInteractiveChangeInProgress)
	{
		FPropertyChangedEvent ChangeEvent(PropertyHandle->GetProperty(), EPropertyChangeType::ValueSet, OuterObjects);
		this->PropertyUtilities->NotifyFinishedChangingProperties(ChangeEvent);
	}

	return true;
}

void FVerseRotationStructProxyCustomization::OnValueCommitted(NumericType NewValue, ETextCommit::Type CommitType,
	TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef<TProxyProperty<ProxyType, NumericType>> ProxyValue)
{
	if (!bIsUsingSlider && !GIsTransacting)
	{
		ProxyValue->Set(NewValue);
		FlushValues(WeakHandlePtr);
	}
}

void FVerseRotationStructProxyCustomization::OnValueChanged(NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr,
	TSharedRef<TProxyProperty<ProxyType, NumericType>> ProxyValue)
{
	if( bIsUsingSlider )
	{
		ProxyValue->Set(NewValue);
		FlushValues(WeakHandlePtr);
	}
}

TOptional<FVerseRotationStructProxyCustomization::NumericType> FVerseRotationStructProxyCustomization::OnGetValue(
	TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef<TProxyProperty<ProxyType, NumericType>> ProxyValue) const
{
	if(CacheValues(WeakHandlePtr))
	{
		return ProxyValue->Get();
	}
	return TOptional<NumericType>();
}

void FVerseRotationStructProxyCustomization::OnBeginSliderMovement()
{
	bIsUsingSlider = true;
}

void FVerseRotationStructProxyCustomization::OnEndSliderMovement( NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef< TProxyProperty<ProxyType, NumericType> > ProxyValue )
{
	bIsUsingSlider = false;

	ProxyValue->Set(NewValue);
	FlushValues(WeakHandlePtr);
}

void FVerseRotationStructProxyCustomization::OnCopy( TWeakPtr<IPropertyHandle> WeakHandlePtr )
{
	if (!CacheValues(WeakHandlePtr))
	{
		return;
	}

	const FString CopyStr = VerseLiteralClipboard::MakeRotationLiteral(
		CachedRotationLeft->Get(),
		CachedRotationUp->Get(),
		CachedRotationForward->Get());

	FPlatformApplicationMisc::ClipboardCopy(*CopyStr);
}

void FVerseRotationStructProxyCustomization::OnPaste( TWeakPtr<IPropertyHandle> WeakHandlePtr )
{
	FString PastedText;
	FPlatformApplicationMisc::ClipboardPaste(PastedText);

	PasteText(PastedText, WeakHandlePtr);
}

void FVerseRotationStructProxyCustomization::PasteText( const FString& InText, TWeakPtr<IPropertyHandle> WeakHandlePtr )
{
	TSharedPtr<IPropertyHandle> PropertyHandle = WeakHandlePtr.Pin();
	if (!PropertyHandle.IsValid())
	{
		return;
	}

	NumericType Left = 0.0, Up = 0.0, Forward = 0.0;
	if (VerseLiteralClipboard::TryParseRotationDegrees(InText, Left, Up, Forward))
	{
		FlushEulerDegrees(Left, Up, Forward, PropertyHandle);
	}
	else
	{
		FString RotatorText = InText;
		RotatorText.ReplaceInline(TEXT("Pitch="), TEXT("P="));
		RotatorText.ReplaceInline(TEXT("Yaw="), TEXT("Y="));
		RotatorText.ReplaceInline(TEXT("Roll="), TEXT("R="));

		FRotator Rotator;
		if (Rotator.InitFromString(RotatorText))
		{
			FlushQuaternion(FQuat(Rotator), PropertyHandle);
		}
		else
		{
			FQuat Quaternion;
			if (Quaternion.InitFromString(InText))
			{
				FlushQuaternion(Quaternion, PropertyHandle);
			}
		}
	}
}

void FVerseRotationStructProxyCustomization::FlushEulerDegrees( NumericType Left, NumericType Up, NumericType Forward, TWeakPtr<IPropertyHandle> WeakHandlePtr )
{
	CachedRotationLeft->Set(Left);
	CachedRotationUp->Set(Up);
	CachedRotationForward->Set(Forward);

	FlushValues(WeakHandlePtr);
}

void FVerseRotationStructProxyCustomization::FlushQuaternion( const FQuat& Quaternion, TWeakPtr<IPropertyHandle> WeakHandlePtr )
{
	const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> EulerRadians = Quaternion.GetNormalized().ToLUFEuler();

	FlushEulerDegrees(
		FMath::RadiansToDegrees(EulerRadians.Get<0>()),
		FMath::RadiansToDegrees(EulerRadians.Get<1>()),
		FMath::RadiansToDegrees(EulerRadians.Get<2>()),
		WeakHandlePtr);
}

#undef LOCTEXT_NAMESPACE