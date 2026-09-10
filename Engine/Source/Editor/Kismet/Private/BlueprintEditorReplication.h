// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UClass;

namespace UE::Kismet::Private
{
	/** Whether a PIE net driver caches a legacy class replication layout for this class or a descendant. Excludes Iris and RPC-only layouts. */
	bool IsClassUsedByPIEReplication(const UClass* Class);
}
