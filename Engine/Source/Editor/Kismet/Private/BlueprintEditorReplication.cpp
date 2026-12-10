// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "BlueprintEditorReplication.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/NetDriver.h"
#include "UObject/Class.h"

namespace UE::Kismet::Private
{
bool IsClassUsedByPIEReplication(const UClass* Class)
{
	if (!Class || !GEditor)
	{
		return false;
	}

	// Check every PIE world and named driver, including clients, replay and beacon drivers.
	for (const FWorldContext& Context : GEditor->GetWorldContexts())
	{
		if (Context.WorldType != EWorldType::PIE)
		{
			continue;
		}

		for (const FNamedNetDriver& NamedDriver : Context.ActiveNetDrivers)
		{
			const UNetDriver* NetDriver = NamedDriver.NetDriver;
			if (!NetDriver)
			{
				continue;
			}

			// InEditingMode is queried by many UI bindings. Avoid scanning layouts for the
			// common exact-class case, without caching an answer that can change during PIE.
			if (NetDriver->RepLayoutMap.Contains(Class))
			{
				return true;
			}

			// Legacy replication retains class layouts even for dormant or destroyed instances.
			// A descendant's layout can also reference inherited fields replaced by compilation.
			for (const auto& Entry : NetDriver->RepLayoutMap)
			{
				const UClass* ReplicatedClass = Cast<UClass>(Entry.Key.Get());
				if (ReplicatedClass && ReplicatedClass->IsChildOf(Class))
				{
					return true;
				}
			}
		}
	}

	return false;
}
}
