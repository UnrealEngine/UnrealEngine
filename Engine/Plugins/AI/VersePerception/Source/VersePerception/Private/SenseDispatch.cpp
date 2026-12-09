// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFM.h"
#include "Component.h"
#include "VerseEvent.h"
#include "VerseTuple.h"
#include "VerseValue.h"

#include "VersePerception.Perception.gen.h"

namespace verse
{
namespace Perception
{
	void SignalWake(TNonNullPtr<verse::event> Wake)
	{
		// Signal is no_rollback: defer to commit so an enqueue that rolls back never wakes the loop.
		AutoRTFM::OnCommit([Wake]
		{
			Wake->Signal(FVerseValue(verse::tuple<>{}));
		});
	}

}
}
