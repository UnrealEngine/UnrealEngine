// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JSON/VerseJSON.h"
#include "rapidjson/reader.h"

#include <limits>

namespace verse
{

TOptional<value::FObjectType> value::AsObject() const
{
	if (Value.IsType<FObjectType>())
	{
		return Value.Get<FObjectType>();
	}
	return NullOpt;
}

TOptional<value::FArrayType> value::AsArray() const
{
	if (Value.IsType<FArrayType>())
	{
		return Value.Get<FArrayType>();
	}
	return NullOpt;
}

TOptional<int64> value::AsInt() const
{
	if (Value.IsType<int64>())
	{
		return Value.Get<int64>();
	}
	else if (Value.IsType<uint64>())
	{
		if (Value.Get<uint64>() <= static_cast<uint64_t>(std::numeric_limits<int64>::max()))
		{
			return static_cast<int64>(Value.Get<uint64>());
		}
		else
		{
			return std::numeric_limits<int64>::max();
		}
	}
	else if (Value.IsType<double>())
	{
		// fail if Value is outside range of int64?
		return static_cast<int64>(Value.Get<double>());
	}
	return NullOpt;
}

TOptional<double> value::AsFloat() const
{
	if (Value.IsType<double>())
	{
		return Value.Get<double>();
	}
	else if (Value.IsType<int64>())
	{
		// fail if the conversion would be lossy?
		return static_cast<double>(Value.Get<int64>());
	}
	else if (Value.IsType<uint64>())
	{
		return static_cast<double>(Value.Get<uint64>());
	}
	return NullOpt;
}

TOptional<string> value::AsString() const
{
	if (Value.IsType<string>())
	{
		return Value.Get<string>();
	}
	return NullOpt;
}

TOptional<bool> value::AsBool() const
{
	if (Value.IsType<bool>())
	{
		return Value.Get<bool>();
	}
	return NullOpt;
}

TOptional<EVerseTrue> value::AsNull() const
{
	if (Value.IsType<FNullTag>())
	{
		return EVerseTrue::Value;
	}
	return NullOpt;
}

class value::FValueConstructor
{
public:
	bool Null()
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Emplace<FNullTag>();

		return FinalizeValue(NewValue);
	}

	bool Bool(bool BoolValue)
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Set<bool>(BoolValue);

		return FinalizeValue(NewValue);
	}

	bool Int(int IntValue)
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Set<int64>(IntValue);

		return FinalizeValue(NewValue);
	}

	bool Uint(int UintValue)
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Set<int64>(UintValue);

		return FinalizeValue(NewValue);
	}

	bool Int64(int64_t Int64Value)
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Set<int64>(Int64Value);

		return FinalizeValue(NewValue);
	}

	bool Uint64(uint64_t Uint64Value)
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Set<uint64>(Uint64Value);

		return FinalizeValue(NewValue);
	}

	bool Double(double DoubleValue)
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Set<double>(DoubleValue);

		return FinalizeValue(NewValue);
	}

	bool String(const char* StringValue, rapidjson::SizeType Length, bool)
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Emplace<string>(FUtf8String::ConstructFromPtrSize(StringValue, Length));

		return FinalizeValue(NewValue);
	}

	bool RawNumber(const char*, rapidjson::SizeType, bool)
	{
		// should not be hit, only used with kParseNumbersAsStringsFlag, which we do not use
		checkNoEntry();
		return true;
	}

	bool StartObject()
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Emplace<value::FObjectType>();
		ValueStack.Push(NewValue);

		return true;
	}

	bool Key(const char* KeyString, rapidjson::SizeType Length, bool)
	{
		KeyStack.Push(FUtf8String::ConstructFromPtrSize(KeyString, Length));

		return true;
	}

	bool EndObject(rapidjson::SizeType MemberCount)
	{
		value* ObjectValue = ValueStack.Pop();
		check(ObjectValue->Value.IsType<FObjectType>())

		return FinalizeValue(ObjectValue);
	}

	bool StartArray()
	{
		value* NewValue = NewObject<value>();
		NewValue->Value.Emplace<FArrayType>();
		ValueStack.Push(NewValue);

		return true;
	}

	bool EndArray(rapidjson::SizeType ElementCount)
	{
		value* ArrayValue = ValueStack.Pop();
		check(ArrayValue->Value.IsType<FArrayType>());
		
		return FinalizeValue(ArrayValue);
	}

	value* GetRootValue() 
	{
		check(ValueStack.IsEmpty() && KeyStack.IsEmpty());
		return RootValue;
	}

private:
	bool FinalizeValue(value* NewValue)
	{
		if (ValueStack.IsEmpty())
		{
			// this is the root value
			RootValue = NewValue;
			return true;
		}

		value* OuterValue = ValueStack.Last();

		if (OuterValue->Value.IsType<FObjectType>())
		{
			check(!KeyStack.IsEmpty())
			OuterValue->Value.Get<value::FObjectType>().Emplace(KeyStack.Pop(), NewValue);
		}
		else if (OuterValue->Value.IsType<value::FArrayType>())
		{
			OuterValue->Value.Get<value::FArrayType>().Add(NewValue);
		}
		else
		{
			// error
			return false;
		}

		return true;
	}

	value* RootValue = nullptr;
	TArray<string> KeyStack;
	TArray<value*> ValueStack;
};

value* value::Parse(const string& JsonString)
{
	FValueConstructor ValueConstructor;

	rapidjson::Reader JsonReader;
	rapidjson::StringStream Stream(reinterpret_cast<const char*>(*JsonString));

	JsonReader.Parse(Stream, ValueConstructor);

	if (JsonReader.HasParseError() || ValueConstructor.GetRootValue() == nullptr)
	{
		return nullptr;
	}

	return ValueConstructor.GetRootValue();
}

namespace JSON
{

TOptional<TNonNullPtr<value>> Parse(const string& JsonString)
{
	if (value* Value = value::Parse(JsonString))
	{
		return TNonNullPtr<value>(Value);
	}

	return NullOpt;
}

} // namespace JSON

} // namespace verse
