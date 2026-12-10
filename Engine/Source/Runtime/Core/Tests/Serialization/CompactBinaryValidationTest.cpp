// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Serialization/CompactBinaryValidation.h"

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "IO/IoHash.h"
#include "Memory/MemoryView.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryPackage.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/VarInt.h"
#include "String/Find.h"
#include "Templates/UnrealTemplate.h"
#include "TestHarness.h"

TEST_CASE("System::Core::Serialization::ValidateCompactBinary", "[ApplicationContextMask][SmokeFilter]")
{
	auto Validate = [](std::initializer_list<uint8> Data, ECbFieldType Type = ECbFieldType::HasFieldType) -> ECbValidateError
	{
		return ValidateCompactBinary(MakeMemoryView(Data), ECbValidateMode::All, Type);
	};
	auto ValidateMode = [](std::initializer_list<uint8> Data, ECbValidateMode Mode, ECbFieldType Type = ECbFieldType::HasFieldType) -> ECbValidateError
	{
		return ValidateCompactBinary(MakeMemoryView(Data), Mode, Type);
	};

	auto AddName = [](ECbFieldType Type) -> uint8 { return uint8(Type | ECbFieldType::HasFieldName); };

	constexpr uint8 NullNoName = uint8(ECbFieldType::Null);
	constexpr uint8 NullWithName = uint8(ECbFieldType::Null | ECbFieldType::HasFieldName);
	constexpr uint8 IntNoName = uint8(ECbFieldType::IntegerPositive);
	constexpr uint8 IntWithName = uint8(ECbFieldType::IntegerPositive | ECbFieldType::HasFieldName);

	// Test OutOfBounds
	CHECK(Validate({}) == ECbValidateError::OutOfBounds);
	CHECK(ValidateMode({}, ECbValidateMode::None) == ECbValidateError::None);

	CHECK(Validate({ NullNoName }) == ECbValidateError::None);
	CHECK(Validate({ NullWithName, 1, 'N' }) == ECbValidateError::None);
	CHECK(Validate({ NullWithName }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ NullWithName, 1 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ NullWithName, 0x80 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ NullWithName, 0x80, 128 }) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::Object), 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0 }, ECbFieldType::Object) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Object), 7, NullWithName, 1, 'N', IntWithName, 1, 'I', 0 }) == ECbValidateError::None);
	CHECK(Validate({ 7, NullWithName, 1, 'N', IntWithName, 1, 'I', 0 }, ECbFieldType::Object) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Object) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::Object) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::Object), 1 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 1 }, ECbFieldType::Object) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::Object), 3, AddName(ECbFieldType::Float32), 1, 'N' }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 3, AddName(ECbFieldType::Float32), 1, 'N' }, ECbFieldType::Object) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::UniformObject), 3, NullWithName, 1, 'N' }) == ECbValidateError::None);
	CHECK(Validate({ 3, NullWithName, 1, 'N' }, ECbFieldType::UniformObject) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::UniformObject) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::UniformObject) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::UniformObject), 1 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 1 }, ECbFieldType::UniformObject) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::UniformObject), 3, AddName(ECbFieldType::Float32), 1, 'N' }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 3, AddName(ECbFieldType::Float32), 1, 'N' }, ECbFieldType::UniformObject) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::Array), 1, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 1, 0 }, ECbFieldType::Array) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Array), 4, 2, NullNoName, IntNoName, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 4, 2, NullNoName, IntNoName, 0 }, ECbFieldType::Array) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Array) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::Array) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::Array), 1 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 1 }, ECbFieldType::Array) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::Array), 2, 1, uint8(ECbFieldType::Float32) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 2, 1, uint8(ECbFieldType::Float32) }, ECbFieldType::Array) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::UniformArray), 3, 1, IntNoName, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 3, 1, IntNoName, 0 }, ECbFieldType::UniformArray) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::UniformArray) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::UniformArray) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::UniformArray), 1 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 1 }, ECbFieldType::UniformArray) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::UniformArray), 2, 1, uint8(ECbFieldType::Float32) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 2, 1, uint8(ECbFieldType::Float32) }, ECbFieldType::UniformArray) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::Binary), 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0 }, ECbFieldType::Binary) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Binary), 1, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 1, 0 }, ECbFieldType::Binary) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Binary) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::Binary) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::Binary), 1 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 1 }, ECbFieldType::Binary) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::String), 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0 }, ECbFieldType::String) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::String), 1, 'S' }) == ECbValidateError::None);
	CHECK(Validate({ 1, 'S' }, ECbFieldType::String) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::String) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::String) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::String), 1 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 1 }, ECbFieldType::String) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::IntegerPositive), 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0 }, ECbFieldType::IntegerPositive) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::IntegerPositive), 0x80, 0x80 }) == ECbValidateError::None);
	CHECK(Validate({ 0x80, 0x80 }, ECbFieldType::IntegerPositive) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::IntegerPositive) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::IntegerPositive) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::IntegerPositive), 0x80 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0x80 }, ECbFieldType::IntegerPositive) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::IntegerPositive), 0xff, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0xff, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::IntegerPositive) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::IntegerNegative), 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0 }, ECbFieldType::IntegerNegative) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::IntegerNegative), 0x80, 0x80 }) == ECbValidateError::None);
	CHECK(Validate({ 0x80, 0x80 }, ECbFieldType::IntegerNegative) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::IntegerNegative) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::IntegerNegative) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::IntegerNegative), 0x80 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0x80 }, ECbFieldType::IntegerNegative) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::IntegerNegative), 0xff, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0xff, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::IntegerNegative) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::Float32), 0, 0, 0, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0, 0, 0, 0 }, ECbFieldType::Float32) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Float32), 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0, 0, 0 }, ECbFieldType::Float32) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::Float64), 0x3f, 0xff, 0xff, 0xff, 0xf0, 0x00, 0x00, 0x00 }) == ECbValidateError::None);
	CHECK(Validate({ 0x3f, 0xff, 0xff, 0xff, 0xf0, 0x00, 0x00, 0x00 }, ECbFieldType::Float64) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Float64), 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::Float64) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::BoolFalse) }) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::BoolTrue) }) == ECbValidateError::None);

	CHECK(Validate({ uint8(ECbFieldType::ObjectAttachment), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::ObjectAttachment) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::ObjectAttachment), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::ObjectAttachment) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::BinaryAttachment), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::BinaryAttachment) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::BinaryAttachment), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::BinaryAttachment) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::Hash), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::Hash) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Hash), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::Hash) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::Uuid), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::Uuid) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Uuid), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::Uuid) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::DateTime), 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::DateTime) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::DateTime), 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::DateTime) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::TimeSpan), 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::TimeSpan) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::TimeSpan), 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::TimeSpan) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::ObjectId), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::ObjectId) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::ObjectId), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }, ECbFieldType::ObjectId) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::CustomById), 1, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 1, 0 }, ECbFieldType::CustomById) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::CustomById), 2, 0, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 2, 0, 0 }, ECbFieldType::CustomById) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::CustomById), 9, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }) == ECbValidateError::None);
	CHECK(Validate({ 9, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff }, ECbFieldType::CustomById) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::CustomById), 10, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 }) == ECbValidateError::None);
	CHECK(Validate({ 10, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 }, ECbFieldType::CustomById) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::CustomById) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::CustomById) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::CustomById), 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0 }, ECbFieldType::CustomById) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::CustomById), 1, 0x80 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 1, 0x80 }, ECbFieldType::CustomById) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::CustomById), 2, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 2, 0 }, ECbFieldType::CustomById) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::CustomById), 3, 0, 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 3, 0, 0 }, ECbFieldType::CustomById) == ECbValidateError::OutOfBounds);

	CHECK(Validate({ uint8(ECbFieldType::CustomByName), 2, 1, 'A' }) == ECbValidateError::None);
	CHECK(Validate({ 2, 1, 'A' }, ECbFieldType::CustomByName) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::CustomByName), 3, 1, 'A', 0 }) == ECbValidateError::None);
	CHECK(Validate({ 3, 1, 'A', 0 }, ECbFieldType::CustomByName) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::CustomByName) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({}, ECbFieldType::CustomByName) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::CustomByName), 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 0 }, ECbFieldType::CustomByName) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::CustomByName), 1, 0x80 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 1, 0x80 }, ECbFieldType::CustomByName) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::CustomByName), 1, 1 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 1, 1 }, ECbFieldType::CustomByName) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::CustomByName), 3, 1, 'A' }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 3, 1, 'A' }, ECbFieldType::CustomByName) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::CustomByName), 4, 1, 'A', 0 }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ 4, 1, 'A', 0 }, ECbFieldType::CustomByName) == ECbValidateError::OutOfBounds);

	// Test InvalidType
	CHECK(Validate({ uint8(ECbFieldType::ObjectId) + 1 }) == ECbValidateError::InvalidType);
	CHECK(Validate({}, ECbFieldType(uint8(ECbFieldType::ObjectId) + 1)) == ECbValidateError::InvalidType);
	CHECK(Validate({ uint8(ECbFieldType::Null | ECbFieldType::HasFieldType) }) == ECbValidateError::InvalidType);

	CHECK(Validate({}, ECbFieldType::Null) == ECbValidateError::InvalidType);
	CHECK(Validate({}, ECbFieldType::BoolFalse) == ECbValidateError::InvalidType);
	CHECK(Validate({}, ECbFieldType::BoolTrue) == ECbValidateError::InvalidType);

	CHECK(Validate({ uint8(ECbFieldType::UniformArray), 2, 2, NullNoName }) == ECbValidateError::InvalidType);
	CHECK(Validate({ uint8(ECbFieldType::UniformObject), 2, NullNoName, 0 }) == ECbValidateError::InvalidType);

	CHECK(Validate({ uint8(ECbFieldType::CustomByName), 1, 0 }) == ECbValidateError::InvalidType);
	CHECK(Validate({ 1, 0 }, ECbFieldType::CustomByName) == ECbValidateError::InvalidType);

	// Test DuplicateName
	CHECK(Validate({ uint8(ECbFieldType::UniformObject), 7, NullWithName, 1, 'A', 1, 'B', 1, 'A' }) == ECbValidateError::DuplicateName);
	CHECK(Validate({ uint8(ECbFieldType::UniformObject), 7, NullWithName, 1, 'A', 1, 'B', 1, 'a' }) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::UniformObject), 7, NullWithName, 1, 'A', 1, 'B', 1, 'A' }, ECbValidateMode::All & ~ECbValidateMode::Names) == ECbValidateError::None);

	// Test MissingName
	CHECK(Validate({ uint8(ECbFieldType::Object), 3, NullNoName, IntNoName, 0 }) == ECbValidateError::MissingName);
	CHECK(Validate({ uint8(ECbFieldType::UniformObject), 3, IntNoName, 0, 0 }) == ECbValidateError::MissingName);
	CHECK(ValidateMode({ uint8(ECbFieldType::Object), 3, NullNoName, IntNoName, 0 }, ECbValidateMode::All & ~ECbValidateMode::Names) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::UniformObject), 3, IntNoName, 0, 0 }, ECbValidateMode::All & ~ECbValidateMode::Names) == ECbValidateError::None);

	// Test ArrayName
	CHECK(Validate({ uint8(ECbFieldType::Array), 5, 2, NullNoName, NullWithName, 1, 'F' }) == ECbValidateError::ArrayName);
	CHECK(Validate({ uint8(ECbFieldType::UniformArray), 4, 1, NullWithName, 1, 'F' }) == ECbValidateError::ArrayName);
	CHECK(ValidateMode({ uint8(ECbFieldType::Array), 5, 2, NullNoName, NullWithName, 1, 'F' }, ECbValidateMode::All & ~ECbValidateMode::Names) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::UniformArray), 4, 1, NullWithName, 1, 'F' }, ECbValidateMode::All & ~ECbValidateMode::Names) == ECbValidateError::None);

	// Test InvalidString
	// Not tested or implemented yet because the engine does not provide enough UTF-8 functionality.

	// Test InvalidInteger
	CHECK(Validate({ NullWithName, 0x80, 1, 'N' }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::Object), 0xc0, 0, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::Array), 0xe0, 0, 0, 1, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::Array), 5, 0xf0, 0, 0, 0, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::Binary), 0xf8, 0, 0, 0, 0, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::String), 0xfc, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::IntegerPositive), 0xfe, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::IntegerNegative), 0xff, 0, 0, 0, 0, 0, 0, 0, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::Array), 0x80, 1, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::Array), 3, 0xc0, 0, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::Object), 0xe0, 0, 0, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::CustomById), 2, 0x80, 0 }) == ECbValidateError::InvalidInteger);
	CHECK(Validate({ uint8(ECbFieldType::CustomByName), 3, 0x80, 1, 'A' }) == ECbValidateError::InvalidInteger);

	CHECK(ValidateMode({ uint8(ECbFieldType::String), 0x80, 1, 'S' }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::Array), 0xc0, 0, 1, 0 }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::Object), 0xe0, 0, 0, 0 }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::CustomById), 2, 0x80, 0 }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::CustomByName), 3, 0x80, 1, 'A' }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);

	// Test InvalidFloat
	CHECK(Validate({ uint8(ECbFieldType::Float64), 0x3f, 0xff, 0xff, 0xff, 0xf0, 0x00, 0x00, 0x00 }) == ECbValidateError::None); // 1.9999999403953552
	CHECK(Validate({ uint8(ECbFieldType::Float64), 0x47, 0xff, 0xff, 0xff, 0xe0, 0x00, 0x00, 0x00 }) == ECbValidateError::None); // 6.8056469327705771e38
	CHECK(Validate({ uint8(ECbFieldType::Float64), 0x3f, 0xff, 0xff, 0xff, 0xe0, 0x00, 0x00, 0x00 }) == ECbValidateError::InvalidFloat); // 1.9999998807907104
	CHECK(Validate({ uint8(ECbFieldType::Float64), 0x47, 0xef, 0xff, 0xff, 0xe0, 0x00, 0x00, 0x00 }) == ECbValidateError::InvalidFloat); // 3.4028234663852886e38
	CHECK(ValidateMode({ uint8(ECbFieldType::Float64), 0x3f, 0xff, 0xff, 0xff, 0xe0, 0x00, 0x00, 0x00 }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None); // 1.9999998807907104
	CHECK(ValidateMode({ uint8(ECbFieldType::Float64), 0x47, 0xef, 0xff, 0xff, 0xe0, 0x00, 0x00, 0x00 }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None); // 3.4028234663852886e38

	// Test NonUniformObject
	CHECK(Validate({ uint8(ECbFieldType::Object), 3, NullWithName, 1, 'A' }) == ECbValidateError::NonUniformObject);
	CHECK(Validate({ uint8(ECbFieldType::Object), 6, NullWithName, 1, 'A', NullWithName, 1, 'B' }) == ECbValidateError::NonUniformObject);
	CHECK(ValidateMode({ uint8(ECbFieldType::Object), 3, NullWithName, 1, 'A' }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::Object), 6, NullWithName, 1, 'A', NullWithName, 1, 'B' }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);

	// Test NonUniformArray
	CHECK(Validate({ uint8(ECbFieldType::Array), 3, 1, IntNoName, 0 }) == ECbValidateError::NonUniformArray);
	CHECK(Validate({ uint8(ECbFieldType::Array), 5, 2, IntNoName, 1, IntNoName, 2 }) == ECbValidateError::NonUniformArray);
	CHECK(Validate({ uint8(ECbFieldType::Array), 3, 2, NullNoName, NullNoName }) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Array), 3, 2, uint8(ECbFieldType::BoolFalse), uint8(ECbFieldType::BoolFalse) }) == ECbValidateError::None);
	CHECK(Validate({ uint8(ECbFieldType::Array), 3, 2, uint8(ECbFieldType::BoolTrue), uint8(ECbFieldType::BoolTrue) }) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::Array), 3, 1, IntNoName, 0 }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::Array), 5, 2, IntNoName, 1, IntNoName, 2 }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);

	// Test Padding
	CHECK(Validate({ NullNoName, 0 }) == ECbValidateError::Padding);
	CHECK(Validate({ uint8(ECbFieldType::Array), 1, 0, 0 }) == ECbValidateError::Padding);
	CHECK(Validate({ uint8(ECbFieldType::Object), 0, 0 }) == ECbValidateError::Padding);
	CHECK(ValidateMode({ NullNoName, 0 }, ECbValidateMode::All & ~ECbValidateMode::Padding) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::Array), 1, 0, 0 }, ECbValidateMode::All & ~ECbValidateMode::Padding) == ECbValidateError::None);
	CHECK(ValidateMode({ uint8(ECbFieldType::Object), 0, 0 }, ECbValidateMode::All & ~ECbValidateMode::Padding) == ECbValidateError::None);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::CompactBinaryValidationTest
{

static TArray<uint8> SaveBytes(const FCbWriter& Writer)
{
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(IntCastChecked<int32>(Writer.GetSaveSize()));
	Writer.Save(FMutableMemoryView(Bytes.GetData(), Bytes.Num()));
	return Bytes;
}

/** Offset of the element count of the array field whose type byte is at FieldOffset. */
static int32 FindArrayCountOffset(const TArray<uint8>& Bytes, int32 FieldOffset)
{
	const ECbFieldType Type = ECbFieldType(Bytes[FieldOffset]);
	int32 Offset = FieldOffset + 1;
	if (FCbFieldType::HasFieldName(Type))
	{
		uint32 NameLenByteCount = 0;
		const uint64 NameLen = ReadVarUInt(&Bytes[Offset], NameLenByteCount);
		Offset += IntCastChecked<int32>(NameLenByteCount + NameLen);
	}
	return Offset + MeasureVarUInt(&Bytes[Offset]);
}

/** Offset of the type byte of the named field with a single-byte name length. */
static int32 FindNamedField(const TArray<uint8>& Bytes, FUtf8StringView Name)
{
	const int32 NameAt = UE::String::FindFirst(FUtf8StringView(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num()), Name);
	REQUIRE(NameAt >= 2);
	return NameAt - 2;
}

/** Overwrite the count at CountOffset with one of the same encoded size. */
static void PatchCount(TArray<uint8>& Bytes, int32 CountOffset, uint64 NewCount)
{
	REQUIRE(MeasureVarUInt(NewCount) == MeasureVarUInt(&Bytes[CountOffset]));
	WriteVarUInt(NewCount, &Bytes[CountOffset]);
}

} // UE::CompactBinaryValidationTest

