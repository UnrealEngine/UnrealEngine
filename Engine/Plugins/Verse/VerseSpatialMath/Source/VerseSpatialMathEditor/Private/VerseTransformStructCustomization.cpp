// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTransformStructCustomization.h"

#include "Customizations/VerseLiteralClipboard.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Editor.h"
#include "EditChangeInfoUtil.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IDetailChildrenBuilder.h"
#include "IPropertyUtilities.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SpatialMath/Transform.h"
#include "VerseClipboardLiteral.h"
#include "Templates/UnrealTemplate.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/Input/NumericTypeInterface.h"
#include "Widgets/Input/NumericUnitTypeInterface.inl"
#include "Widgets/Input/SRotatorInputBox.h"
#include "Widgets/Input/SVectorInputBox.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "FVerseTransformStructCustomization"

const FName FVerseTransformStructCustomization::TranslationPropertyName = FName(Verse::Names::VersePropToUEName(TEXT("Translation")));
const FName FVerseTransformStructCustomization::RotationPropertyName = FName(Verse::Names::VersePropToUEName(TEXT("Rotation")));
const FName FVerseTransformStructCustomization::ScalePropertyName = FName(Verse::Names::VersePropToUEName(TEXT("Scale")));

namespace VerseTransformStructCustomization::Private
{
	/**
	 * Workaround for SNumericEntryBox's implementation of ignoring the IndcateNearlyInteger
	 * on the NumericInterface::Tick.  If GetIndicateNearlyInteger() returns false, SNumericEntryBox
	 * will set it to true if not in game layer
	 */
	struct FRoundedNumericTypeInterface : TNumericUnitTypeInterface<FRotator::FReal>
	{
		explicit FRoundedNumericTypeInterface(EUnit InUnits)
			: TNumericUnitTypeInterface<double>(InUnits)
		{
		}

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

TSharedRef<IPropertyTypeCustomization> FVerseTransformStructCustomization::MakeInstance()
{
	return MakeShareable(new FVerseTransformStructCustomization);
}

FVerseTransformStructCustomization::FVerseTransformStructCustomization()
: bPreserveScaleRatio(false)
, SliderScaleRatio(FVector::ZeroVector)
{
	GConfig->GetBool(TEXT("SelectionDetails"), TEXT("PreserveScaleRatio"), bPreserveScaleRatio, GEditorPerProjectIni);
}

void FVerseTransformStructCustomization::CustomizeHeader(TSharedRef<class IPropertyHandle> PropertyHandle, class FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	FMatrixStructCustomization<FTransform::FReal>::CustomizeHeader(PropertyHandle, HeaderRow, CustomizationUtils);

	TWeakPtr<IPropertyHandle> PropertyHandleWeak = PropertyHandle;
	HeaderRow.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseTransformStructCustomization::OnCopyTransform, PropertyHandleWeak)));
	HeaderRow.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseTransformStructCustomization::OnPasteTransform, PropertyHandleWeak)));
}

