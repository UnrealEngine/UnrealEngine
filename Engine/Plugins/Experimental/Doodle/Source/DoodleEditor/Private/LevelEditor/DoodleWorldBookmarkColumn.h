// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "WorldBookmark/IWorldBookmarkModule.h"

class FName;

namespace UE::Doodle
{

/** Id of the doodle column contributed to the World Bookmark browser */
FName GetWorldBookmarkColumnId();

/** Builds the doodle column to hand to IWorldBookmarkModule::RegisterColumn */
UE::WorldBookmark::IWorldBookmarkModule::FColumnEntry MakeWorldBookmarkColumnEntry();

} // UE::Doodle
