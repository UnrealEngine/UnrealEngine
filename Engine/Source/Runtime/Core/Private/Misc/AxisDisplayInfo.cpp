// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AxisDisplayInfo.h"

#include "Features/IModularFeatures.h"
#include "Internationalization/Internationalization.h"

#define LOCTEXT_NAMESPACE "AxisDisplayInfo"

EAxisList::Type AxisDisplayInfo::GetAxisDisplayCoordinateSystem()
{
	if (IModularFeatures::Get().IsModularFeatureAvailable(IAxisDisplayInfo::GetModularFeatureName()))
	{
		IAxisDisplayInfo& DisplayInfo = IModularFeatures::Get().GetModularFeature<IAxisDisplayInfo>(IAxisDisplayInfo::GetModularFeatureName());
		return DisplayInfo.GetAxisDisplayCoordinateSystem();
	}

	return EAxisList::XYZ;
}

FText AxisDisplayInfo::GetAxisDisplayName(EAxisList::Type Axis)
{
	if (IModularFeatures::Get().IsModularFeatureAvailable(IAxisDisplayInfo::GetModularFeatureName()))
	{
		IAxisDisplayInfo& DisplayInfo = IModularFeatures::Get().GetModularFeature<IAxisDisplayInfo>(IAxisDisplayInfo::GetModularFeatureName());
		return DisplayInfo.GetAxisDisplayName(Axis);
	}

	if (Axis == EAxisList::X || Axis == EAxisList::Forward)
	{
		return LOCTEXT("XDisplayName", "X");
	}
	else if (Axis == EAxisList::Y || Axis == EAxisList::Left)
	{
		return LOCTEXT("YDisplayName", "Y");
	}
	else if (Axis == EAxisList::Z || Axis == EAxisList::Up)
	{
		return LOCTEXT("ZDisplayName", "Z");
	}

	ensureMsgf(false, TEXT("Unsupported Axis: %d"), Axis);

	return LOCTEXT("UnsupportedDisplayName", "Unsupported");
}

FText AxisDisplayInfo::GetAxisDisplayNameShort(EAxisList::Type Axis)
{
	if (IModularFeatures::Get().IsModularFeatureAvailable(IAxisDisplayInfo::GetModularFeatureName()))
	{
		IAxisDisplayInfo& DisplayInfo = IModularFeatures::Get().GetModularFeature<IAxisDisplayInfo>(IAxisDisplayInfo::GetModularFeatureName());
		return DisplayInfo.GetAxisDisplayNameShort(Axis);
	}

	if (Axis == EAxisList::X || Axis == EAxisList::Forward)
	{
		return LOCTEXT("XDisplayNameShort", "X");
	}
	else if (Axis == EAxisList::Y || Axis == EAxisList::Left)
	{
		return LOCTEXT("YDisplayNameShort", "Y");
	}
	else if (Axis == EAxisList::Z || Axis == EAxisList::Up)
	{
		return LOCTEXT("ZDisplayNameShort", "Z");
	}

	ensureMsgf(false, TEXT("Unsupported Axis: %d"), Axis);

	return LOCTEXT("UnsupportedDisplayNameShort", "?");
}

FLinearColor AxisDisplayInfo::GetAxisColor(EAxisList::Type Axis)
{
	if (IModularFeatures::Get().IsModularFeatureAvailable(IAxisDisplayInfo::GetModularFeatureName()))
	{
		IAxisDisplayInfo& DisplayInfo = IModularFeatures::Get().GetModularFeature<IAxisDisplayInfo>(IAxisDisplayInfo::GetModularFeatureName());
		return DisplayInfo.GetAxisColor(Axis);
	}

	if (Axis == EAxisList::X || Axis == EAxisList::Forward)
	{
		return FLinearColor(0.594f, 0.0197f, 0.0f);
	}
	else if (Axis == EAxisList::Y || Axis == EAxisList::Left)
	{
		return FLinearColor(0.1349f, 0.3959f, 0.0f);
	}
	else if (Axis == EAxisList::Z || Axis == EAxisList::Up)
	{
		return FLinearColor(0.0251f, 0.207f, 0.85f);
	}

	ensureMsgf(false, TEXT("Unsupported Axis: %d"), Axis);

	return FLinearColor::Black;
}

bool AxisDisplayInfo::UseForwardRightUpDisplayNames()
{
	if (IModularFeatures::Get().IsModularFeatureAvailable(IAxisDisplayInfo::GetModularFeatureName()))
	{
		IAxisDisplayInfo& DisplayInfo = IModularFeatures::Get().GetModularFeature<IAxisDisplayInfo>(IAxisDisplayInfo::GetModularFeatureName());
		return DisplayInfo.UseForwardRightUpDisplayNames();
	}

	return false;
}

#undef LOCTEXT_NAMESPACE