void FVerseTransformStructCustomization::CustomizeChildren(TSharedRef<class IPropertyHandle> PropertyHandle, class IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	FMathStructProxyCustomization::CustomizeChildren(PropertyHandle, ChildBuilder, CustomizationUtils);

	const FSlateFontInfo FontInfo = IDetailLayoutBuilder::GetDetailFont();

	if (TSharedPtr<IPropertyHandle> TranslationPropertyHandle = PropertyHandle->GetChildHandle(TranslationPropertyName); TranslationPropertyHandle.IsValid())
	{
		TWeakPtr<IPropertyHandle> TranslationPropertyHandleWeak = TranslationPropertyHandle;

		const FString& TranslationDeltaString = TranslationPropertyHandle->GetMetaData("Delta");
		FVector::FReal TranslationDelta = 1.0;
		if (!TranslationDeltaString.IsEmpty())
		{
			TTypeFromString<FVector::FReal>::FromString(TranslationDelta, *TranslationDeltaString);
		}

		ChildBuilder.AddProperty(TranslationPropertyHandle.ToSharedRef())
		.CustomWidget()
		.FilterString(LOCTEXT("TranslationFilter", "Translation"))
		.RowTag("Translation")
		.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseTransformStructCustomization::OnCopy, FTransformField::Location, TranslationPropertyHandleWeak)))
		.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseTransformStructCustomization::OnPaste, FTransformField::Location, TranslationPropertyHandleWeak)))
		.PropertyHandleList({ TranslationPropertyHandle })
		.IsEnabled(TAttribute<bool>::CreateSP(this, &FVerseTransformStructCustomization::IsValueEnabled, TranslationPropertyHandleWeak))
		.NameContent()
		.VAlign(VAlign_Center)
		[
			TranslationPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(125.0f * 3.0f)
		.MaxDesiredWidth(125.0f * 3.0f)
		.VAlign(VAlign_Center)
		[
			SNew(SNumericVectorInputBox<FVector::FReal>)
			.X(this, &FVerseTransformStructCustomization::OnGetValue, TranslationPropertyHandleWeak, CachedTranslationX)
			.Y(this, &FVerseTransformStructCustomization::OnGetValue, TranslationPropertyHandleWeak, CachedTranslationY)
			.Z(this, &FVerseTransformStructCustomization::OnGetValue, TranslationPropertyHandleWeak, CachedTranslationZ)
			.XDisplayName(AxisDisplayInfo::GetAxisToolTip(EAxisList::Forward))
			.YDisplayName(AxisDisplayInfo::GetAxisToolTip(EAxisList::Left))
			.ZDisplayName(AxisDisplayInfo::GetAxisToolTip(EAxisList::Up))
			.bColorAxisLabels(true)
			.Swizzle(AxisDisplayInfo::GetTransformAxisSwizzle())
			.IsEnabled(this, &FVerseTransformStructCustomization::IsValueEnabled, TranslationPropertyHandleWeak)
			.OnXChanged(this, &FVerseTransformStructCustomization::OnValueChanged, TranslationPropertyHandleWeak, FTransformField::Location, EAxisList::Forward)
			.OnYChanged(this, &FVerseTransformStructCustomization::OnValueChanged, TranslationPropertyHandleWeak, FTransformField::Location, EAxisList::Left)
			.OnZChanged(this, &FVerseTransformStructCustomization::OnValueChanged, TranslationPropertyHandleWeak, FTransformField::Location, EAxisList::Up)
			.OnXCommitted(this, &FVerseTransformStructCustomization::OnValueCommitted, TranslationPropertyHandleWeak, FTransformField::Location, EAxisList::Forward)
			.OnYCommitted(this, &FVerseTransformStructCustomization::OnValueCommitted, TranslationPropertyHandleWeak, FTransformField::Location, EAxisList::Left)
			.OnZCommitted(this, &FVerseTransformStructCustomization::OnValueCommitted, TranslationPropertyHandleWeak, FTransformField::Location, EAxisList::Up)
			.Font(FontInfo)
			.AllowSpin(PropertyHandle->GetNumOuterObjects() == 1)
			.SpinDelta(TranslationDelta)
			.OnBeginSliderMovement(this, &FVerseTransformStructCustomization::OnBeginSliderMovement, FTransformField::Location)
			.OnXEndSliderMovement(this, &FVerseTransformStructCustomization::OnEndSliderMovement, TranslationPropertyHandleWeak, FTransformField::Location, EAxisList::Forward)
			.OnYEndSliderMovement(this, &FVerseTransformStructCustomization::OnEndSliderMovement, TranslationPropertyHandleWeak, FTransformField::Location, EAxisList::Left)
			.OnZEndSliderMovement(this, &FVerseTransformStructCustomization::OnEndSliderMovement, TranslationPropertyHandleWeak, FTransformField::Location, EAxisList::Up)
		];
	}

	if (TSharedPtr<IPropertyHandle> RotationPropertyHandle = PropertyHandle->GetChildHandle(RotationPropertyName); RotationPropertyHandle.IsValid())
	{
		TWeakPtr<IPropertyHandle> RotationPropertyHandleWeak = RotationPropertyHandle;

		const FString& RotationDeltaString = RotationPropertyHandle->GetMetaData("Delta");
		FRotator::FReal RotationDelta = 1.0;
		if (!RotationDeltaString.IsEmpty())
		{
			TTypeFromString<FRotator::FReal>::FromString(RotationDelta, *RotationDeltaString);
		}

		const FString& RotationMinString = RotationPropertyHandle->GetMetaData("UIMin");
		TOptional<FRotator::FReal> RotationMin;
		if (!RotationMinString.IsEmpty())
		{
			FRotator::FReal OutRotationMin;
			TTypeFromString<FRotator::FReal>::FromString(OutRotationMin, *RotationMinString);
			RotationMin = OutRotationMin;
		}

		const FString& RotationMaxString = RotationPropertyHandle->GetMetaData("UIMax");
		TOptional<FRotator::FReal> RotationMax;
		if (!RotationMaxString.IsEmpty())
		{
			FRotator::FReal OutRotationMax;
			TTypeFromString<FRotator::FReal>::FromString(OutRotationMax, *RotationMaxString);
			RotationMax = OutRotationMax;
		}

		TSharedPtr<INumericTypeInterface<FRotator::FReal>> TypeInterface;
		TypeInterface = MakeShared<VerseTransformStructCustomization::Private::FRoundedNumericTypeInterface>(EUnit::Degrees);
		TypeInterface->SetMaxFractionalDigits(3);

		ChildBuilder.AddProperty(RotationPropertyHandle.ToSharedRef())
		.CustomWidget()
		.FilterString(LOCTEXT("RotationFilter", "Rotation"))
		.RowTag("Rotation")
		.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseTransformStructCustomization::OnCopy, FTransformField::Rotation, RotationPropertyHandleWeak)))
		.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseTransformStructCustomization::OnPaste, FTransformField::Rotation, RotationPropertyHandleWeak)))
		.PropertyHandleList({ RotationPropertyHandle })
		.IsEnabled(TAttribute<bool>::CreateSP(this, &FVerseTransformStructCustomization::IsValueEnabled, RotationPropertyHandleWeak))
		.NameContent()
		.VAlign(VAlign_Center)
		[
			RotationPropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		.MinDesiredWidth(125.0f * 3.0f)
		.MaxDesiredWidth(125.0f * 3.0f)
		.VAlign(VAlign_Center)
		[
			SNew(SNumericRotatorInputBox<FRotator::FReal>)
			.AllowSpin(PropertyHandle->GetNumOuterObjects() == 1)
			.SpinDelta(RotationDelta)
			.MinSliderValue(RotationMin)
			.MaxSliderValue(RotationMax)
			.Roll(this, &FVerseTransformStructCustomization::OnGetValue, RotationPropertyHandleWeak, CachedRotationRoll)
			.Pitch(this, &FVerseTransformStructCustomization::OnGetValue, RotationPropertyHandleWeak, CachedRotationPitch)
			.Yaw(this, &FVerseTransformStructCustomization::OnGetValue, RotationPropertyHandleWeak, CachedRotationYaw)
			.RollDisplayName(AxisDisplayInfo::GetRotationAxisToolTip(EAxisList::Forward))
			.PitchDisplayName(AxisDisplayInfo::GetRotationAxisToolTip(EAxisList::Left))
			.YawDisplayName(AxisDisplayInfo::GetRotationAxisToolTip(EAxisList::Up))
			.bColorAxisLabels(true)
			.Swizzle(AxisDisplayInfo::GetTransformAxisSwizzle())
			.IsEnabled(this, &FVerseTransformStructCustomization::IsValueEnabled, RotationPropertyHandleWeak)
			.OnBeginSliderMovement(this, &FVerseTransformStructCustomization::OnBeginSliderMovement, FTransformField::Rotation)
			.OnRollEndSliderMovement(this, &FVerseTransformStructCustomization::OnEndSliderMovement, RotationPropertyHandleWeak, FTransformField::Rotation, EAxisList::Forward)
			.OnPitchEndSliderMovement(this, &FVerseTransformStructCustomization::OnEndSliderMovement, RotationPropertyHandleWeak, FTransformField::Rotation, EAxisList::Left)
			.OnYawEndSliderMovement(this, &FVerseTransformStructCustomization::OnEndSliderMovement, RotationPropertyHandleWeak, FTransformField::Rotation, EAxisList::Up)
			.OnRollChanged(this, &FVerseTransformStructCustomization::OnValueChanged, RotationPropertyHandleWeak, FTransformField::Rotation, EAxisList::Forward)
			.OnPitchChanged(this, &FVerseTransformStructCustomization::OnValueChanged, RotationPropertyHandleWeak, FTransformField::Rotation, EAxisList::Left)
			.OnYawChanged(this, &FVerseTransformStructCustomization::OnValueChanged, RotationPropertyHandleWeak, FTransformField::Rotation, EAxisList::Up)
			.OnRollCommitted(this, &FVerseTransformStructCustomization::OnValueCommitted, RotationPropertyHandleWeak, FTransformField::Rotation, EAxisList::Forward)
			.OnPitchCommitted(this, &FVerseTransformStructCustomization::OnValueCommitted, RotationPropertyHandleWeak, FTransformField::Rotation, EAxisList::Left)
			.OnYawCommitted(this, &FVerseTransformStructCustomization::OnValueCommitted, RotationPropertyHandleWeak, FTransformField::Rotation, EAxisList::Up)
			.TypeInterface(TypeInterface)
			.Font(FontInfo)
		];
	}

	if (TSharedPtr<IPropertyHandle> ScalePropertyHandle = PropertyHandle->GetChildHandle(ScalePropertyName); ScalePropertyHandle.IsValid())
	{
		TWeakPtr<IPropertyHandle> ScalePropertyHandleWeak = ScalePropertyHandle;

		const FString& ScaleDeltaString = ScalePropertyHandle->GetMetaData("Delta");
		FVector::FReal ScaleDelta = 0.0025;
		if (!ScaleDeltaString.IsEmpty())
		{
			TTypeFromString<FVector::FReal>::FromString(ScaleDelta, *ScaleDeltaString);
		}

		ChildBuilder.AddProperty(ScalePropertyHandle.ToSharedRef())
		.CustomWidget()
		.FilterString(LOCTEXT("ScaleFilter", "Scale"))
		.RowTag("Scale")
		.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseTransformStructCustomization::OnCopy, FTransformField::Scale, ScalePropertyHandleWeak)))
		.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseTransformStructCustomization::OnPaste, FTransformField::Scale, ScalePropertyHandleWeak)))
		.PropertyHandleList({ ScalePropertyHandle })
		.IsEnabled(TAttribute<bool>::CreateSP(this, &FVerseTransformStructCustomization::IsValueEnabled, ScalePropertyHandleWeak))
		.NameContent()
		.VAlign(VAlign_Center)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.Padding(FMargin(0.0f, 0.0f, 2.0f, 0.0f))
				.MinDesiredWidth(60.f)
				[
					ScalePropertyHandle->CreatePropertyNameWidget()
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(4.0f, 0.0f, 0.0f, 0.0f))
			.VAlign(VAlign_Center)
			[
				SNew(SCheckBox)
				.IsChecked(this, &FVerseTransformStructCustomization::IsPreserveScaleRatioChecked)
				.IsEnabled(this, &FVerseTransformStructCustomization::IsValueEnabled, ScalePropertyHandleWeak)
				.OnCheckStateChanged(this, &FVerseTransformStructCustomization::OnPreserveScaleRatioToggled)
				.Style(FAppStyle::Get(), "TransparentCheckBox")
				.ToolTipText(LOCTEXT("PreserveScaleToolTip", "When locked, all axis values scale together so the object maintains its proportions in all directions."))
				[
					SNew(SImage)
					.Image(this, &FVerseTransformStructCustomization::GetPreserveScaleRatioImage)
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		]
		.ValueContent()
		.MinDesiredWidth(125.0f * 3.0f)
		.MaxDesiredWidth(125.0f * 3.0f)
		.VAlign(VAlign_Center)
		[
			SNew(SNumericVectorInputBox<FVector::FReal>)
			.X(this, &FVerseTransformStructCustomization::OnGetValue, ScalePropertyHandleWeak, CachedScaleX)
			.Y(this, &FVerseTransformStructCustomization::OnGetValue, ScalePropertyHandleWeak, CachedScaleY)
			.Z(this, &FVerseTransformStructCustomization::OnGetValue, ScalePropertyHandleWeak, CachedScaleZ)
			.XDisplayName(AxisDisplayInfo::GetAxisToolTip(EAxisList::Forward))
			.YDisplayName(AxisDisplayInfo::GetAxisToolTip(EAxisList::Left))
			.ZDisplayName(AxisDisplayInfo::GetAxisToolTip(EAxisList::Up))
			.bColorAxisLabels(true)
			.Swizzle(AxisDisplayInfo::GetTransformAxisSwizzle())
			.IsEnabled(this, &FVerseTransformStructCustomization::IsValueEnabled, ScalePropertyHandleWeak)
			.OnXChanged(this, &FVerseTransformStructCustomization::OnValueChanged, ScalePropertyHandleWeak, FTransformField::Scale, EAxisList::Forward)
			.OnYChanged(this, &FVerseTransformStructCustomization::OnValueChanged, ScalePropertyHandleWeak, FTransformField::Scale, EAxisList::Left)
			.OnZChanged(this, &FVerseTransformStructCustomization::OnValueChanged, ScalePropertyHandleWeak, FTransformField::Scale, EAxisList::Up)
			.OnXCommitted(this, &FVerseTransformStructCustomization::OnValueCommitted, ScalePropertyHandleWeak, FTransformField::Scale, EAxisList::Forward)
			.OnYCommitted(this, &FVerseTransformStructCustomization::OnValueCommitted, ScalePropertyHandleWeak, FTransformField::Scale, EAxisList::Left)
			.OnZCommitted(this, &FVerseTransformStructCustomization::OnValueCommitted, ScalePropertyHandleWeak, FTransformField::Scale, EAxisList::Up)
			.Font(FontInfo)
			.AllowSpin(PropertyHandle->GetNumOuterObjects() == 1)
			.SpinDelta(ScaleDelta)
			.OnBeginSliderMovement(this, &FVerseTransformStructCustomization::OnBeginSliderMovement, FTransformField::Scale)
			.OnXEndSliderMovement(this, &FVerseTransformStructCustomization::OnEndSliderMovement, ScalePropertyHandleWeak, FTransformField::Scale, EAxisList::Forward)
			.OnYEndSliderMovement(this, &FVerseTransformStructCustomization::OnEndSliderMovement, ScalePropertyHandleWeak, FTransformField::Scale, EAxisList::Left)
			.OnZEndSliderMovement(this, &FVerseTransformStructCustomization::OnEndSliderMovement, ScalePropertyHandleWeak, FTransformField::Scale, EAxisList::Up)
		];
	}
}

