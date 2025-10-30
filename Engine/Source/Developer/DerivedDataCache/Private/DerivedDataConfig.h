// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/StringFwd.h"
#include "Containers/StringView.h"
#include "Templates/FunctionWithContext.h"

namespace UE::DerivedData::Config
{

/**
 * Iterates fields of a config string in the form (Name1=Value1, Name2=Value2, Name3=(X=1, Y=2, Z=3), ValueOnly).
 *
 * Names must contain only [A-Za-z0-9_].
 * Strings with spaces or quotes must be quoted and escaped: (Description="A \"real\" description...")
 * Values that are a name and config are explicitly supported: (Node=Point(X=1, Y=2, Z=3), ValueOnly(Name="Test"))
 */
class FConfigIterator
{
public:
	explicit FConfigIterator(FStringView Config);

	FConfigIterator& operator++();

	inline bool HasError() const { return bError; }
	inline explicit operator bool() const { return !bAtEnd; }
	inline const FStringView& GetName() const { return Name; }
	inline const FStringView& GetValue() const { return Value; }

private:
	FStringView Tail;
	FStringView Name;
	FStringView Value;
	bool bAtEnd = false;
	bool bError = false;
	bool bLastField = false;
};

/**
 * Returns the possibly-quoted string, with quotes removed and escapes processed.
 *
 * @param String       View of a string that may be surrounded by quotes and may contain escaped characters.
 * @param OutScratch   Builder to use as scratch space when processing escape sequences.
 * @return A view into String if there are no escapes, and a view into OutScratch otherwise.
 */
[[nodiscard]] FStringView ParseQuotedString(FStringView String, FStringBuilderBase& OutScratch);

/** Finds the first field in Config matching Name case-insensitively. */
[[nodiscard]] bool FindFirstFieldValue(FStringView Config, FStringView Name, FStringView& OutValue);

/** Visits every field in Config matching Name case-insensitively. */
[[nodiscard]] bool VisitFieldValues(FStringView Config, FStringView Name, TFunctionWithContext<void (FStringView)> OnValue);

/** Splits "Name(Config)" to ("Name", "(Config)"), "Name" to ("Name", ""), "(Config)" to ("", "(Config)"). */
[[nodiscard]] bool TrySplitNameAndConfig(FStringView Value, FStringView& OutName, FStringView& OutConfig);

/** Appends "Name=Value", or "Name" if Value is empty, with extra whitespace removed from any valid nested objects. */
void AppendConfig(FStringBuilderBase& OutConfig, FStringView Name, FStringView Value);

} // UE::DerivedData::Config

namespace UE::DerivedData
{

/**
* Finds the configuration for a cache graph.
*
* @param GraphName   Name of the cache graph, which is compared case-insensitively.
* @param OutConfig   Appended with the configuration for the cache graph if it is found.
* @return True if the configuration was found, otherwise false.
*/
bool TryFindCacheGraphConfig(const TCHAR* GraphName, FStringBuilderBase& OutConfig);

/**
 * Finds the configuration for a cache store, optionally within a specific cache graph.
 *
 * The optional cache graph may contain configuration overrides for the cache store.
 * The configuration is appended to OutConfig from most-derived to least-derived,
 * such that FParse::Value() will see override values before base values.
 *
 * @param StoreName   Name of the cache store, which is compared case-insensitively.
 * @param GraphName   Name of the cache graph, which is compared case-insensitively, or nullptr.
 * @param OutConfig   Appended with the configuration for the cache store if it is found.
 * @return True if the configuration was found, otherwise false.
 */
bool TryFindCacheStoreConfig(const TCHAR* StoreName, const TCHAR* GraphName, FStringBuilderBase& OutConfig);

} // UE::DerivedData
