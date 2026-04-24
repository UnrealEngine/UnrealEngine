// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "UObject/NameTypes.h"

namespace UE::Editor::DataStorage::ActorCompatibility
{
	/** Name of the table that holds actor rows. */
	inline const FName StandardActorTableName = "Editor_StandardActorTable";

	/** Name of the table that holds actor component rows. */
	inline const FName ActorComponentTableName = "Editor_ActorComponentTable";
}