bool FVerseTransformStructCustomization::CacheTranslation(TSharedRef<IPropertyHandle> PropertyHandle) const
{
	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	const FVVector3* FirstVerseVectorValue = nullptr;
	for (void* RawDataPtr : RawData)
	{
		FVVector3* VerseVectorValue = reinterpret_cast<FVVector3*>(RawDataPtr);
		if (!VerseVectorValue)
		{
			return false;
		}

		if (FirstVerseVectorValue)
		{
			const FVector FirstVectorValue = VerseSpatialMath::ToScalarFVector(*FirstVerseVectorValue);
			const FVector VectorValue = VerseSpatialMath::ToScalarFVector(*VerseVectorValue);

			if (!FirstVectorValue.Equals(VectorValue))
			{
				return false;
			}
		}
		else
		{
			FirstVerseVectorValue = VerseVectorValue;
		}
	}

	if (FirstVerseVectorValue)
	{
		CachedTranslation->Set(VerseSpatialMath::ToScalarFVector(*FirstVerseVectorValue));
		return true;
	}

	return false;
}

namespace VerseTransformStructCustomizationPrivate
{
	TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> RadiansToDegrees(const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal>& Rads)
	{
		constexpr FQuat::FReal RadsToDegrees = (180.f / UE_PI);
		TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> Output
		{
			Rads.Get<0>() * RadsToDegrees,
			Rads.Get<1>() * RadsToDegrees,
			Rads.Get<2>() * RadsToDegrees
		};
		return Output;
	}

	TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> DegreesToRadians(const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal>& Rads)
	{
		constexpr FQuat::FReal DegreesToRadians = (UE_PI / 180.f);
		TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> Output
		{
			Rads.Get<0>() * DegreesToRadians,
			Rads.Get<1>() * DegreesToRadians,
			Rads.Get<2>() * DegreesToRadians
		};
		return Output;
	}
}

bool FVerseTransformStructCustomization::CacheRotation(TSharedRef<IPropertyHandle> PropertyHandle) const
{
	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	const FVRotation* FirstVerseRotationValue = nullptr;
	for (void* RawDataPtr : RawData)
	{
		FVRotation* VerseRotationValue = reinterpret_cast<FVRotation*>(RawDataPtr);
		if (!VerseRotationValue)
		{
			return false;
		}

		if (FirstVerseRotationValue)
		{
			const FQuat FirstQuatValue = FirstVerseRotationValue->Quaternion;
			const FQuat QuatValue = VerseRotationValue->Quaternion;

			if (!FirstQuatValue.Equals(QuatValue))
			{
				return false;
			}
		}
		else
		{
			FirstVerseRotationValue = VerseRotationValue;
		}
	}

	if (FirstVerseRotationValue)
	{
		if (!bIsUsingSlider)
		{
			// After FlushValues writes a rotation, post-change processing may modify the quat.
			// We capture it on the first CacheRotation call after the write, then compare on
			// subsequent calls to detect external changes (gizmo, undo). This avoids re-deriving
			// via ToLUFEuler which has an Asin singularity at Up near +/- 90 deg, where the
			// Left and Forward axes become indeterminate.
			bool bShouldRederive = true;

			if (bRotationJustFlushed)
			{
				// First call after FlushValues: capture the quat (may differ from what we wrote)
				ExpectedRotationQuat = FirstVerseRotationValue->Quaternion;
				bRotationJustFlushed = false;
				bShouldRederive = false;
			}
			else if (ExpectedRotationQuat.IsSet())
			{
				const FQuat CurrentQuat = FirstVerseRotationValue->Quaternion;
				// +ive and -ive quats are the same rotation
				if (CurrentQuat.Equals(ExpectedRotationQuat.GetValue(), UE_DOUBLE_KINDA_SMALL_NUMBER)
					|| CurrentQuat.Equals(-ExpectedRotationQuat.GetValue(), UE_DOUBLE_KINDA_SMALL_NUMBER))
				{
					// Quat unchanged from what we captured, keep cached euler
					bShouldRederive = false;
				}
				else
				{
					// Quat changed externally; clear and re-derive
					ExpectedRotationQuat.Reset();
				}
			}

			if (bShouldRederive)
			{
				// The rotation stored is a left-handed quaternion in UE coordinate space (left-handed Z up)
				// It needs to be converted to the right-handed Y-up euler coordinates
				TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> VerseEulerRad = FirstVerseRotationValue->Quaternion.ToLUFEuler();
				TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> VerseEulerDegrees = VerseTransformStructCustomizationPrivate::RadiansToDegrees(VerseEulerRad);

				const FRotator::FReal Pitch = VerseEulerDegrees.Get<0>();
				const FRotator::FReal Yaw = VerseEulerDegrees.Get<1>();
				const FRotator::FReal Roll = VerseEulerDegrees.Get<2>();
				UE::Math::TRotator<FRotator::FReal> Rotator(Pitch, Yaw, Roll);
				CachedRotation->Set(Rotator);
			}
		}
		return true;
	}

	return false;
}

bool FVerseTransformStructCustomization::CacheScale(TSharedRef<IPropertyHandle> PropertyHandle) const
{
	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	const FVVector3* FirstVerseScaleValue = nullptr;
	for (void* RawDataPtr : RawData)
	{
		FVVector3* VerseScaleValue = reinterpret_cast<FVVector3*>(RawDataPtr);
		if (!VerseScaleValue)
		{
			return false;
		}

		if (FirstVerseScaleValue)
		{
			const FVector FirstVectorValue = VerseSpatialMath::ToScalarFVector(*FirstVerseScaleValue);
			const FVector VectorValue = VerseSpatialMath::ToScalarFVector(*VerseScaleValue);

			if (!FirstVectorValue.Equals(VectorValue))
			{
				return false;
			}
		}
		else
		{
			FirstVerseScaleValue = VerseScaleValue;
		}
	}

	if (FirstVerseScaleValue)
	{
		CachedScale->Set(VerseSpatialMath::ToScalarFVector(*FirstVerseScaleValue));
		return true;
	}

	return false;
}

