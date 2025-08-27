// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/ScaleBoxComponent.h"

#include "Blueprint/UserWidget.h"
#include "Components/Widget.h"
#include "CoreGlobals.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/SWidget.h"

#include "UMGPrivate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ScaleBoxComponent)

void UScaleBoxComponent::SetStretch(EStretch::Type InStretch)
{
	Stretch = InStretch;
	if (MyScaleBox.IsValid())
	{
		MyScaleBox->SetStretch(InStretch);
	}
}

EStretch::Type UScaleBoxComponent::GetStretch() const
{
	return Stretch;
}

void UScaleBoxComponent::SetStretchDirection(EStretchDirection::Type InStretchDirection)
{
	StretchDirection = InStretchDirection;
	if (MyScaleBox.IsValid())
	{
		MyScaleBox->SetStretchDirection(InStretchDirection);
	}
}

EStretchDirection::Type UScaleBoxComponent::GetStretchDirection() const
{
	return StretchDirection;
}

void UScaleBoxComponent::SetUserSpecifiedScale(float InUserSpecifiedScale)
{
	UserSpecifiedScale = InUserSpecifiedScale;
	if (MyScaleBox.IsValid())
	{
		MyScaleBox->SetUserSpecifiedScale(InUserSpecifiedScale);
	}
}

float UScaleBoxComponent::GetUserSpecifiedScale() const
{
	return UserSpecifiedScale;
}

void UScaleBoxComponent::SetIgnoreInheritedScale(bool bInIgnoreInheritedScale)
{
	IgnoreInheritedScale = bInIgnoreInheritedScale;
	if (MyScaleBox.IsValid())
	{
		MyScaleBox->SetIgnoreInheritedScale(bInIgnoreInheritedScale);
	}
}

bool UScaleBoxComponent::IsIgnoreInheritedScale() const
{
	return IgnoreInheritedScale;
}

EHorizontalAlignment UScaleBoxComponent::GetHorizontalAlignment() const
{
	return HorizontalAlignment;
}

void UScaleBoxComponent::SetHorizontalAlignment(EHorizontalAlignment InHorizontalAlignment)
{
	HorizontalAlignment = InHorizontalAlignment;
	if (MyScaleBox.IsValid())
	{
		MyScaleBox->SetHAlign(InHorizontalAlignment);
	}
}

EVerticalAlignment UScaleBoxComponent::GetVerticalAlignment() const
{
	return VerticalAlignment;
}

void UScaleBoxComponent::SetVerticalAlignment(EVerticalAlignment InVerticalAlignment)
{
	VerticalAlignment = InVerticalAlignment;
	if (MyScaleBox.IsValid())
	{
		MyScaleBox->SetVAlign(InVerticalAlignment);
	}
}

#if WITH_EDITOR

bool UScaleBoxComponent::CanEditChange(const FProperty* InProperty) const
{
	bool bIsEditable = Super::CanEditChange(InProperty);
	if (bIsEditable && InProperty)
	{
		const FName PropertyName = InProperty->GetFName();
		if (PropertyName == GET_MEMBER_NAME_CHECKED(UScaleBoxComponent, StretchDirection))
		{
			return Stretch != EStretch::None && Stretch != EStretch::ScaleBySafeZone &&
				Stretch != EStretch::UserSpecified && Stretch != EStretch::UserSpecifiedWithClipping;
		}

		if (PropertyName == GET_MEMBER_NAME_CHECKED(UScaleBoxComponent, UserSpecifiedScale))
		{
			return Stretch == EStretch::UserSpecified || Stretch == EStretch::UserSpecifiedWithClipping;
		}
	}

	return bIsEditable;
}

// TODO vinz: Implement OnDesignerChanged to work for Components. This currently is just a virtual function for UWidgets. Note: this function was adapted from the UScaleBox code.
//void UScaleBoxComponent::OnDesignerChanged(const FDesignerChangedEventArgs& EventArgs)
//{
//	if (EventArgs.bScreenPreview)
//	{
//		DesignerSize = EventArgs.Size;
//	}
//	else
//	{
//		DesignerSize = FVector2D(0, 0);
//	}
//
//	if (MyScaleBox.IsValid())
//	{
//		MyScaleBox->SetOverrideScreenInformation(DesignerSize);
//	}
//}

void UScaleBoxComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	SynchronizeProperties();
}
#endif //WITH_EDITOR

void UScaleBoxComponent::SynchronizeProperties()
{
	SetStretchDirection(StretchDirection);
	SetStretch(Stretch);
	SetUserSpecifiedScale(UserSpecifiedScale);
	SetIgnoreInheritedScale(IgnoreInheritedScale);

	// Set child slot properties
	SetHorizontalAlignment(HorizontalAlignment);
	SetVerticalAlignment(VerticalAlignment);
}

TSharedRef<SWidget> UScaleBoxComponent::RebuildWidgetWithContent(TSharedRef<SWidget> OwnerContent)
{
	MyScaleBox = SNew(SScaleBox)
// TODO vinz: Implement OnDesignerChanged to work for Components. This currently is just a virtual function for UWidgets. Also, this probably should be a part of SynchronizeProperties.
//#if WITH_EDITOR
//		.OverrideScreenSize(DesignerSize)
//#endif
		[OwnerContent];

	SynchronizeProperties();

	return MyScaleBox.ToSharedRef();
}
