// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class SWidget;
class UAnimDetailsProxyManager;

namespace UE::ControlRigEditor
{
	/** Responsible to handle registration of navigable widgets with the navigable widget registry */
	struct FAnimDetailsNavigableWidgetRegistrar
	{
		~FAnimDetailsNavigableWidgetRegistrar();

		/** Registers a widget with the navigable widget registry */
		void Register(UAnimDetailsProxyManager& ProxyManager, const TSharedRef<SWidget> Widget);

	private:
		TWeakObjectPtr<UAnimDetailsProxyManager> WeakProxyManager;
		TWeakPtr<SWidget> WeakWidget;
	};
}