bool FVerseTransformStructCustomization::CacheValues(TWeakPtr<IPropertyHandle> PropertyHandleWeak) const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandleWeak.Pin();

	if (!PropertyHandle.IsValid())
	{
		return false;
	}

	const FName PropertyName = PropertyHandle->GetProperty()->GetFName();

	if (PropertyName == TranslationPropertyName)
	{
		return CacheTranslation(PropertyHandle.ToSharedRef());
	}
	else if (PropertyName == RotationPropertyName)
	{
		return CacheRotation(PropertyHandle.ToSharedRef());
	}
	else if (PropertyName == ScalePropertyName)
	{
		return CacheScale(PropertyHandle.ToSharedRef());
	}

	return false;
}

bool FVerseTransformStructCustomization::FlushValues(TWeakPtr<IPropertyHandle> PropertyHandleWeak) const
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandleWeak.Pin();

	if (!PropertyHandle.IsValid())
	{
		return false;
	}

	const FName PropertyName = PropertyHandle->GetProperty()->GetFName();

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	TArray<UObject*> OuterObjects;
	PropertyHandle->GetOuterObjects(OuterObjects);

	// The object array should either be empty or the same size as the raw data array.
	check(!OuterObjects.Num() || OuterObjects.Num() == RawData.Num());

	// Carry over information about this being a drag or not
	TArray<UE::Editor::DataStorage::RowHandle> ChangeInfoRows;
	ChangeInfoRows.Reserve(OuterObjects.Num());
	for (UObject* OuterObject : OuterObjects)
	{
		UE::Editor::DataStorage::RowHandle Row = UE::Editor::EditChangeInfoUtil::CreateChangeRow(OuterObject);
		if (Row != UE::Editor::DataStorage::InvalidRowHandle)
		{
			UE::Editor::EditChangeInfoUtil::SetChangeType(Row, bIsUsingSlider ? EPropertyChangeType::Interactive : EPropertyChangeType::ValueSet);
			ChangeInfoRows.Add(Row);
		}
	}
	ON_SCOPE_EXIT
	{
		for (UE::Editor::DataStorage::RowHandle Row : ChangeInfoRows)
		{
			UE::Editor::EditChangeInfoUtil::ReleaseChangeRow(Row);
		}
	};

	// Persistent flag that's set when we're in the middle of an interactive change (note: assumes multiple interactive changes do not occur in parallel).
	static bool bIsInteractiveChangeInProgress = false;

	bool bNotifiedPreChange = false;
	for (int32 ValueIndex = 0; ValueIndex < RawData.Num(); ValueIndex++)
	{
		if (PropertyName == TranslationPropertyName)
		{
			FVVector3* VerseVectorValue = reinterpret_cast<FVVector3*>(RawData[ValueIndex]);
			if (VerseVectorValue)
			{
				const FVVector3 CurrentTranslation = *VerseVectorValue;

				FVVector3 NewTranslation;
				NewTranslation.Forward = CachedTranslationX->IsSet() ? CachedTranslationX->Get() : CurrentTranslation.Forward;
				NewTranslation.Left = CachedTranslationY->IsSet() ? CachedTranslationY->Get() : CurrentTranslation.Left;
				NewTranslation.Up = CachedTranslationZ->IsSet() ? CachedTranslationZ->Get() : CurrentTranslation.Up;

				const FVector CurrentVectorValue = VerseSpatialMath::ToScalarFVector(CurrentTranslation);
				const FVector NewVectorValue = VerseSpatialMath::ToScalarFVector(NewTranslation);

				if (!bNotifiedPreChange && (!CurrentVectorValue.Equals(NewVectorValue, 0.0) || (!bIsUsingSlider && bIsInteractiveChangeInProgress)))
				{
					if (!bIsInteractiveChangeInProgress)
					{
						GEditor->BeginTransaction(FText::Format(NSLOCTEXT("FVerseTransformStructCustomization", "SetPropertyValue", "Set {0}"), PropertyHandle->GetPropertyDisplayName()));
					}

					PropertyHandle->NotifyPreChange();
					bNotifiedPreChange = true;

					bIsInteractiveChangeInProgress = bIsUsingSlider;
				}

				// Set the new value.
				*VerseVectorValue = NewTranslation;
			}
		}
		else if (PropertyName == RotationPropertyName)
		{
			FVRotation* VerseRotationValue = reinterpret_cast<FVRotation*>(RawData[ValueIndex]);
			if (VerseRotationValue)
			{
				const FQuat CurrentRotation = VerseRotationValue->Quaternion;
				using EulerType = TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal>;
				
				// During slider drag (and its final commit), use cached display values to avoid
				// calling ToLUFEuler() which has an Asin singularity at Up near +/- 90 deg.
				// CacheRotation skips re-derivation while bIsUsingSlider is set, so unchanged axes
				// keep their last-known-good values while the changed axis tracks the user's input.
				double LeftAxisAngle, UpAxisAngle, ForwardAxisAngle;
				if ((bIsUsingSlider || bUseCachedEulerForFinalFlush) && CachedRotation->IsSet())
				{
					LeftAxisAngle    = CachedRotationPitch->Get();
					UpAxisAngle      = CachedRotationYaw->Get();
					ForwardAxisAngle = CachedRotationRoll->Get();
				}
				else
				{
					const EulerType LUFEulerRads    = CurrentRotation.ToLUFEuler();
					const EulerType LUFEulerDegrees = VerseTransformStructCustomizationPrivate::RadiansToDegrees(LUFEulerRads);
					LeftAxisAngle    = CachedRotationPitch->IsSet() ? CachedRotationPitch->Get() : LUFEulerDegrees.Get<0>();
					UpAxisAngle      = CachedRotationYaw->IsSet()   ? CachedRotationYaw->Get()   : LUFEulerDegrees.Get<1>();
					ForwardAxisAngle = CachedRotationRoll->IsSet()  ? CachedRotationRoll->Get()  : LUFEulerDegrees.Get<2>();
				}

				const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> VerseEulerDegs
				{
					LeftAxisAngle,
					UpAxisAngle,
					ForwardAxisAngle
				};
				const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> VerseEulerRads = VerseTransformStructCustomizationPrivate::DegreesToRadians(VerseEulerDegs);

				// 
				FQuat NewRotation = FQuat::MakeFromLUFEuler(VerseEulerRads).GetNormalized();
				
				if (!bNotifiedPreChange && (!CurrentRotation.Equals(NewRotation, UE_DOUBLE_KINDA_SMALL_NUMBER) || (!bIsUsingSlider && bIsInteractiveChangeInProgress)))
				{
					if (!bIsInteractiveChangeInProgress)
					{
						GEditor->BeginTransaction(FText::Format(NSLOCTEXT("FVerseTransformStructCustomization", "SetPropertyValue", "Set {0}"), PropertyHandle->GetPropertyDisplayName()));
					}

					PropertyHandle->NotifyPreChange();
					bNotifiedPreChange = true;

					bIsInteractiveChangeInProgress = bIsUsingSlider;
				}

				*VerseRotationValue = FVRotation{ .Quaternion = NewRotation };
				bRotationJustFlushed = true;
				ExpectedRotationQuat.Reset();
			}
		}
		else if (PropertyName == ScalePropertyName)
		{
			FVVector3* VerseVectorValue = reinterpret_cast<FVVector3*>(RawData[ValueIndex]);
			if (VerseVectorValue)
			{
				const FVVector3 CurrentScale = *VerseVectorValue;

				FVVector3 NewScale;
				NewScale.Forward = CachedScaleX->IsSet() ? CachedScaleX->Get() : CurrentScale.Forward;
				NewScale.Left = CachedScaleY->IsSet() ? CachedScaleY->Get() : CurrentScale.Left;
				NewScale.Up = CachedScaleZ->IsSet() ? CachedScaleZ->Get() : CurrentScale.Up;

				const FVector CurrentVectorValue = VerseSpatialMath::ToScalarFVector(CurrentScale);
				const FVector NewVectorValue = VerseSpatialMath::ToScalarFVector(NewScale);

				if (!bNotifiedPreChange && (!CurrentVectorValue.Equals(NewVectorValue, 0.0) || (!bIsUsingSlider && bIsInteractiveChangeInProgress)))
				{
					if (!bIsInteractiveChangeInProgress)
					{
						GEditor->BeginTransaction(FText::Format(NSLOCTEXT("FVerseTransformStructCustomization", "SetPropertyValue", "Set {0}"), PropertyHandle->GetPropertyDisplayName()));
					}

					PropertyHandle->NotifyPreChange();
					bNotifiedPreChange = true;

					bIsInteractiveChangeInProgress = bIsUsingSlider;
				}

				// Set the new value.
				*VerseVectorValue = NewScale;
			}
		}
	}

	if (bNotifiedPreChange)
	{
		PropertyHandle->NotifyPostChange(bIsUsingSlider ? EPropertyChangeType::Interactive : EPropertyChangeType::ValueSet);

		if (!bIsUsingSlider)
		{
			GEditor->EndTransaction();
			bIsInteractiveChangeInProgress = false;
		}
	}

	if (PropertyUtilities.IsValid() && !bIsInteractiveChangeInProgress)
	{
		FPropertyChangedEvent ChangeEvent(PropertyHandle->GetProperty(), EPropertyChangeType::ValueSet, OuterObjects);
		PropertyUtilities->NotifyFinishedChangingProperties(ChangeEvent);
	}

	return true;
}

