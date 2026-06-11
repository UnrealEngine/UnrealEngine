// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "EntityTedsRowDestroyStrategy.generated.h"

UENUM()
enum class EEntityTedsRowReinstanceDestroyStrategy : uint8
{
	// Rows survive per-object TearDownForReInstantiation and are removed by the
	// once-per-pass OnObjectsReInstantiated handler.  Old and new rows co-exist while reinstancing.
	PostReinstancing,

	// Rows are removed inside per-object TearDownForReInstantiation. Never a time where
	// old and new rows co-exist
	OnTearDown,
};

#if WITH_EDITOR
namespace UE::Entity::TEDS::Private
{
	EEntityTedsRowReinstanceDestroyStrategy EntityTedsRowDestroyStrategy();
}
#endif // WITH_EDITOR
