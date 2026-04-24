// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/CoreMiscDefines.h"

UE_DEPRECATED_HEADER(5.8,
	"FActorComponentTypeTag has been removed. Use .From(UE::Editor::DataStorage::ActorCompatibility::ActorComponentTableName) "
	"on the query builder to restrict rows to the actor component table.")
