// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RapidJsonIncludes.h"
#include "Misc/Optional.h"
#include "Containers/StringView.h"
#include "Templates/ValueOrError.h"

/**
 * Helper functions for reading from RapidJSON into unreal types
 */
namespace UE {
namespace Json {

	// types that use TCHAR
	using FDocument = rapidjson::GenericDocument<rapidjson::UTF16<TCHAR>, rapidjson::CrtAllocator>;
	using FValue = FDocument::ValueType;
	using FConstObject = FValue::ConstObject;
	using FConstArray = FValue::ConstArray;
	using FMember = FValue::Member;

	/**
	 * Attempts to read a boolean with a specified name.
	 * 
	 * Returns the value, if found and matches the type explicitly
	 */
	JSON_API TOptional<bool> GetBoolField(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Attempts to read an int32 with a specified name.
	 * 
	 * Returns the value, if found and matches the type explicitly
	 */
	JSON_API TOptional<int32> GetInt32Field(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Attempts to read an uint32 with a specified name.
	 * 
	 * Returns the value, if found and matches the type explicitly
	 */
	JSON_API TOptional<uint32> GetUint32Field(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Attempts to read an int64 with a specified name.
	 * 
	 * Returns the value, if found and matches the type explicitly
	 */
	JSON_API TOptional<int64> GetInt64Field(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Attempts to read an uint64 with a specified name.
	 * 
	 * Returns the value, if found and matches the type explicitly
	 */
	JSON_API TOptional<uint64> GetUint64Field(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Attempts to read an double with a specified name.
	 * 
	 * Returns the value, if found and matches the type explicitly
	 */
	JSON_API TOptional<double> GetDoubleField(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Attempts to read a string with a specified name
	 * 
	 * Returns the value, if found and matches the type explicitly
	 */
	JSON_API TOptional<FStringView> GetStringField(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Attempts to parse an enum from a string with a specified name
	 * 
	 * Returns the value, if found and matches the type explicitly
	 */
	template<typename TEnum>
	inline TOptional<TEnum> GetEnumField(FConstObject Object, const TCHAR* FieldName)
	{
		TEnum Value;
		TOptional<FStringView> StringView = GetStringField(Object, FieldName);

		if (StringView.IsSet() && LexTryParseString(Value, *StringView))
		{
			return Value;
		}

		return {};
	}

	/**
	 * Attempts to find an object with the specified namennn
	 * 
	 * Returns a valid object ref if the field was found and it matches an object.
	 */
	JSON_API TOptional<FConstObject> GetObjectField(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Attempts to find an array with the specified name
	 * 
	 * Returns a valid array ref if the field was found and it matches an array
	 */
	JSON_API TOptional<FConstArray> GetArrayField(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Returns true if a field exists that is a null type
	 */
	JSON_API bool HasNullField(FConstObject Object, const TCHAR* FieldName);

	/**
	 * Returns the root object, if that was the root type for the document
	 */
	JSON_API TOptional<FConstObject> GetRootObject(const FDocument& Document);

	struct FParseError
	{
		rapidjson::ParseErrorCode ErrorCode = rapidjson::kParseErrorNone;
		size_t Offset = 0;

		/**
		 * Create a user-readable error message. Takes the source text paramter to find the line number from the offset
		 */
		JSON_API FString CreateMessage(const FStringView JsonText) const;
	};

	/**
	 * Parse RapidJSON with default flags
	 */
	JSON_API TValueOrError<FDocument, FParseError> Parse(const FStringView JsonText);

	/**
	 * Parse RapidJSON with default flags, into destructible memory, to reduce allocation counts.
	 * 
	 * JsonText must be a zero terminated string per the rapidjson documentation
	 */
	JSON_API TValueOrError<FDocument, FParseError> ParseInPlace(TArrayView<TCHAR> JsonText);

	/**
	 * Return a string representation of type name, for debug logging purposes
	 */
	JSON_API const TCHAR* GetValueTypeName(const FValue& Value);
}
}
