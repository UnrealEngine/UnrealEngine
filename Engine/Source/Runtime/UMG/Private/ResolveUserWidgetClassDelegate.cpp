// Copyright Epic Games, Inc. All Rights Reserved.

#include "Blueprint/ResolveUserWidgetClassDelegate.h"

namespace UE::UMG::Variants::Private
{
	static FResolveUserWidgetClassDelegateSignature GResolveUserWidgetClassDelegate;
}

FResolveUserWidgetClassDelegateSignature& FResolveUserWidgetClassDelegate::Get()
{
	return UE::UMG::Variants::Private::GResolveUserWidgetClassDelegate;
}

bool FResolveUserWidgetClassDelegate::IsBound()
{
	return UE::UMG::Variants::Private::GResolveUserWidgetClassDelegate.IsBound();
}

UClass* FResolveUserWidgetClassDelegate::Execute(UClass* RequestedClass, UWorld* World, ULocalPlayer* LocalPlayer)
{
	if (UE::UMG::Variants::Private::GResolveUserWidgetClassDelegate.IsBound())
	{
		return UE::UMG::Variants::Private::GResolveUserWidgetClassDelegate.Execute(RequestedClass, World, LocalPlayer);
	}
	return RequestedClass;
}
