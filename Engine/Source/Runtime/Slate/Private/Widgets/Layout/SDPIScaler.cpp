// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Layout/SDPIScaler.h"
#include "Layout/ArrangedChildren.h"

SLATE_IMPLEMENT_WIDGET(SDPIScaler)
void SDPIScaler::PrivateRegisterAttributes(FSlateAttributeInitializer& AttributeInitializer)
{
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "SlotPadding", ChildSlot.SlotPaddingAttribute, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "DPIScale", DPIScaleAttribute, EInvalidateWidgetReason::Prepass);
}

SDPIScaler::SDPIScaler()
	: ChildSlot(this)
	, DPIScaleAttribute(*this, 1.f)
{
	SetCanTick(false);
	bCanSupportFocus = false;
	bHasRelativeLayoutScale = true;
}

SDPIScaler::~SDPIScaler() = default;

void SDPIScaler::Construct( const FArguments& InArgs )
{
	SetDPIScale(InArgs._DPIScale);

	ChildSlot
	[
		InArgs._Content.Widget
	];
}

void SDPIScaler::OnArrangeChildren( const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren ) const
{
	const EVisibility MyVisibility = this->GetVisibility();
	if ( ArrangedChildren.Accepts( MyVisibility ) )
	{
		// Match ComputeDesiredSize: a non-positive scale would divide the child size by zero (or flip it) and propagate Inf/NaN into the layout.
		const float DPIScaleValue = DPIScaleAttribute.Get();
		const float MyDPIScale = DPIScaleValue > 0.f ? DPIScaleValue : 1.f;

		ArrangedChildren.AddWidget( AllottedGeometry.MakeChild(
			this->ChildSlot.GetWidget(),
			FVector2f::ZeroVector,
			AllottedGeometry.GetLocalSize() / MyDPIScale,
			MyDPIScale
		));
	}
}
	
FVector2D SDPIScaler::ComputeDesiredSize( float ) const
{
	float DPIScaleValue = DPIScaleAttribute.Get();
	if (ensure(DPIScaleValue > 0.f))
	{
		return FVector2D(DPIScaleValue * ChildSlot.GetWidget()->GetDesiredSize());
	}
	return FVector2D(ChildSlot.GetWidget()->GetDesiredSize());
}

FChildren* SDPIScaler::GetChildren()
{
	return &ChildSlot;
}

void SDPIScaler::SetContent(TSharedRef<SWidget> InContent)
{
	ChildSlot
	[
		InContent
	];
}

void SDPIScaler::SetDPIScale(TAttribute<float> InDPIScale)
{
	DPIScaleAttribute.Assign(*this, MoveTemp(InDPIScale), 1.f);
	DPIScaleAttribute.UpdateNow(*this);
}

float SDPIScaler::GetRelativeLayoutScale(int32 ChildIndex, float LayoutScaleMultiplier) const
{
	// Same fallback as OnArrangeChildren and ComputeDesiredSize, so prepass and arrange agree on the child scale.
	const float DPIScaleValue = DPIScaleAttribute.Get();
	return DPIScaleValue > 0.f ? DPIScaleValue : 1.f;
}
