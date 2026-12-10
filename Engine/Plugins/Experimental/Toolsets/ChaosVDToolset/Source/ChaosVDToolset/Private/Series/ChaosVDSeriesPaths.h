// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
class FJsonValue;

/**
 * Dotted paths into JSON produced from reflected CVD data.
 *
 * Path syntax: "Source.Field.Field", an array element is "Field[3]", and map entries are object keys.
 */
namespace UE::ChaosVDToolset::Series
{
	enum class EPathValueType : uint8
	{
		Number,
		Bool,
		String,
		Object,
		Array,
		Null
	};

	struct FPathLeaf
	{
		FString Path;
		EPathValueType Type = EPathValueType::Null;
	};

	/** Appends one entry for every value under Object, nodes included, with paths starting at Prefix. */
	void FlattenPaths(const FString& Prefix, const TSharedRef<FJsonObject>& Object, TArray<FPathLeaf>& OutLeaves);

	/** Resolves a path relative to Object. Returns null when any part of it is missing. */
	TSharedPtr<FJsonValue> FindPathValue(const TSharedRef<FJsonObject>& Object, const FString& RelativePath);

	/** Compares two values leaf by leaf: numbers by tolerance, everything else by equality. A missing value differs from a present one. */
	bool ValuesDiffer(const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B, double Tolerance);

	/** Returns the type of a JSON value. */
	EPathValueType GetValueType(const TSharedPtr<FJsonValue>& Value);

	/** Returns the type name used in tool output: "number", "bool", "string", "object", "array" or "null". */
	const TCHAR* GetValueTypeName(EPathValueType Type);
}
