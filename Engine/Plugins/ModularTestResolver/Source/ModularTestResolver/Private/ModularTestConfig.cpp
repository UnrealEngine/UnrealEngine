// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModularTestConfig.h"

bool FModularTestConfig::IsValid() const
{
	return Entries.ContainsByPredicate([](const FModularTestConfigEntry& Entry)
	{
		return Entry.IsValid();
	});
}

const FModularTestConfigEntry* FModularTestConfig::FindMatchingEntry(const FModularTestUnresolvedPluginRef& TestCompanion) const
{
	if (!TestCompanion.IsEmpty())
	{
		for (const FModularTestConfigEntry& Entry : Entries)
		{
			if (Entry.TestPlugin == TestCompanion)
			{
				return &Entry;
			}
		}
	}
	return nullptr;
}
