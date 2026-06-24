// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

#define UE_API MODULARTESTRESOLVER_API

/**
 * Strongly typed unresolved reference to a modular test.
 * May be the raw plugin name, a Verse path, or any other identifier that a IModularTestResolver can handle.
 */
class FModularTestUnresolvedPluginRef
{
public:
	FModularTestUnresolvedPluginRef() = default;

	explicit FModularTestUnresolvedPluginRef(FString InValue)
		: Value(MoveTemp(InValue))
	{
	}

	bool IsEmpty() const
	{
		return Value.IsEmpty();
	}

	const FString& ToString() const
	{
		return Value;
	}

	friend bool operator==(const FModularTestUnresolvedPluginRef& LHS, const FModularTestUnresolvedPluginRef& RHS)
	{
		return LHS.Value == RHS.Value;
	}

	friend bool operator!=(const FModularTestUnresolvedPluginRef& LHS, const FModularTestUnresolvedPluginRef& RHS)
	{
		return LHS.Value != RHS.Value;
	}

	friend uint32 GetTypeHash(const FModularTestUnresolvedPluginRef& Instance)
	{
		return GetTypeHash(Instance.Value);
	}

private:
	FString Value;
};

/**
 * A single entry in a TestConfig block — identifies one test companion plugin to run.
 */
struct FModularTestConfigEntry
{
	// Plugin name whose tests this entry runs. Required.
	FModularTestUnresolvedPluginRef TestPlugin;

	// Optional suite-class allow-list (U-prefix tolerated).
	TArray<FString> Suites;

	// Optional tag expression composed with the global -TagFilter cmdline.
	FString TagFilter;

	// Companion this entry nests under via "Then"; empty for top-level.
	FModularTestUnresolvedPluginRef DependsOnCompanion;

	bool IsValid() const { return !TestPlugin.IsEmpty(); }
};

/**
 * The full TestConfig for a parent plugin — one or more entries, each naming a test companion.
 */
struct FModularTestConfig
{
	TArray<FModularTestConfigEntry> Entries;

	// Origin label for parser error logs (uplugin path or "<file>:..." for standalone configs).
	FString SourceLabel;

	UE_API bool IsValid() const;

	// First entry whose TestPlugin matches TestCompanion, or null.
	// Parser rejects duplicates so first-match is unambiguous.
	UE_API const FModularTestConfigEntry* FindMatchingEntry(const FModularTestUnresolvedPluginRef& TestCompanion) const;
};

#undef UE_API
