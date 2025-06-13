// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimDetailsNavigableWidgetRegistrar.h"

#include "AnimDetailsProxyManager.h"

namespace UE::ControlRigEditor
{
	FAnimDetailsNavigableWidgetRegistrar::~FAnimDetailsNavigableWidgetRegistrar()
	{
		if (!IsEngineExitRequested() &&
			WeakProxyManager.IsValid() &&
			WeakWidget.IsValid())
		{
			WeakProxyManager->GetNavigableWidgetRegistry().Unregister(WeakWidget.Pin().ToSharedRef());
		}
	}

	void FAnimDetailsNavigableWidgetRegistrar::Register(UAnimDetailsProxyManager& ProxyManager, const TSharedRef<SWidget> Widget)
	{
		if (WeakProxyManager.IsValid() &&
			WeakWidget.IsValid())
		{
			WeakProxyManager->GetNavigableWidgetRegistry().Unregister(WeakWidget.Pin().ToSharedRef());
		}

		ProxyManager.GetNavigableWidgetRegistry().Register(Widget);

		WeakProxyManager = &ProxyManager;
		WeakWidget = Widget;
	}
}
