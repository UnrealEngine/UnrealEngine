// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"
#include "VerseField.h"
#include "VerseType.h"
#include "SceneGraph.streaming_filter.gen.h"

namespace verse
{

/**
 * Base of the classes an entity can name as its streaming filter. See Verse/StreamingFilter.native.verse.
 * Entity streaming only uses the class, as the identity of the filter: it never creates an instance.
 */
class streaming_filter : public UObject
{
	STREAMING_FILTER_DEF();
};

} // verse
