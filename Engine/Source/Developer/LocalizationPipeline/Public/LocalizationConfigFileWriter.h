// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/Tuple.h"

#define UE_API LOCALIZATIONPIPELINE_API

namespace UE::Localization::Pipeline
{

/** What a config line does to any value already under its key. */
enum class EConfigLineAction : uint8
{
	/** Key=Value - replaces whatever was there. Everything generated here is a Set. */
	Set,
	/** +Key=Value - appends to an array. */
	Add,
	/** !Key=Value - removes the key entirely. */
	RemoveKey,
	/** -Key=Value - removes one value from an array. */
	RemoveKeyValue,
};

/** One key/value line of a config file section. */
struct FConfigFileLine
{
	EConfigLineAction Action = EConfigLineAction::Set;
	FString Key;
	FString Value;
};

/** One section of a config file, holding its lines in the order they were added. */
struct FConfigFileSection
{
	FString Name;

	/** Ordered, and duplicate keys are allowed: an array-valued key is several lines sharing a name. */
	TArray<FConfigFileLine> Lines;

	UE_API void AddValue(const FString& Key, const FString& Value);
	UE_API void AddValue(const FString& Key, bool bValue);

	/** For a string literal, which would otherwise convert to bool and pick the overload above. */
	void AddValue(const FString& Key, const TCHAR* Value)
	{
		AddValue(Key, FString(Value));
	}
	UE_API void AddValues(const FString& Key, TConstArrayView<FString> Values);
};

/** A localization config file being built up for writing. Not FConfigFile: these are written for the gather
 * steps to read back, and FConfigFile gives no control over line order or duplicate keys, which both matter. */
class FLocalizationConfigFile
{
public:
	FLocalizationConfigFile() = default;
	explicit FLocalizationConfigFile(FString InName)
		: Name(MoveTemp(InName))
	{
	}

	const FString& GetName() const
	{
		return Name;
	}

	void SetName(FString InName)
	{
		Name = MoveTemp(InName);
	}

	UE_API FConfigFileSection& FindOrAddSection(const FString& SectionName);

	bool IsEmpty() const
	{
		return Sections.IsEmpty();
	}

	const TArray<FConfigFileSection>& GetSections() const
	{
		return Sections;
	}

	/** Reads a config file from disk. False, having logged, if it cannot be read. */
	UE_API bool Load(const FString& FilePath);

	/** A copy with each placeholder replaced wherever it appears in a value. Keys are the schema and are never substituted. */
	UE_API FLocalizationConfigFile ReplacePlaceholders(const TMap<FString, FString>& Replacements) const;

	/** Writes the file out, normalising separators to forward slashes so the same generated file does not differ
	 * by which platform generated it. */
	UE_API bool Write(const FString& FilePath) const;

private:
	FString Name;
	TArray<FConfigFileSection> Sections;
};

}

#undef UE_API
