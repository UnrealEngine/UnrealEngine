// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"

#include "Perception.perception_trace_hook.gen.h"

namespace verse
{
	/** Native counterpart of the Verse `perception_trace_hook`, so the trace can find every hook to set its Recording flag and ask for a baseline. */
	class perception_trace_hook : public UObject
	{
		PERCEPTION_TRACE_HOOK_DEF();

	public:
		/** The component this hook belongs to. */
		TVal<TNonNullPtr<verse::component>> Owner{EDefaultConstructNonNullPtr::UnsafeDoNotUse};

		/** True while a Rewind Debugger recording runs. Verse reads it to skip its trace calls. */
		verse::TPtr<bool> Recording;
	};
}
