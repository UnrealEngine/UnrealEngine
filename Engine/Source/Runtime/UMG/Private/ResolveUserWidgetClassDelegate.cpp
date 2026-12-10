// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
