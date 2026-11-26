// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/Function.h"

class ICookedPackageWriter;
class ITargetPlatform;

namespace UE::Cook
{

/**
 * What a cook server uses from outside itself. A default-constructed environment is the production one;
 * tests replace members to cook without disk or services.
 */
struct FCookEnvironment
{
	/**
	 * Creates the store a platform's cooked packages are committed to, in place of Zen or loose files.
	 * The writer has to keep oplog attachments: the server cooks incrementally against it.
	 */
	TFunction<ICookedPackageWriter*(const ITargetPlatform*)> CreatePackageWriter;
};

}
