// Copyright Epic Games, Inc. All Rights Reserved.

#include "Effector/Extensions/CEEffectorDelayExtension.h"

#include "Effector/CEEffectorComponent.h"

void UCEEffectorDelayExtension::SetDelayEnabled(bool bInEnabled)
{
	if (bDelayEnabled == bInEnabled)
	{
		return;
	}

	bDelayEnabled = bInEnabled;
	UpdateExtensionParameters();
}

void UCEEffectorDelayExtension::SetDelayInDuration(float InDuration)
{
	InDuration = FMath::Max(InDuration, 0.f);
	if (FMath::IsNearlyEqual(DelayInDuration, InDuration))
	{
		return;
	}

	DelayInDuration = InDuration;
	UpdateExtensionParameters();
}

void UCEEffectorDelayExtension::SetDelayOutDuration(float InDuration)
{
	InDuration = FMath::Max(InDuration, 0.f);
	if (FMath::IsNearlyEqual(DelayOutDuration, InDuration))
	{
		return;
	}

	DelayOutDuration = InDuration;
	UpdateExtensionParameters();	
}

void UCEEffectorDelayExtension::SetDelaySpringFrequency(float InFrequency)
{
	InFrequency = FMath::Max(InFrequency, 1.f);
	if (FMath::IsNearlyEqual(DelaySpringFrequency, InFrequency))
	{
		return;
	}

	DelaySpringFrequency = InFrequency;
	UpdateExtensionParameters();
}

void UCEEffectorDelayExtension::SetDelaySpringFalloff(float InFalloff)
{
	InFalloff = FMath::Max(InFalloff, 1.f);
	if (FMath::IsNearlyEqual(DelaySpringFalloff, InFalloff))
	{
		return;
	}

	DelaySpringFalloff = InFalloff;
	UpdateExtensionParameters();
}

#if WITH_EDITOR
const TCEPropertyChangeDispatcher<UCEEffectorDelayExtension> UCEEffectorDelayExtension::PropertyChangeDispatcher =
{
	{ GET_MEMBER_NAME_CHECKED(UCEEffectorDelayExtension, bDelayEnabled), &UCEEffectorDelayExtension::OnExtensionPropertyChanged },
	{ GET_MEMBER_NAME_CHECKED(UCEEffectorDelayExtension, DelayInDuration), &UCEEffectorDelayExtension::OnExtensionPropertyChanged },
	{ GET_MEMBER_NAME_CHECKED(UCEEffectorDelayExtension, DelaySpringFrequency), &UCEEffectorDelayExtension::OnExtensionPropertyChanged },
	{ GET_MEMBER_NAME_CHECKED(UCEEffectorDelayExtension, DelaySpringFalloff), &UCEEffectorDelayExtension::OnExtensionPropertyChanged }
};

void UCEEffectorDelayExtension::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	PropertyChangeDispatcher.OnPropertyChanged(this, InPropertyChangedEvent);
}
#endif

void UCEEffectorDelayExtension::OnExtensionParametersChanged(UCEEffectorComponent* InComponent)
{
	Super::OnExtensionParametersChanged(InComponent);

	FCEClonerEffectorChannelData& ChannelData = InComponent->GetChannelData();

	if (bDelayEnabled)
	{
		ChannelData.DelayInDuration = DelayInDuration;
		ChannelData.DelayOutDuration = DelayOutDuration;
		ChannelData.DelaySpringFrequency = DelaySpringFrequency * DelayOutDuration;
		ChannelData.DelaySpringFalloff = DelaySpringFalloff;
	}
	else
	{
		ChannelData.DelayInDuration = 0.f;
		ChannelData.DelayOutDuration = 0.f;
	}
}
