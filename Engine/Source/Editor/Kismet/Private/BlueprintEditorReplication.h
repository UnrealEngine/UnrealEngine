// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UClass;

namespace UE::Kismet::Private
{
	/** Whether a PIE net driver caches a legacy class replication layout for this class or a descendant. Excludes Iris and RPC-only layouts. */
	bool IsClassUsedByPIEReplication(const UClass* Class);
}