void FVerseTransformStructCustomization::OnCopy(FTransformField::Type Type, TWeakPtr<IPropertyHandle> PropertyHandlePtr)
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();
	if (!PropertyHandle.IsValid())
	{
		return;
	}

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);
	if (RawData.IsEmpty() || RawData[0] == nullptr)
	{
		return;
	}

	FString CopyStr;
	if (Type == FTransformField::Rotation)
	{
		CopyStr = VerseClipboard::MakeVerseRotationLiteral(*reinterpret_cast<const FVRotation*>(RawData[0]));
	}
	else
	{
		CopyStr = VerseClipboard::MakeVerseVector3Literal(*reinterpret_cast<const FVVector3*>(RawData[0]));
	}
	FPlatformApplicationMisc::ClipboardCopy(*CopyStr);
}

void FVerseTransformStructCustomization::OnPaste(FTransformField::Type Type, TWeakPtr<IPropertyHandle> PropertyHandlePtr)
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();
	if (!PropertyHandle.IsValid())
	{
		return;
	}

	FString PastedText;
	FPlatformApplicationMisc::ClipboardPaste(PastedText);

	if (Type == FTransformField::Rotation)
	{
		double Left = 0.0, Up = 0.0, Forward = 0.0;
		if (VerseLiteralClipboard::TryParseRotationDegrees(PastedText, Left, Up, Forward))
		{
			FScopedTransaction Transaction(LOCTEXT("PasteRotation", "Paste Rotation"));
			CachedRotationPitch->Set(Left);
			CachedRotationYaw->Set(Up);
			CachedRotationRoll->Set(Forward);
			FlushValues(PropertyHandlePtr);
		}
		else
		{
			FString EngineText = PastedText;
			EngineText.ReplaceInline(TEXT("Pitch="), TEXT("P="));
			EngineText.ReplaceInline(TEXT("Yaw="), TEXT("Y="));
			EngineText.ReplaceInline(TEXT("Roll="), TEXT("R="));

			FRotator EngineRotation;
			if (EngineRotation.InitFromString(EngineText))
			{
				FScopedTransaction Transaction(LOCTEXT("PasteRotation", "Paste Rotation"));
				const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> LUFEulerRads = EngineRotation.Quaternion().GetNormalized().ToLUFEuler();
				const TTuple<FQuat::FReal, FQuat::FReal, FQuat::FReal> LUFEulerDegrees = VerseTransformStructCustomizationPrivate::RadiansToDegrees(LUFEulerRads);
				CachedRotationPitch->Set(LUFEulerDegrees.Get<0>());
				CachedRotationYaw->Set(LUFEulerDegrees.Get<1>());
				CachedRotationRoll->Set(LUFEulerDegrees.Get<2>());
				FlushValues(PropertyHandlePtr);
			}
		}
	}
	else
	{
		const TCHAR* Marker = (Type == FTransformField::Scale) ? TEXT("Scale") : TEXT("Translation");
		const FString FieldText = VerseLiteralClipboard::ResolveTransformFieldText(PastedText, Marker);

		FVVector3 VerseValue;
		if (!VerseClipboard::TryParseVerseVector3(FieldText, VerseValue))
		{
			FVector Engine;
			if (!Engine.InitFromString(FieldText))
			{
				return;
			}
			VerseValue = (Type == FTransformField::Scale) ? VerseSpatialMath::FromScalarFVector(Engine) : VerseSpatialMath::FromFVector(Engine);
		}

		if (Type == FTransformField::Scale)
		{
			FScopedTransaction Transaction(LOCTEXT("PasteScale", "Paste Scale"));
			CachedScaleX->Set(VerseValue.Forward);
			CachedScaleY->Set(VerseValue.Left);
			CachedScaleZ->Set(VerseValue.Up);
			FlushValues(PropertyHandlePtr);
		}
		else
		{
			FScopedTransaction Transaction(LOCTEXT("PasteLocation", "Paste Location"));
			CachedTranslationX->Set(VerseValue.Forward);
			CachedTranslationY->Set(VerseValue.Left);
			CachedTranslationZ->Set(VerseValue.Up);
			FlushValues(PropertyHandlePtr);
		}
	}
}

