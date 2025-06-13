// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class SWidget;

namespace UE::ControlRigEditor
{
	class FAnimDetailsNavigableWidgetRegistry
	{
		// Let the registrar register and unregister widgets
		friend struct FAnimDetailsNavigableWidgetRegistrar;

	public:
		/** Returns the next widget given the current, or nullptr if there is no next widget. Useful for navigation */
		const TSharedPtr<SWidget> GetNext(const TSharedRef<SWidget>& Current) const;

	private:
		/** Does a deep test if a widget is truly visible. */
		bool IsWidgetVisible(const TSharedRef<SWidget>& Widget) const;

		/** Registers a widget */
		void Register(const TSharedRef<SWidget>& InWidget);

		/** Unregisters a widget */
		void Unregister(const TSharedRef<SWidget>& InWidget);

		/** The current widgets */
		mutable TArray<TWeakPtr<SWidget>> WeakWidgets;
	};
}
