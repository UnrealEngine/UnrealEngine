// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/Text3DDefaultRenderingExtension.h"

void UText3DDefaultRenderingExtension::SetCastShadow(bool bInCastShadow)
{
	if (bCastShadow == bInCastShadow)
	{
		return;
	}
	
	bCastShadow = bInCastShadow;
	OnRenderingOptionsChanged();
}

void UText3DDefaultRenderingExtension::SetCastHiddenShadow(bool bInCastShadow)
{
	if (bCastHiddenShadow == bInCastShadow)
	{
		return;
	}
	
	bCastHiddenShadow = bInCastShadow;
	OnRenderingOptionsChanged();
}

#if WITH_EDITOR
void UText3DDefaultRenderingExtension::PostEditChangeProperty(FPropertyChangedEvent& InEvent)
{
	Super::PostEditChangeProperty(InEvent);

	static const TSet<FName> PropertyNames =
	{
		GET_MEMBER_NAME_CHECKED(UText3DDefaultRenderingExtension, bCastShadow),
		GET_MEMBER_NAME_CHECKED(UText3DDefaultRenderingExtension, bCastHiddenShadow)
	};

	if (PropertyNames.Contains(InEvent.GetMemberPropertyName()))
	{
		OnRenderingOptionsChanged();
	}
}
#endif

bool UText3DDefaultRenderingExtension::GetTextCastShadow() const
{
	return GetCastShadow();
}

void UText3DDefaultRenderingExtension::SetTextCastShadow(bool bInValue)
{
	SetCastShadow(bInValue);
}

bool UText3DDefaultRenderingExtension::GetTextCastHiddenShadow() const
{
	return GetCastHiddenShadow();
}

void UText3DDefaultRenderingExtension::SetTextCastHiddenShadow(bool bInValue)
{
	SetCastHiddenShadow(bInValue);
}

void UText3DDefaultRenderingExtension::OnRenderingOptionsChanged()
{
	RequestUpdate(EText3DRendererFlags::Visibility);
}