void FVerseTransformStructCustomization::OnCopyTransform(TWeakPtr<IPropertyHandle> PropertyHandlePtr)
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();
	if (!PropertyHandle.IsValid())
	{
		return;
	}

	auto ReadRaw = [](const TSharedPtr<IPropertyHandle>& Handle) -> const void*
	{
		if (!Handle.IsValid())
		{
			return nullptr;
		}
		TArray<void*> RawData;
		Handle->AccessRawData(RawData);
		return (!RawData.IsEmpty()) ? RawData[0] : nullptr;
	};

	const void* TranslationRaw = ReadRaw(PropertyHandle->GetChildHandle(TranslationPropertyName));
	const void* RotationRaw = ReadRaw(PropertyHandle->GetChildHandle(RotationPropertyName));
	const void* ScaleRaw = ReadRaw(PropertyHandle->GetChildHandle(ScalePropertyName));
	if (!TranslationRaw || !RotationRaw || !ScaleRaw)
	{
		return;
	}

	const FString CopyStr = FString::Printf(TEXT("transform{Translation:=%s, Rotation:=%s, Scale:=%s}"),
		*VerseClipboard::MakeVerseVector3Literal(*reinterpret_cast<const FVVector3*>(TranslationRaw)),
		*VerseClipboard::MakeVerseRotationLiteral(*reinterpret_cast<const FVRotation*>(RotationRaw)),
		*VerseClipboard::MakeVerseVector3Literal(*reinterpret_cast<const FVVector3*>(ScaleRaw)));
	FPlatformApplicationMisc::ClipboardCopy(*CopyStr);
}

void FVerseTransformStructCustomization::OnPasteTransform(TWeakPtr<IPropertyHandle> PropertyHandlePtr)
{
	TSharedPtr<IPropertyHandle> PropertyHandle = PropertyHandlePtr.Pin();
	if (!PropertyHandle.IsValid())
	{
		return;
	}

	FString PastedText;
	FPlatformApplicationMisc::ClipboardPaste(PastedText);

	FString Block;
	FVVector3 Translation, Scale;
	double RotLeft = 0.0, RotUp = 0.0, RotForward = 0.0;

	const bool bHasTranslation = VerseLiteralClipboard::ExtractTransformField(PastedText, TEXT("Translation"), Block) && VerseClipboard::TryParseVerseVector3(Block, Translation);
	const bool bHasRotation = VerseLiteralClipboard::TryParseRotationDegrees(PastedText, RotLeft, RotUp, RotForward);
	const bool bHasScale = VerseLiteralClipboard::ExtractTransformField(PastedText, TEXT("Scale"), Block) && VerseClipboard::TryParseVerseVector3(Block, Scale);

	if (!bHasTranslation && !bHasRotation && !bHasScale)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("PasteTransform", "Paste Transform"));

	if (bHasTranslation)
	{
		if (TSharedPtr<IPropertyHandle> Handle = PropertyHandle->GetChildHandle(TranslationPropertyName); Handle.IsValid())
		{
			CachedTranslationX->Set(Translation.Forward);
			CachedTranslationY->Set(Translation.Left);
			CachedTranslationZ->Set(Translation.Up);
			FlushValues(Handle);
		}
	}

	if (bHasRotation)
	{
		if (TSharedPtr<IPropertyHandle> Handle = PropertyHandle->GetChildHandle(RotationPropertyName); Handle.IsValid())
		{
			CachedRotationPitch->Set(RotLeft);
			CachedRotationYaw->Set(RotUp);
			CachedRotationRoll->Set(RotForward);
			FlushValues(Handle);
		}
	}

	if (bHasScale)
	{
		if (TSharedPtr<IPropertyHandle> Handle = PropertyHandle->GetChildHandle(ScalePropertyName); Handle.IsValid())
		{
			CachedScaleX->Set(Scale.Forward);
			CachedScaleY->Set(Scale.Left);
			CachedScaleZ->Set(Scale.Up);
			FlushValues(Handle);
		}
	}
}

