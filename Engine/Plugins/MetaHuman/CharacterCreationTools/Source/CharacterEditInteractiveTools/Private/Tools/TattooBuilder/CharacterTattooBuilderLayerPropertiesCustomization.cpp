// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CharacterTattooBuilderLayerPropertiesCustomization.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "PropertyHandle.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Styling/StyleColors.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderInteractiveTool.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderLayerPropertiesCustomization"

namespace UE::CharacterEditInteractiveTools::Tattoo::Private
{
	static TOptional<double> GetDouble(const TSharedPtr<IPropertyHandle>& InHandle)
	{
		double Value = 0.0;
		if (InHandle.IsValid() && InHandle->GetValue(Value) == FPropertyAccess::Success)
		{
			return Value;
		}
		float FloatValue = 0.f;
		if (InHandle.IsValid() && InHandle->GetValue(FloatValue) == FPropertyAccess::Success)
		{
			return static_cast<double>(FloatValue);
		}
		return TOptional<double>();
	}

	static void SetDouble(const TSharedPtr<IPropertyHandle>& InHandle, double InValue, bool bInInteractive)
	{
		if (!InHandle.IsValid() || !FMath::IsFinite(InValue))
		{
			return;
		}
		const EPropertyValueSetFlags::Type Flags = bInInteractive ? EPropertyValueSetFlags::InteractiveChange : EPropertyValueSetFlags::DefaultFlags;
		if (InHandle->GetProperty() && InHandle->GetProperty()->IsA<FFloatProperty>())
		{
			InHandle->SetValue(static_cast<float>(InValue), Flags);
		}
		else
		{
			InHandle->SetValue(InValue, Flags);
		}
	}

	static void SetVector2D(const TSharedPtr<IPropertyHandle>& InHandle, const FVector2D& InValue, bool bInInteractive)
	{
		if (!InHandle.IsValid() || !FMath::IsFinite(InValue.X) || !FMath::IsFinite(InValue.Y))
		{
			return;
		}
		const EPropertyValueSetFlags::Type Flags = bInInteractive ? EPropertyValueSetFlags::InteractiveChange : EPropertyValueSetFlags::DefaultFlags;
		const FString FormattedValue = FString::Printf(TEXT("(X=%.17g,Y=%.17g)"), InValue.X, InValue.Y);
		InHandle->SetValueFromFormattedString(FormattedValue, Flags);
	}

	/**
	 * One labelled numeric box (label + spin box) bound to a double/float handle.
	 * InRange (min, max), when set, clamps typed and spun values to the tool's limits so the value does not jump after the commit.
	 */
	static TSharedRef<SWidget> MakeNumber(const FText& InLabel, TFunction<TOptional<double>()> InGet, TFunction<void(double, bool)> InSet, double InDelta, const FText& InTip,
		TOptional<FVector2D> InRange = TOptional<FVector2D>())
	{
		const TOptional<double> Min = InRange.IsSet() ? TOptional<double>(InRange->X) : TOptional<double>();
		const TOptional<double> Max = InRange.IsSet() ? TOptional<double>(InRange->Y) : TOptional<double>();
		const TSharedRef<bool> bSliderDragging = MakeShared<bool>(false);
		const TSharedRef<bool> bIgnoreNextValueChanged = MakeShared<bool>(false);
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 3.f, 0.f)
			[
				SNew(STextBlock).Text(InLabel).Font(IDetailLayoutBuilder::GetDetailFont())
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			[
				SNew(SNumericEntryBox<double>)
				.AllowSpin(true)
				.Delta(InDelta)
				.MinValue(Min)
				.MaxValue(Max)
				.MinSliderValue(Min)
				.MaxSliderValue(Max)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.ToolTipText(InTip)
				.Value_Lambda([InGet]()
					{
						return InGet();
					})
				.OnBeginSliderMovement_Lambda([bSliderDragging]()
					{
						*bSliderDragging = true;
					})
				.OnValueChanged_Lambda([InSet, bSliderDragging, bIgnoreNextValueChanged](double InValue)
					{
						if (*bIgnoreNextValueChanged)
						{
							*bIgnoreNextValueChanged = false;
							return;
						}
						InSet(InValue, *bSliderDragging);
					})
				.OnValueCommitted_Lambda([InSet, bSliderDragging, bIgnoreNextValueChanged](double InValue, ETextCommit::Type)
					{
						*bSliderDragging = false;
						*bIgnoreNextValueChanged = true;
						InSet(InValue, false);
					})
				.OnEndSliderMovement_Lambda([bSliderDragging, bIgnoreNextValueChanged](double)
					{
						*bSliderDragging = false;
						*bIgnoreNextValueChanged = false;
					})
			];
	}
}

