// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "Serialization/CompactBinaryValidation.h"

#include "Serialization/BufferArchive.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryPackage.h"
#include "Serialization/CompactBinaryWriter.h"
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

	CHECK(ValidateMode({ NullWithName, 0x80, 1, 'N' }, ECbValidateMode::All & ~ECbValidateMode::Format) == ECbValidateError::None);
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
