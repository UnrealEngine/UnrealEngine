// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseJSON.gen.h"
#include "JSON.value.gen.h"

#include "Misc/TVariant.h"

namespace verse
{

struct FNullTag {};

class value : public UObject
{
	VALUE_DEF();

public:
	using FObjectType = TMap<string, TNonNullPtr<value>>;
	using FArrayType = TArray<TNonNullPtr<value>>;

	// Verse API
	TOptional<FObjectType> AsObject() const;
	TOptional<FArrayType> AsArray() const;
	TOptional<int64> AsInt() const;
	TOptional<double> AsFloat() const;
	TOptional<string> AsString() const;
	TOptional<bool> AsBool() const;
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

TOptional<TNonNullPtr<value>> Parse(string const&);

} // namespace JSON

} // namespace verse