TSharedRef<IDetailCustomization> FCharacterTattooBuilderLayerPropertiesCustomization::MakeInstance()
{
	return MakeShared<FCharacterTattooBuilderLayerPropertiesCustomization>();
}

FVector2D FCharacterTattooBuilderLayerPropertiesCustomization::ResizeAxis(const FVector2D& InSize, int32 InAxis, double InValue, bool bInLocked)
{
	FVector2D Result = InSize;
	const int32 Axis = FMath::Clamp(InAxis, 0, 1);
	const double Old = InSize[Axis];
	Result[Axis] = InValue;
	if (bInLocked && Old > 0.0)
	{
		const int32 Other = 1 - Axis;
		Result[Other] = InSize[Other] * InValue / Old;
	}
	return Result;
}

void FCharacterTattooBuilderLayerPropertiesCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	const TSharedRef<IPropertyHandle> LayerHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UCharacterTattooBuilderLayerProperties, Layer));
	if (!LayerHandle->IsValidHandle())
	{
		return;
	}
	DetailBuilder.HideProperty(LayerHandle);

	auto Child = [&LayerHandle](FName InName)
	{
		return LayerHandle->GetChildHandle(InName);
	};
	const TSharedPtr<IPropertyHandle> KindHandle = Child(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Kind));
	uint8 KindValue = static_cast<uint8>(ECharacterTattooBuilderLayerKind::UV);
	if (KindHandle.IsValid())
	{
		KindHandle->GetValue(KindValue);
	}
	const bool bStamp = KindValue == static_cast<uint8>(ECharacterTattooBuilderLayerKind::Stamp);

	// Layer is a ShowOnlyInnerProperties struct: hiding the Layer handle leaves its members in their own default category, so the
	// members are hidden one by one. The kind-specific ones are shown through the UV Placement / Stamp categories below; with no
	// layer selected (the tool mirrors an empty layer, invalid Id) everything is hidden.
	TArray<TWeakObjectPtr<UObject>> CustomizedObjects;
	DetailBuilder.GetObjectsBeingCustomized(CustomizedObjects);
	const UCharacterTattooBuilderLayerProperties* CustomizedProperties = CustomizedObjects.IsEmpty() ? nullptr : Cast<UCharacterTattooBuilderLayerProperties>(CustomizedObjects[0].Get());
	const bool bHasLayer = CustomizedProperties && CustomizedProperties->Layer.Id.IsValid();
	for (const FName Name : {
		GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, UV),
		GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Stamp) })
	{
		if (const TSharedPtr<IPropertyHandle> Handle = Child(Name))
		{
			DetailBuilder.HideProperty(Handle);
		}
	}
	if (!bHasLayer)
	{
		for (const FName Name : {
			GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Id),
			GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Name),
			GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Kind),
			GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Artwork),
			GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Opacity),
			GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, bVisible),
			GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, bAspectLocked) })
		{
			if (const TSharedPtr<IPropertyHandle> Handle = Child(Name))
			{
				DetailBuilder.HideProperty(Handle);
			}
		}
		return;
	}

	IDetailCategoryBuilder& LayerCategory = DetailBuilder.EditCategory(TEXT("Layer"), LOCTEXT("LayerCategory", "Layer"));
	for (const FName Name : {
		GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Id),
		GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Name),
		GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Kind),
		GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Artwork),
		GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Opacity),
		GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, bVisible),
		GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, bAspectLocked) })
	{
		if (const TSharedPtr<IPropertyHandle> Handle = Child(Name))
		{
			LayerCategory.AddProperty(Handle);
		}
	}

	if (bStamp)
	{
		CustomizeStamp(DetailBuilder, LayerHandle);
		return;
	}

	const TSharedPtr<IPropertyHandle> UVHandle = Child(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, UV));
	const TSharedPtr<IPropertyHandle> LockedHandle = Child(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, bAspectLocked));
	if (!UVHandle.IsValid())
	{
		return;
	}
	const TSharedPtr<IPropertyHandle> SurfaceHandle = UVHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderUVPlacement, Surface));
	const TSharedPtr<IPropertyHandle> CenterHandle = UVHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderUVPlacement, Center));
	const TSharedPtr<IPropertyHandle> SizeHandle = UVHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderUVPlacement, Size));
	const TSharedPtr<IPropertyHandle> RotationHandle = UVHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderUVPlacement, RotationDegrees));
	if (!CenterHandle.IsValid() || !SizeHandle.IsValid() || !RotationHandle.IsValid())
	{
		return;
	}
	const TSharedPtr<IPropertyHandle> CenterU = CenterHandle->GetChildHandle(TEXT("X"));
	const TSharedPtr<IPropertyHandle> CenterV = CenterHandle->GetChildHandle(TEXT("Y"));
	const TSharedPtr<IPropertyHandle> SizeW = SizeHandle->GetChildHandle(TEXT("X"));
	const TSharedPtr<IPropertyHandle> SizeH = SizeHandle->GetChildHandle(TEXT("Y"));

	IDetailCategoryBuilder& Placement = DetailBuilder.EditCategory(TEXT("Placement"), LOCTEXT("PlacementCategory", "UV Placement"));

	if (SurfaceHandle.IsValid())
	{
		Placement.AddCustomRow(LOCTEXT("SurfaceRow", "Surface"))
			.NameContent()[SNew(STextBlock).Text(LOCTEXT("Surface", "Surface")).Font(IDetailLayoutBuilder::GetDetailFont())]
			.ValueContent()
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text_Lambda([SurfaceHandle]()
					{
						FName Value;
						return SurfaceHandle->GetValue(Value) == FPropertyAccess::Success ? FText::FromName(Value) : FText::GetEmpty();
					})
			];
	}

	auto Pair = [](TSharedRef<SWidget> InFirst, TSharedRef<SWidget> InSecond)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 4.f, 0.f)[InFirst]
			+ SHorizontalBox::Slot().FillWidth(1.f)[InSecond];
	};

	Placement.AddCustomRow(LOCTEXT("CenterRow", "Center"))
		.NameContent()[SNew(STextBlock).Text(LOCTEXT("Center", "Center")).Font(IDetailLayoutBuilder::GetDetailFont())]
		.ValueContent().MinDesiredWidth(200.f)
		[
			Pair(
				MakeNumber(LOCTEXT("U", "U"), [CenterU]()
					{
						return GetDouble(CenterU);
					},
					[CenterU](double InValue, bool bInInteractive)
					{
						SetDouble(CenterU, InValue, bInInteractive);
					},
					0.001, LOCTEXT("CenterUTip", "Layer centre, U (0 = left of the atlas)")),
				MakeNumber(LOCTEXT("V", "V"), [CenterV]()
					{
						return GetDouble(CenterV);
					},
					[CenterV](double InValue, bool bInInteractive)
					{
						SetDouble(CenterV, InValue, bInInteractive);
					},
					0.001, LOCTEXT("CenterVTip", "Layer centre, V (0 = top of the atlas)")))
		];

	// Size: with the ratio locked, editing one axis scales the other (one property write of the whole Size).
	auto SetSizeAxis = [SizeHandle, LockedHandle](int32 InAxis, double InValue, bool bInInteractive)
	{
		FVector2D Size;
		if (SizeHandle->GetValue(Size) != FPropertyAccess::Success)
		{
			return;
		}
		if (InValue <= 0.0)
		{
			if (!bInInteractive)
			{
				// End any accepted interactive preview even though the release value itself is invalid.
				SetVector2D(SizeHandle, Size, false);
			}
			return;
		}
		bool bLocked = false;
		if (LockedHandle.IsValid())
		{
			LockedHandle->GetValue(bLocked);
		}
		SetVector2D(SizeHandle, ResizeAxis(Size, InAxis, InValue, bLocked), bInInteractive);
	};
	Placement.AddCustomRow(LOCTEXT("SizeRow", "Size"))
		.NameContent()[SNew(STextBlock).Text(LOCTEXT("Size", "Size")).Font(IDetailLayoutBuilder::GetDetailFont())]
		.ValueContent().MinDesiredWidth(200.f)
		[
			Pair(
				MakeNumber(LOCTEXT("W", "W"), [SizeW]()
					{
						return GetDouble(SizeW);
					},
					[SetSizeAxis](double InValue, bool bInInteractive)
					{
						SetSizeAxis(0, InValue, bInInteractive);
					},
					0.001, LOCTEXT("SizeWTip", "Width in UV units (the height follows when the ratio is locked)")),
				MakeNumber(LOCTEXT("H", "H"), [SizeH]()
					{
						return GetDouble(SizeH);
					},
					[SetSizeAxis](double InValue, bool bInInteractive)
					{
						SetSizeAxis(1, InValue, bInInteractive);
					},
					0.001, LOCTEXT("SizeHTip", "Height in UV units (the width follows when the ratio is locked)")))
		];

	Placement.AddCustomRow(LOCTEXT("RotationRow", "Rotation"))
		.NameContent()[SNew(STextBlock).Text(LOCTEXT("Rotation", "Rotation")).Font(IDetailLayoutBuilder::GetDetailFont())]
		.ValueContent().MinDesiredWidth(100.f)
		[
			MakeNumber(LOCTEXT("Degrees", "°"), [RotationHandle]()
				{
					return GetDouble(RotationHandle);
				},
				[RotationHandle](double InValue, bool bInInteractive)
				{
					SetDouble(RotationHandle, InValue, bInInteractive);
				},
				0.5, LOCTEXT("RotationTip", "Clockwise rotation on the canvas, degrees"))
		];
}

