// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/FunctionFwd.h"
#include "WFExtensions.h"

class SWidget;

namespace UE::WidgetFinder::Private
{
	/**
	 * Watches, for the widgets that need it, a state that changes without Slate invalidating the widget,
	 * so that the cache extracts those widgets again.
	 * What to watch comes from the extractors: while one reads a widget, between BeginExtraction and EndExtraction,
	 * it tells its watcher what the value it emits depends on, and the watcher keeps what it needs to compare later.
	 * The cache knows this interface only, so a new state to watch is a new watcher and touches nothing else.
	 * Registered with FTraitRegistry::RegisterWatcher. Called on the game thread only.
	 */
	class IWidgetWatcher
	{
	public:
		virtual ~IWidgetWatcher() = default;

		/** The extractors are about to read Widget. */
		virtual void BeginExtraction(const SWidget& Widget) = 0;

		/**
		 * The extractors are done with Widget: what they reported is the state its stored row now reflects,
		 * replacing what an earlier extraction left. A widget they reported nothing for is no longer watched.
		 */
		virtual void EndExtraction(const SWidget& Widget) = 0;

		/**
		 * Calls OnChanged for each live widget whose watched state is no longer the one its row reflects.
		 * Run at the start of every flush, so it reads only the widgets this watcher holds and stays cheap for each.
		 */
		virtual void FindChanged(TFunctionRef<void(const SWidget&)> OnChanged) = 0;

		/**
		 * Widget is out of any painted window, so its attributes are not read and InOutMeta holds what was last read.
		 * A watcher whose state is plain widget state, read without running widget code, replaces its own values here.
		 * Does nothing by default: most state is not safe to read on a widget that is no longer painted.
		 */
		virtual void RefreshUnpainted(const SWidget& Widget, FTraitOutput& InOutMeta)
		{
		}

		/** Widget has no row any more: stop watching it. */
		virtual void Forget(const SWidget& Widget) = 0;

		/** The store was emptied: stop watching every widget. */
		virtual void Reset() = 0;
	};
}