TEST_CASE("System::Core::Serialization::ValidateCompactBinary::ArrayCount", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::CompactBinaryValidationTest;

	SECTION("UniformIntegers")
	{
		FCbWriter Writer;
		Writer.BeginArray();
		Writer << uint32(1) << uint32(2) << uint32(3);
		Writer.EndArray();
		TArray<uint8> Bytes = SaveBytes(Writer);
		REQUIRE(FCbFieldType::GetType(ECbFieldType(Bytes[0])) == ECbFieldType::UniformArray);
		const int32 CountAt = FindArrayCountOffset(Bytes, 0);

		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::None);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::All) == ECbValidateError::None);

		PatchCount(Bytes, CountAt, 2);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::InvalidArrayCount);
		CHECK(EnumHasAllFlags(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::All), ECbValidateError::InvalidArrayCount));

		PatchCount(Bytes, CountAt, 0);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::InvalidArrayCount);

		PatchCount(Bytes, CountAt, 4);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::OutOfBounds);

		PatchCount(Bytes, CountAt, 3);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::None);
	}

	SECTION("NonUniform")
	{
		FCbWriter Writer;
		Writer.BeginArray();
		Writer.AddInteger(uint32(1));
		Writer.AddString(UTF8TEXTVIEW("two"));
		Writer.AddFloat(3.5);
		Writer.AddInteger(uint32(4));
		Writer.EndArray();
		TArray<uint8> Bytes = SaveBytes(Writer);
		REQUIRE(FCbFieldType::GetType(ECbFieldType(Bytes[0])) == ECbFieldType::Array);
		const int32 CountAt = FindArrayCountOffset(Bytes, 0);

		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::All) == ECbValidateError::None);

		for (uint64 ShortCount = 0; ShortCount < 4; ++ShortCount)
		{
			PatchCount(Bytes, CountAt, ShortCount);
			CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::InvalidArrayCount);
		}

		// One more than the actual count, but still within the payload size: found by visiting the elements.
		PatchCount(Bytes, CountAt, 5);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::OutOfBounds);

		// More elements than payload bytes: rejected without visiting the elements.
		PatchCount(Bytes, CountAt, 127);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::OutOfBounds);

		PatchCount(Bytes, CountAt, 4);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::All) == ECbValidateError::None);
	}

	SECTION("UniformFixedSize")
	{
		FCbWriter Writer;
		Writer.BeginArray();
		for (uint32 Index = 0; Index < 3; ++Index)
		{
			Writer.AddHash(FIoHash::HashBuffer(&Index, sizeof(Index)));
		}
		Writer.EndArray();
		TArray<uint8> Bytes = SaveBytes(Writer);
		REQUIRE(FCbFieldType::GetType(ECbFieldType(Bytes[0])) == ECbFieldType::UniformArray);
		const int32 CountAt = FindArrayCountOffset(Bytes, 0);

		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::All) == ECbValidateError::None);

		PatchCount(Bytes, CountAt, 2);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::InvalidArrayCount);

		PatchCount(Bytes, CountAt, 4);
		CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::OutOfBounds);
	}

	SECTION("CountExceedsPayload")
	{
		// A non-uniform array declaring the largest possible count with a single one-byte field.
		// Must be rejected without visiting that many elements.
		const uint8 Data[] = { uint8(ECbFieldType::Array), 10, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, uint8(ECbFieldType::Null) };
		CHECK(FCbFieldView(Data).AsArrayView().Num() == MAX_uint64);
		CHECK(ValidateCompactBinary(MakeMemoryView(Data), ECbValidateMode::Default) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinary(MakeMemoryView(Data), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
	}

	SECTION("UniformEmptyPayload")
	{
		// Uniform arrays whose element type is encoded in zero bytes cannot be iterated, so the
		// validator rejects them for any non-zero count. That result must not cost one step per
		// declared element.
		for (const ECbFieldType ElementType : { ECbFieldType::Null, ECbFieldType::BoolFalse, ECbFieldType::BoolTrue })
		{
			const uint8 Huge[] = { uint8(ECbFieldType::UniformArray), 10, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, uint8(ElementType) };
			CHECK(FCbFieldView(Huge).AsArrayView().Num() == MAX_uint64);
			CHECK(ValidateCompactBinary(MakeMemoryView(Huge), ECbValidateMode::Default) == ECbValidateError::InvalidType);
			CHECK(ValidateCompactBinary(MakeMemoryView(Huge), ECbValidateMode::All) == ECbValidateError::InvalidType);

			const uint8 One[] = { uint8(ECbFieldType::UniformArray), 2, 1, uint8(ElementType) };
			CHECK(ValidateCompactBinary(MakeMemoryView(One), ECbValidateMode::Default) == ECbValidateError::InvalidType);

			const uint8 Empty[] = { uint8(ECbFieldType::UniformArray), 2, 0, uint8(ElementType) };
			CHECK(ValidateCompactBinary(MakeMemoryView(Empty), ECbValidateMode::Default) == ECbValidateError::None);

			const uint8 EmptyWithTrailing[] = { uint8(ECbFieldType::UniformArray), 3, 0, uint8(ElementType), uint8(ElementType) };
			CHECK(ValidateCompactBinary(MakeMemoryView(EmptyWithTrailing), ECbValidateMode::Default) == ECbValidateError::InvalidArrayCount);
		}

		// With a name in the element type each element occupies at least the name length, so the
		// count is bounded by the payload.
		const uint8 NamedNull = uint8(ECbFieldType::Null | ECbFieldType::HasFieldName);
		const uint8 Named[] = { uint8(ECbFieldType::UniformArray), 6, 2, NamedNull, 1, 'a', 1, 'b' };
		CHECK(ValidateCompactBinary(MakeMemoryView(Named), ECbValidateMode::Default) == ECbValidateError::None);
		const uint8 NamedHuge[] = { uint8(ECbFieldType::UniformArray), 12, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, NamedNull, 1, 'a' };
		CHECK(ValidateCompactBinary(MakeMemoryView(NamedHuge), ECbValidateMode::Default) == ECbValidateError::OutOfBounds);
	}

	SECTION("Nested")
	{
		FCbWriter Writer;
		Writer.BeginObject();
		Writer.AddString(UTF8TEXTVIEW("id"), UTF8TEXTVIEW("proj1"));
		Writer.BeginObject(UTF8TEXTVIEW("nested"));
		Writer.AddInteger(UTF8TEXTVIEW("count"), uint32(42));
		Writer.BeginArray(UTF8TEXTVIEW("inner"));
		Writer.AddInteger(uint32(1));
		Writer.AddString(UTF8TEXTVIEW("two"));
		Writer.AddInteger(uint32(3));
		Writer.EndArray();
		Writer.EndObject();
		Writer.BeginArray(UTF8TEXTVIEW("items"));
		Writer << uint32(1) << uint32(2) << uint32(3);
		Writer.EndArray();
		Writer.AddInteger(UTF8TEXTVIEW("last"), uint32(7));
		Writer.EndObject();

		const TArray<uint8> Original = SaveBytes(Writer);
		for (const FUtf8StringView ArrayName : { UTF8TEXTVIEW("inner"), UTF8TEXTVIEW("items") })
		{
			TArray<uint8> Bytes = Original;
			CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::All) == ECbValidateError::None);

			PatchCount(Bytes, FindArrayCountOffset(Bytes, FindNamedField(Bytes, ArrayName)), 2);
			CHECK(ValidateCompactBinary(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::InvalidArrayCount);
			CHECK(ValidateCompactBinaryRange(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::InvalidArrayCount);
		}
	}

	SECTION("Range")
	{
		// Two consecutive top-level arrays where only the second has a short count.
		FCbWriter Writer;
		Writer.BeginArray();
		Writer << uint32(1) << uint32(2);
		Writer.EndArray();
		const TArray<uint8> One = SaveBytes(Writer);
		TArray<uint8> Bytes = One;
		Bytes.Append(One);
		const int32 CountAt = One.Num() + FindArrayCountOffset(One, 0);

		CHECK(ValidateCompactBinaryRange(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::None);
		PatchCount(Bytes, CountAt, 1);
		CHECK(ValidateCompactBinaryRange(MakeMemoryView(Bytes), ECbValidateMode::Default) == ECbValidateError::InvalidArrayCount);
	}

	SECTION("Package")
	{
		FCbWriter Writer;
		Writer.BeginObject();
		Writer.BeginArray(UTF8TEXTVIEW("items"));
		Writer << uint32(1) << uint32(2) << uint32(3);
		Writer.EndArray();
		Writer.EndObject();

		FBufferArchive Buffer;
		FCbPackage(Writer.Save().AsObject()).Save(Buffer);
		TArray<uint8> Bytes(Buffer.GetData(), Buffer.Num());
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Bytes), ECbValidateMode::All) == ECbValidateError::None);

		PatchCount(Bytes, FindArrayCountOffset(Bytes, FindNamedField(Bytes, UTF8TEXTVIEW("items"))), 2);
		CHECK(EnumHasAllFlags(ValidateCompactBinaryPackage(MakeMemoryView(Bytes), ECbValidateMode::Default), ECbValidateError::InvalidArrayCount));
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::ValidateCompactBinary::Bounds", "[ApplicationContextMask][SmokeFilter]")
{
	auto Validate = [](std::initializer_list<uint8> Data, ECbValidateMode Mode = ECbValidateMode::Default) -> ECbValidateError
	{
		return ValidateCompactBinary(MakeMemoryView(Data), Mode);
	};
	auto ValidateRange = [](std::initializer_list<uint8> Data, ECbValidateMode Mode = ECbValidateMode::Default) -> ECbValidateError
	{
		return ValidateCompactBinaryRange(MakeMemoryView(Data), Mode);
	};

	auto AddName = [](ECbFieldType Type) -> uint8 { return uint8(Type | ECbFieldType::HasFieldName); };

	constexpr uint8 NullNoName = uint8(ECbFieldType::Null);
	constexpr uint8 IntNoName = uint8(ECbFieldType::IntegerPositive);
	constexpr uint8 BoolFalseNoName = uint8(ECbFieldType::BoolFalse);
	constexpr uint8 ObjectType = uint8(ECbFieldType::Object);
	constexpr uint8 UniformObjectType = uint8(ECbFieldType::UniformObject);
	constexpr uint8 ArrayType = uint8(ECbFieldType::Array);

	SECTION("PayloadSize")
	{
		// An object or array with a payload size larger than the remaining view, even when the
		// fields that do remain are valid.
		CHECK(Validate({ ObjectType, 2, IntNoName, 1 }) == ECbValidateError::None);
		CHECK(Validate({ ObjectType, 5, IntNoName, 1 }) == ECbValidateError::OutOfBounds);
		CHECK(Validate({ ArrayType, 3, 1, IntNoName, 1 }) == ECbValidateError::None);
		CHECK(Validate({ ArrayType, 5, 1, IntNoName, 1 }) == ECbValidateError::OutOfBounds);
		CHECK(Validate({ ObjectType, 7, AddName(ECbFieldType::Array), 1, 'A', 3, 1, IntNoName, 0 }) == ECbValidateError::None);
		CHECK(Validate({ ObjectType, 7, AddName(ECbFieldType::Array), 1, 'A', 4, 1, IntNoName, 0 }) == ECbValidateError::OutOfBounds);
		CHECK(ValidateRange({ IntNoName, 0, ObjectType, 5, IntNoName, 1 }) == ECbValidateError::OutOfBounds);
	}

	SECTION("NestedFailure")
	{
		// A field that fails inside an object or range with bytes remaining after it.
		CHECK(Validate({ UniformObjectType, 4, ArrayType, 0, BoolFalseNoName, IntNoName }) == ECbValidateError::OutOfBounds);
		CHECK(Validate({ ObjectType, 4, ArrayType, 0, NullNoName, NullNoName }) == ECbValidateError::OutOfBounds);
		CHECK(Validate({ ObjectType, 4, ArrayType, 0, NullNoName, NullNoName }, ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateRange({ ArrayType, 0, NullNoName }) == ECbValidateError::OutOfBounds);
		CHECK(ValidateRange({ ArrayType, 0, NullNoName }, ECbValidateMode::All) == ECbValidateError::OutOfBounds);
	}

	SECTION("NameLength")
	{
		const uint8 NamedBoolFalse = AddName(ECbFieldType::BoolFalse);

		CHECK(Validate({ NamedBoolFalse, 0 }) == ECbValidateError::None);
		CHECK(Validate({ NamedBoolFalse, 1, 'a' }) == ECbValidateError::None);
		CHECK(Validate({ ObjectType, 3, NamedBoolFalse, 1, 'a' }) == ECbValidateError::None);
		CHECK(Validate({ UniformObjectType, 3, NamedBoolFalse, 1, 'a' }) == ECbValidateError::None);
		CHECK(ValidateRange({ NamedBoolFalse, 1, 'a', NamedBoolFalse, 1, 'b' }) == ECbValidateError::None);

		// Name lengths that are not in their shortest encoding are rejected in every mode.
		CHECK(Validate({ NamedBoolFalse, 0x80, 0 }) == ECbValidateError::InvalidInteger);
		CHECK(Validate({ NamedBoolFalse, 0x80, 1, 'a' }) == ECbValidateError::InvalidInteger);
		CHECK(Validate({ ObjectType, 4, NamedBoolFalse, 0x80, 1, 'a' }) == ECbValidateError::InvalidInteger);
		CHECK(Validate({ UniformObjectType, 4, NamedBoolFalse, 0x80, 1, 'a' }) == ECbValidateError::InvalidInteger);
		CHECK(ValidateRange({ NamedBoolFalse, 1, 'a', NamedBoolFalse, 0x80, 1, 'b' }) == ECbValidateError::InvalidInteger);
		CHECK(Validate({ NamedBoolFalse, 0x80, 0 }, ECbValidateMode::All) == ECbValidateError::InvalidInteger);

		// Other sizes are measured from their encoding and are only required to be shortest by Format.
		CHECK(Validate({ uint8(ECbFieldType::String), 0x80, 1, 'a' }) == ECbValidateError::None);
		CHECK(Validate({ uint8(ECbFieldType::String), 0x80, 1, 'a' }, ECbValidateMode::Format) == ECbValidateError::InvalidInteger);
		CHECK(Validate({ ObjectType, 0x80, 2, IntNoName, 1 }) == ECbValidateError::None);
		CHECK(Validate({ ArrayType, 0x80, 4, 0x80, 1, IntNoName, 1 }) == ECbValidateError::None);
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::ValidateCompactBinaryRange", "[ApplicationContextMask][SmokeFilter]")
{
	auto Validate = [](std::initializer_list<uint8> Data, ECbValidateMode Mode = ECbValidateMode::All) -> ECbValidateError
	{
		return ValidateCompactBinaryRange(MakeMemoryView(Data), Mode);
	};
	// Test Empty
	CHECK(Validate({}) == ECbValidateError::None);

	// Test Valid
	CHECK(Validate({ uint8(ECbFieldType::Null), uint8(ECbFieldType::Null) }) == ECbValidateError::None);

	// Test Padding
	CHECK(Validate({ uint8(ECbFieldType::Null), 0 }) == ECbValidateError::InvalidType);
	CHECK(Validate({ uint8(ECbFieldType::Null), uint8(ECbFieldType::Binary) }) == ECbValidateError::OutOfBounds);
	CHECK(Validate({ uint8(ECbFieldType::Null), uint8(ECbFieldType::Binary) }, ECbValidateMode::None) == ECbValidateError::None);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::ValidateCompactBinaryAttachment", "[ApplicationContextMask][SmokeFilter]")
{
	auto Validate = [](std::initializer_list<uint8> Data, ECbValidateMode Mode = ECbValidateMode::All) -> ECbValidateError
	{
		return ValidateCompactBinaryAttachment(MakeMemoryView(Data), Mode);
	};

	const uint8 BinaryValue[] = { 0, 1, 2, 3 };
	const FMemoryView BinaryView = MakeMemoryView(BinaryValue);

	// Test Null
	{
		CHECK(Validate({ uint8(ECbFieldType::Binary), 0 }, ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
		CHECK(Validate({ uint8(ECbFieldType::Binary), 0, 0 }, ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::Padding);
		CHECK(Validate({ uint8(ECbFieldType::Binary), 0, 0 }, ECbValidateMode::All & ~(ECbValidateMode::Padding | ECbValidateMode::Package)) == ECbValidateError::None);
	}

	// Test Binary
	{
		FBufferArchive Buffer;
		FCbAttachment(FSharedBuffer::MakeView(MakeMemoryView<uint8>({ 0 }))).Save(Buffer);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::None);
		++Buffer[2];
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageHash);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::PackageHash) == ECbValidateError::None);
		--Buffer[2];
		Buffer.AddZeroed(1);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::Padding);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Padding) == ECbValidateError::None);
		Buffer.Pop(EAllowShrinking::No);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer).Left(1), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer).Left(4), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer).Left(4), ECbValidateMode::None) == ECbValidateError::None);
	}

	// Test Object
	{
		TCbWriter<256> Writer;
		Writer.BeginObject();
		Writer.AddNull(ANSITEXTVIEW("N"));
		Writer.EndObject();
		FBufferArchive Buffer;
		FCbAttachment(Writer.Save().AsObject()).Save(Buffer);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::None);
		++Buffer[2];
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageHash);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::PackageHash) == ECbValidateError::None);
		--Buffer[2];
		Buffer.AddZeroed(1);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::Padding);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Padding) == ECbValidateError::None);
		Buffer.Pop(EAllowShrinking::No);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer).Left(1), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer).Left(8), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer).Left(8), ECbValidateMode::None) == ECbValidateError::None);
	}

	// Test Empty Object
	{
		FBufferArchive Buffer;
		FCbFieldIterator::MakeSingle(FCbObject().AsField()).CopyRangeTo(Buffer);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::None);
	}

	// Test InvalidPackageFormat
	{
		CHECK(Validate({}) == ECbValidateError::InvalidPackageFormat);
		CHECK(Validate({}, ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		FCbWriter Writer;
		Writer.AddBinaryAttachment(FIoHash::HashBuffer(BinaryView));
		Writer.SetName(ANSITEXTVIEW("Name")).AddBinary(BinaryView);
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		FCbWriter Writer;
		Writer.SetName(ANSITEXTVIEW("Name")).AddBinaryAttachment(FIoHash::HashBuffer(BinaryView));
		Writer.AddBinary(BinaryView);
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryAttachment(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::ValidateCompactBinaryPackage", "[ApplicationContextMask][SmokeFilter]")
{
	const uint8 BinaryValue[] = { 0, 1, 2, 3 };
	const FMemoryView BinaryView = MakeMemoryView(BinaryValue);
	const FSharedBuffer BinaryBuffer = FSharedBuffer::MakeView(BinaryView);
	FIoHash BinaryBufferHash = FIoHash::HashBuffer(BinaryBuffer);
	const FCompressedBuffer CompressedBinaryBuffer = FCompressedBuffer::Compress(FSharedBuffer::MakeView(BinaryView));
	
	TCbWriter<32> CommonRootObjectWriter;
	CommonRootObjectWriter.BeginObject();
	CommonRootObjectWriter << "Field" << 42;
	CommonRootObjectWriter.EndObject();
	FCbObject CommonRootObject(CommonRootObjectWriter.Save().AsObject());
	FIoHash CommonRootObjectHash = CommonRootObject.GetHash();

	// Test Null
	{
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView<uint8>({ uint8(ECbFieldType::Null) }), ECbValidateMode::All) == ECbValidateError::None);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView<uint8>({ uint8(ECbFieldType::Null), 0 }), ECbValidateMode::All) == ECbValidateError::Padding);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView<uint8>({ uint8(ECbFieldType::Null), 0 }), ECbValidateMode::All & ~ECbValidateMode::Padding) == ECbValidateError::None);
	}

	// Test Object
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddHash(CommonRootObjectHash);
		Writer.AddObject(CommonRootObject);
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::None);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).LeftChop(34), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).LeftChop(34), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).LeftChop(1), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).LeftChop(1), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
		++Buffer.Last(1);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageHash);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::PackageHash) == ECbValidateError::None);
		--Buffer.Last(1);
		Buffer.AddZeroed(1);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::Padding);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Padding) == ECbValidateError::None);
		Buffer.Pop(EAllowShrinking::No);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).Left(1), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).Left(11), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).Left(11), ECbValidateMode::None) == ECbValidateError::None);
	}

	// Test Object + Attachment
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddHash(CommonRootObjectHash);
		Writer.AddObject(CommonRootObject);
		const uint64 AttachmentOffset = Writer.GetSaveSize();
		Writer.AddBinaryAttachment(BinaryBufferHash);
		Writer.AddBinary(BinaryBuffer);
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::None);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).LeftChop(1), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).LeftChop(1), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
		++Buffer[2];
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageHash);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::PackageHash) == ECbValidateError::None);
		--Buffer[2];
		Buffer.AddZeroed(1);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::Padding);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Padding) == ECbValidateError::None);
		Buffer.Pop(EAllowShrinking::No);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).Left(AttachmentOffset + 1), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).Left(AttachmentOffset + 7), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).Left(AttachmentOffset + 7), ECbValidateMode::None) == ECbValidateError::None);
	}

	// Test Object + Compressed Binary Attachment
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddHash(CommonRootObjectHash);
		Writer.AddObject(CommonRootObject);
		const uint64 AttachmentOffset = Writer.GetSaveSize();
		Writer.AddBinary(CompressedBinaryBuffer.GetCompressed());
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::None);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).LeftChop(1), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).LeftChop(1), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
		++Buffer[2];
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageHash);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::PackageHash) == ECbValidateError::None);
		--Buffer[2];
		Buffer.AddZeroed(1);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::Padding);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Padding) == ECbValidateError::None);
		Buffer.Pop(EAllowShrinking::No);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).Left(AttachmentOffset + 1), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).Left(AttachmentOffset + 7), ECbValidateMode::All) == ECbValidateError::OutOfBounds);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer).Left(AttachmentOffset + 7), ECbValidateMode::None) == ECbValidateError::None);
	}

	// Test InvalidPackageFormat
	{
		CHECK(ValidateCompactBinaryPackage(FMemoryView(), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryPackage(FMemoryView(), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddHash(CommonRootObjectHash);
		Writer.SetName(ANSITEXTVIEW("Name"));
		Writer.AddObject(CommonRootObject);
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.SetName(ANSITEXTVIEW("Name"));
		Writer.AddHash(CommonRootObjectHash);
		Writer.AddObject(CommonRootObject);
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddHash(CommonRootObjectHash);
		Writer.AddObject(CommonRootObject);
		Writer.AddBinaryAttachment(BinaryBufferHash);
		Writer.SetName(ANSITEXTVIEW("Name")).AddBinary(BinaryBuffer);
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::InvalidPackageFormat);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddHash(CommonRootObjectHash);
		Writer.AddObject(CommonRootObject);
		Writer.AddHash(CommonRootObjectHash);
		Writer.AddObject(CommonRootObject);
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::MultiplePackageObjects);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddBinaryAttachment(BinaryBufferHash);
		Writer.AddBinary(BinaryBuffer);
		Writer.AddBinaryAttachment(BinaryBufferHash);
		Writer.AddBinary(BinaryBuffer);
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::DuplicateAttachments);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddBinary(CompressedBinaryBuffer.GetCompressed());
		Writer.AddBinary(CompressedBinaryBuffer.GetCompressed());
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::DuplicateAttachments);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddBinaryAttachment(BinaryBufferHash);
		Writer.AddBinary(BinaryBuffer);
		Writer.AddBinary(CompressedBinaryBuffer.GetCompressed());
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::DuplicateAttachments);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		TCbWriter<32> RootObjectWriter;
		RootObjectWriter.BeginObject();
		RootObjectWriter.EndObject();
		FCbObject NullRootObject(RootObjectWriter.Save().AsObject());
		FIoHash NullRootObjectHash = NullRootObject.GetHash();

		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddHash(NullRootObjectHash);
		Writer.AddObject(NullRootObject);
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::NullPackageObject);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
	{
		FBufferArchive Buffer;
		TCbWriter<256> Writer;
		Writer.AddBinaryAttachment(FIoHash::HashBuffer(FMemoryView()));
		Writer.AddBinary(FMemoryView());
		Writer.AddNull();
		Writer.Save(Buffer);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::NullPackageAttachment);
		CHECK(ValidateCompactBinaryPackage(MakeMemoryView(Buffer), ECbValidateMode::All & ~ECbValidateMode::Package) == ECbValidateError::None);
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#endif // WITH_LOW_LEVEL_TESTS