void FCharacterTattooBuilderLayerPropertiesCustomization::CustomizeStamp(IDetailLayoutBuilder& DetailBuilder, const TSharedRef<IPropertyHandle>& InLayerHandle)
{
	using namespace UE::CharacterEditInteractiveTools::Tattoo::Private;

	const TSharedPtr<IPropertyHandle> StampHandle = InLayerHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Stamp));
	const TSharedPtr<IPropertyHandle> LockedHandle = InLayerHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, bAspectLocked));
	const TSharedPtr<IPropertyHandle> IdHandle = InLayerHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderLayer, Id));
	if (!StampHandle.IsValid())
	{
		return;
	}
	auto StampChild = [&StampHandle](FName InName)
	{
		return StampHandle->GetChildHandle(InName);
	};
	const TSharedPtr<IPropertyHandle> SizeHandle = StampChild(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderStamp, SizeCm));
	const TSharedPtr<IPropertyHandle> RotationHandle = StampChild(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderStamp, RotationDegrees));
	const TSharedPtr<IPropertyHandle> DepthHandle = StampChild(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderStamp, DepthCm));
	const TSharedPtr<IPropertyHandle> FacingHandle = StampChild(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderStamp, MinFacing));
	const TSharedPtr<IPropertyHandle> ScopeHandle = StampChild(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderStamp, Scope));
	const TSharedPtr<IPropertyHandle> AnchorHandle = StampChild(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderStamp, Anchor));
	const TSharedPtr<IPropertyHandle> AnchorSurfaceHandle = AnchorHandle.IsValid() ? AnchorHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderSurfaceAnchor, Surface)) : nullptr;
	if (!SizeHandle.IsValid() || !RotationHandle.IsValid() || !DepthHandle.IsValid() || !FacingHandle.IsValid())
	{
		return;
	}

	// The host model (layer issue of an unresolved anchor, surface display names), through the property set's ITF tool.
	TWeakObjectPtr<UCharacterEditTattooBuilderTool> WeakModel;
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);
	for (const TWeakObjectPtr<UObject>& Object : Objects)
	{
		const UCharacterTattooBuilderInteractiveTool* Tool = Object.IsValid() ? Object->GetTypedOuter<UCharacterTattooBuilderInteractiveTool>() : nullptr;
		if (Tool && Tool->GetHostTool())
		{
			WeakModel = Tool->GetHostTool();
			break;
		}
	}

	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("Placement"), LOCTEXT("StampPlacementCategory", "Stamp Placement"));
	auto Label = [](const FText& InText)
	{
		return SNew(STextBlock).Text(InText).Font(IDetailLayoutBuilder::GetDetailFont());
	};

	// Anchor surface (read-only: stamps move on the skin in the viewport) and the re-anchor hint of an unresolved anchor.
	Category.AddCustomRow(LOCTEXT("AnchorRow", "Anchored on"))
		.NameContent()[Label(LOCTEXT("AnchoredOn", "Anchored on"))]
		.ValueContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.ToolTipText(LOCTEXT("AnchoredOnTip", "The surface the stamp is anchored on. Move the stamp in the viewport to change it."))
			.Text_Lambda([AnchorSurfaceHandle, WeakModel]()
				{
					FName Surface;
					if (!AnchorSurfaceHandle.IsValid() || AnchorSurfaceHandle->GetValue(Surface) != FPropertyAccess::Success)
					{
						return FText::GetEmpty();
					}
					const UCharacterEditTattooBuilderTool* Model = WeakModel.Get();
					const UCharacterTattooBuilderConfig* Config = Model ? Model->GetConfig() : nullptr;
					const FCharacterTattooBuilderSurfaceConfig* SurfaceConfig = Config ? Config->FindSurface(Surface) : nullptr;
					return SurfaceConfig && !SurfaceConfig->DisplayName.IsEmpty() ? SurfaceConfig->DisplayName : FText::FromName(Surface);
				})
		];
	Category.AddCustomRow(LOCTEXT("ReanchorRow", "Re-anchor"))
		.Visibility(TAttribute<EVisibility>::CreateLambda([IdHandle, WeakModel]()
			{
				FString IdText;
				FGuid Id;
				const UCharacterEditTattooBuilderTool* Model = WeakModel.Get();
				const bool bUnresolved = Model && IdHandle.IsValid() && IdHandle->GetValueAsFormattedString(IdText) == FPropertyAccess::Success && FGuid::Parse(IdText, Id)
					&& Model->GetLayerIssue(Id).Issue == ECharacterTattooBuilderLayerIssueReason::UnresolvedAnchor;
				return bUnresolved ? EVisibility::Visible : EVisibility::Collapsed;
			}))
		.WholeRowContent()
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.ColorAndOpacity(FStyleColors::Warning)
			.Text(LOCTEXT("ReanchorHint", "The anchor does not resolve on this body: re-anchor in viewport (select the stamp and drag it onto the skin)."))
		];

	auto Pair = [](TSharedRef<SWidget> InFirst, TSharedRef<SWidget> InSecond)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 4.f, 0.f)[InFirst]
			+ SHorizontalBox::Slot().FillWidth(1.f)[InSecond];
	};
	// The size and depth boxes clamp to the config's limits (the tool clamps the same way).
	const UCharacterEditTattooBuilderTool* RangeModel = WeakModel.Get();
	const UCharacterTattooBuilderConfig* RangeConfig = RangeModel ? RangeModel->GetConfig() : nullptr;
	const TOptional<FVector2D> SizeRange = RangeConfig ? TOptional<FVector2D>(FVector2D(RangeConfig->Limits.StampSizeRangeCm)) : TOptional<FVector2D>();
	const TOptional<FVector2D> DepthRange = RangeConfig ? TOptional<FVector2D>(FVector2D(RangeConfig->Limits.StampDepthRangeCm)) : TOptional<FVector2D>();
	const TSharedPtr<IPropertyHandle> SizeW = SizeHandle->GetChildHandle(TEXT("X"));
	const TSharedPtr<IPropertyHandle> SizeH = SizeHandle->GetChildHandle(TEXT("Y"));
	auto SetSizeAxis = [SizeHandle, LockedHandle](int32 InAxis, double InValue, bool bInInteractive)
	{
		FVector2D Size;
		if (SizeHandle->GetValue(Size) != FPropertyAccess::Success)
		{
			return;
		}
		if (InValue <= 0.0)
		{
			if (!bInInteractive)
			{
				// End any accepted interactive preview even though the release value itself is invalid.
				SetVector2D(SizeHandle, Size, false);
			}
			return;
		}
		bool bLocked = false;
		if (LockedHandle.IsValid())
		{
			LockedHandle->GetValue(bLocked);
		}
		SetVector2D(SizeHandle, ResizeAxis(Size, InAxis, InValue, bLocked), bInInteractive);
	};
	Category.AddCustomRow(LOCTEXT("StampSizeRow", "Size"))
		.NameContent()[Label(LOCTEXT("StampSize", "Size (cm)"))]
		.ValueContent().MinDesiredWidth(200.f)
		[
			Pair(
					MakeNumber(LOCTEXT("W", "W"), [SizeW]()
					{
						return GetDouble(SizeW);
					},
					[SetSizeAxis](double InValue, bool bInInteractive)
					{
						SetSizeAxis(0, InValue, bInInteractive);
					},
					0.1, LOCTEXT("StampWTip", "Stamp width in cm (the height follows when the ratio is locked)"), SizeRange),
				MakeNumber(LOCTEXT("H", "H"), [SizeH]()
					{
						return GetDouble(SizeH);
					},
					[SetSizeAxis](double InValue, bool bInInteractive)
					{
						SetSizeAxis(1, InValue, bInInteractive);
					},
					0.1, LOCTEXT("StampHTip", "Stamp height in cm (the width follows when the ratio is locked)"), SizeRange))
		];

	auto NumberRow = [&Category, &Label](const FText& InName, const TSharedPtr<IPropertyHandle>& InHandle, double InDelta, const FText& InTip,
		TOptional<FVector2D> InRange = TOptional<FVector2D>())
	{
		Category.AddCustomRow(InName)
			.NameContent()[Label(InName)]
			.ValueContent().MinDesiredWidth(100.f)
			[
				MakeNumber(FText::GetEmpty(), [InHandle]()
					{
						return GetDouble(InHandle);
					},
					[InHandle](double InValue, bool bInInteractive)
					{
						SetDouble(InHandle, InValue, bInInteractive);
					},
					InDelta, InTip, InRange)
			];
	};
	NumberRow(LOCTEXT("StampRotation", "Rotation (°)"), RotationHandle, 0.5, LOCTEXT("StampRotationTip", "Counter-clockwise rotation in the projector frame, degrees"));
	NumberRow(LOCTEXT("StampDepth", "Depth (cm)"), DepthHandle, 0.1, LOCTEXT("StampDepthTip", "How deep the projection reaches into the skin, cm"), DepthRange);
	NumberRow(LOCTEXT("StampMinFacing", "Min facing"), FacingHandle, 0.01, LOCTEXT("StampMinFacingTip", "Skin facing away from the projector more than this is not painted (faded over +0.2)"));
	if (ScopeHandle.IsValid())
	{
		Category.AddProperty(ScopeHandle).DisplayName(LOCTEXT("StampScope", "Scope"));
	}
}

#undef LOCTEXT_NAMESPACE
