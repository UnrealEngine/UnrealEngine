// Copyright Epic Games, Inc. All Rights Reserved.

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