template<typename NumericType>
void FVerseTransformStructCustomization::SetPropertyValue(NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr, FTransformField::Type PropertyType, EAxisList::Type Axis)
{
	// Fix denormalized values
	auto SanitizeFloat = [](NumericType Val)->NumericType
	{
		if (FMath::IsNearlyZero(Val))
		{
			return 0.0;
		}
		return Val;
	};
	
	switch (PropertyType)
	{
	case FTransformField::Location:
	{
		if (Axis == EAxisList::Forward)
		{
			CachedTranslationX->Set(NewValue);
		}
		else if (Axis == EAxisList::Left)
		{
			CachedTranslationY->Set(NewValue);
		}
		else if (Axis == EAxisList::Up)
		{
			CachedTranslationZ->Set(NewValue);
		}

		break;
	}
	case FTransformField::Rotation:
	{
		if (Axis == EAxisList::Forward)
		{
			CachedRotationRoll->Set(SanitizeFloat(NewValue));
		}
		else if (Axis == EAxisList::Left)
		{
			CachedRotationPitch->Set(SanitizeFloat(NewValue));
		}
		else if (Axis == EAxisList::Up)
		{
			CachedRotationYaw->Set(SanitizeFloat(NewValue));
		}

		break;
	}
	case FTransformField::Scale:
	{
		if (Axis == EAxisList::Forward)
		{
			if (bPreserveScaleRatio)
			{
				double Ratio = 0.0;

				if (bIsUsingSlider)
				{
					Ratio = SliderScaleRatio.X == 0.0 ? SliderScaleRatio.Y : (SliderScaleRatio.Y / SliderScaleRatio.X);
					CachedScaleY->Set(NewValue * Ratio);

					Ratio = SliderScaleRatio.X == 0.0 ? SliderScaleRatio.Z : (SliderScaleRatio.Z / SliderScaleRatio.X);
					CachedScaleZ->Set(NewValue * Ratio);
				}
				else
				{
					Ratio = CachedScaleX->Get() == 0.0 ? NewValue : NewValue / CachedScaleX->Get();
					CachedScaleY->Set(CachedScaleY->Get() == 0.0 ? NewValue : CachedScaleY->Get() * Ratio);
					CachedScaleZ->Set(CachedScaleZ->Get() == 0.0 ? NewValue : CachedScaleZ->Get() * Ratio);
				}
			}

			CachedScaleX->Set(NewValue);
		}
		else if (Axis == EAxisList::Left)
		{
			if (bPreserveScaleRatio)
			{
				double Ratio = 0.0;

				if (bIsUsingSlider)
				{
					Ratio = SliderScaleRatio.Y == 0.0 ? SliderScaleRatio.X : (SliderScaleRatio.X / SliderScaleRatio.Y);
					CachedScaleX->Set(NewValue * Ratio);

					Ratio = SliderScaleRatio.Y == 0.0 ? SliderScaleRatio.Z : (SliderScaleRatio.Z / SliderScaleRatio.Y);
					CachedScaleZ->Set(NewValue * Ratio);
				}
				else
				{
					Ratio = CachedScaleY->Get() == 0.0 ? NewValue : NewValue / CachedScaleY->Get();
					CachedScaleX->Set(CachedScaleX->Get() == 0.0 ? NewValue : CachedScaleX->Get() * Ratio);
					CachedScaleZ->Set(CachedScaleZ->Get() == 0.0 ? NewValue : CachedScaleZ->Get() * Ratio);
				}
			}

			CachedScaleY->Set(NewValue);
		}
		else if (Axis == EAxisList::Up)
		{
			if (bPreserveScaleRatio)
			{
				double Ratio = 0.0;

				if (bIsUsingSlider)
				{
					Ratio = SliderScaleRatio.Z == 0.0 ? SliderScaleRatio.X : (SliderScaleRatio.X / SliderScaleRatio.Z);
					CachedScaleX->Set(NewValue * Ratio);

					Ratio = SliderScaleRatio.Z == 0.0 ? SliderScaleRatio.Y : (SliderScaleRatio.Y / SliderScaleRatio.Z);
					CachedScaleY->Set(NewValue * Ratio);
				}
				else
				{
					Ratio = CachedScaleZ->Get() == 0.0 ? NewValue : NewValue / CachedScaleZ->Get();
					CachedScaleX->Set(CachedScaleX->Get() == 0.0 ? NewValue : CachedScaleX->Get() * Ratio);
					CachedScaleY->Set(CachedScaleY->Get() == 0.0 ? NewValue : CachedScaleY->Get() * Ratio);
				}
			}

			CachedScaleZ->Set(NewValue);
		}

		break;
	}
	default:
		return;
	}

	FlushValues(WeakHandlePtr);
}

template<typename ProxyType, typename NumericType>
TOptional<NumericType> FVerseTransformStructCustomization::OnGetValue(TWeakPtr<IPropertyHandle> WeakHandlePtr, TSharedRef<TProxyProperty<ProxyType, NumericType>> ProxyValue) const
{
	if (CacheValues(WeakHandlePtr))
	{
		return ProxyValue->Get();
	}
	return TOptional<NumericType>();
}

template<typename NumericType>
void FVerseTransformStructCustomization::OnValueChanged(NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr, FTransformField::Type PropertyType, EAxisList::Type Axis)
{
	if (bIsUsingSlider)
	{
		SetPropertyValue(NewValue, WeakHandlePtr, PropertyType, Axis);
	}
}

template<typename NumericType>
void FVerseTransformStructCustomization::OnValueCommitted(NumericType NewValue, ETextCommit::Type CommitType, TWeakPtr<IPropertyHandle> WeakHandlePtr, FTransformField::Type PropertyType, EAxisList::Type Axis)
{
	if (!bIsUsingSlider && !GIsTransacting)
	{
		SetPropertyValue(NewValue, WeakHandlePtr, PropertyType, Axis);
	}
}

void FVerseTransformStructCustomization::OnBeginSliderMovement(FTransformField::Type PropertyType)
{
	bIsUsingSlider = true;

	if (PropertyType == FTransformField::Scale)
	{
		SliderScaleRatio.X = CachedScaleX->Get();
		SliderScaleRatio.Y = CachedScaleY->Get();
		SliderScaleRatio.Z = CachedScaleZ->Get();
	}
}

template<typename NumericType>
void FVerseTransformStructCustomization::OnEndSliderMovement(NumericType NewValue, TWeakPtr<IPropertyHandle> WeakHandlePtr, FTransformField::Type PropertyType, EAxisList::Type Axis)
{
	// The final commit must run with bIsUsingSlider false so FlushValues ends the transaction
	// begun on slider start (a leaked open transaction blocks all subsequent undo/redo).
	// bUseCachedEulerForFinalFlush keeps the cached euler values in use for unchanged axes,
	// avoiding ToLUFEuler's Asin singularity at Up near +/- 90 deg.
	bIsUsingSlider = false;
	TGuardValue<bool> UseCachedEulerGuard(bUseCachedEulerForFinalFlush, true);
	SetPropertyValue(NewValue, WeakHandlePtr, PropertyType, Axis);
}

const FSlateBrush* FVerseTransformStructCustomization::GetPreserveScaleRatioImage() const
{
	return bPreserveScaleRatio ? FAppStyle::GetBrush(TEXT("Icons.Lock")) : FAppStyle::GetBrush(TEXT("Icons.Unlock"));
}

ECheckBoxState FVerseTransformStructCustomization::IsPreserveScaleRatioChecked() const
{
	return bPreserveScaleRatio ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void FVerseTransformStructCustomization::OnPreserveScaleRatioToggled(ECheckBoxState NewState)
{
	bPreserveScaleRatio = (NewState == ECheckBoxState::Checked) ? true : false;
	GConfig->SetBool(TEXT("SelectionDetails"), TEXT("PreserveScaleRatio"), bPreserveScaleRatio, GEditorPerProjectIni);
}

#undef LOCTEXT_NAMESPACE
