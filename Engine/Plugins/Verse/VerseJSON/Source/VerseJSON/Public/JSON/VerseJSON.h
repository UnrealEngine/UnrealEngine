// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/TVariant.h"
#include "VerseString.h"
#include "VerseValue.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseJSON.generated.h"

namespace verse
{

struct FNullTag {};

UCLASS(Verse = (name = "value"))
class value : public UObject
{
	GENERATED_BODY()

public:
	using FObjectType = TMap<string, TNonNullPtr<value>>;
	using FArrayType = TArray<TNonNullPtr<value>>;

	// Verse API
	UFUNCTION(Verse = (verse_callable, decides))
	TOptional<TMap<verse::string, TNonNullPtr<verse::value>>> AsObject() const;

	UFUNCTION(Verse = (verse_callable, decides))
	TOptional<TArray<TNonNullPtr<verse::value>>> AsArray() const;

	UFUNCTION(Verse = (verse_callable, decides))
	TOptional<int64> AsInt() const;

	UFUNCTION(Verse = (verse_callable, decides))
	TOptional<double> AsFloat() const;

	UFUNCTION(Verse = (verse_callable, decides))
	TOptional<verse::string> AsString() const;

	UFUNCTION(Verse = (verse_callable, decides))
	TOptional<bool> AsBool() const;

	UFUNCTION(Verse = (verse_callable, decides))
	TOptional<EVerseTrue> AsNull() const;

	// Parse a JSON string into values
	static value* Parse(const string& JSONString);

private:
	class FValueConstructor;

	using FValueVariant = TVariant<
		FObjectType,	// object
		FArrayType,		// array
		uint64,			// number as uint64
		int64,			// number as int64
		double,			// number as double
		string,			// string
		bool,			// bool
		FNullTag		// null
	>;
	FValueVariant Value;
};

namespace JSON
{

VERSEJSON_API TOptional<TNonNullPtr<value>> Parse(string const&);

} // namespace JSON

} // namespace verse
