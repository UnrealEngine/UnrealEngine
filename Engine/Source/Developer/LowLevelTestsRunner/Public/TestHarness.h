// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifndef UE_ENABLE_TESTHARNESS_ENGINE_SUPPORT
#define UE_ENABLE_TESTHARNESS_ENGINE_SUPPORT 1
#endif

#if UE_ENABLE_TESTHARNESS_ENGINE_SUPPORT
#include "CoreTypes.h"
#include "Containers/ContainersFwd.h"
#include "Containers/StringFwd.h"
#include "Templates/TupleFwd.h"

#if PLATFORM_MAC
// Fix type redefinition error of FVector
#include "HAL/PlatformMath.h"
#endif // PLATFORM_MAC

#include <ostream>

LOWLEVELTESTSRUNNER_API std::ostream& operator<<(std::ostream& Stream, const TCHAR* Value);
LOWLEVELTESTSRUNNER_API std::ostream& operator<<(std::ostream& Stream, const FString& Value);
LOWLEVELTESTSRUNNER_API std::ostream& operator<<(std::ostream& Stream, const FAnsiStringView& Value);
LOWLEVELTESTSRUNNER_API std::ostream& operator<<(std::ostream& Stream, const FWideStringView& Value);
LOWLEVELTESTSRUNNER_API std::ostream& operator<<(std::ostream& Stream, const FUtf8StringView& Value);
LOWLEVELTESTSRUNNER_API std::ostream& operator<<(std::ostream& Stream, const FAnsiStringBuilderBase& Value);
LOWLEVELTESTSRUNNER_API std::ostream& operator<<(std::ostream& Stream, const FWideStringBuilderBase& Value);
LOWLEVELTESTSRUNNER_API std::ostream& operator<<(std::ostream& Stream, const FUtf8StringBuilderBase& Value);

enum class ESPMode : uint8;
template <class ObjectType, ESPMode InMode> class TSharedRef;
template <class ObjectType, ESPMode InMode> class TSharedPtr;

template <typename ObjectType, ESPMode Mode>
std::ostream& operator<<(std::ostream& Stream, const TSharedRef<ObjectType, Mode>& Value)
{
	return Stream << &Value.Get();
}

template <typename ObjectType, ESPMode Mode>
std::ostream& operator<<(std::ostream& Stream, const TSharedPtr<ObjectType, Mode>& Value)
{
	return Stream << Value.Get();
}

template <typename KeyT, typename ValueT>
inline bool operator==(const TMap<KeyT, ValueT>& Left, const TMap<KeyT, ValueT>& Right)
{
	bool bIsEqual = Left.Num() == Right.Num();
	if (bIsEqual)
	{
		for (const auto& Pair : Left)
		{
			const ValueT* RightValue = Right.Find(Pair.Key);
			bIsEqual = bIsEqual && RightValue != nullptr && Pair.Value == *RightValue;
		}
	}
	return bIsEqual;
}

#if defined(THIRD_PARTY_INCLUDES_START) && defined(THIRD_PARTY_INCLUDES_END)
THIRD_PARTY_INCLUDES_START
#endif // defined(THIRD_PARTY_INCLUDES_START) && defined(THIRD_PARTY_INCLUDES_END)

#ifdef _MSC_VER
#pragma pack(push, 8)
#pragma warning(push)
#pragma warning(disable: 4005) // 'identifier': macro redefinition
#pragma warning(disable: 4582) // 'type': constructor is not implicitly called
#pragma warning(disable: 4583) // 'type': destructor is not implicitly called
#endif
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_version_macros.hpp>

#if CATCH_VERSION_MAJOR >= 3 && CATCH_VERSION_MINOR >= 11
#include <catch2/internal/catch_unreachable.hpp>
#endif

#ifdef _MSC_VER
#pragma warning(pop)
#pragma pack(pop)
#endif

#if defined(THIRD_PARTY_INCLUDES_START) && defined(THIRD_PARTY_INCLUDES_END)
THIRD_PARTY_INCLUDES_END
#endif // defined(THIRD_PARTY_INCLUDES_START) && defined(THIRD_PARTY_INCLUDES_END)

// Catch2 expands CHECK(A == B) to Catch::Decomposer() <= A == B. PVS-Studio treats a non-member operator<= as returning bool
// even though Decomposer's returns ExprLhs<T>, so every comparison against a constant other than 0 or 1 is reported as V562.
// These apply to every line in the translation unit containing the macro name, so they are scoped to code that includes the test harness.
//-V:CHECK(:562
//-V:CHECK_FALSE(:562
//-V:CHECKED_IF(:562
//-V:CHECKED_ELSE(:562
//-V:CHECK_NOFAIL(:562
//-V:REQUIRE(:562
//-V:REQUIRE_FALSE(:562
//-V:CHECK_EQUAL(:562
//-V:CHECK_NOT_EQUAL(:562
//-V:REQUIRE_EQUAL(:562
//-V:REQUIRE_NOT_EQUAL(:562

#define LLT_CONCAT_(x, y) x##y
#define LLT_CONCAT(x, y) LLT_CONCAT_(x,y)

// Redefine test macros to append module tag if UE_MODULE_NAME is defined
// For example, all Core tests will include the [Core] tag
// Can be disabled by setting TestTargetRules.bWithModuleTags = false
#if UE_LLT_WITH_MODULE_TAGS
#if defined(UE_MODULE_NAME)
	#define LLT_MODULE_TAG "[" UE_MODULE_NAME "]"
#else
	#define LLT_MODULE_TAG ""
#endif

// Override TEST_CASE to automatically inject module tags
#undef TEST_CASE
#undef TEST_CASE_METHOD
#undef METHOD_AS_TEST_CASE
#undef REGISTER_TEST_CASE

// Macro overload dispatchers
#define LLT_GET_MACRO_2(_1, _2, NAME, ...) NAME
#define LLT_GET_MACRO_3(_1, _2, _3, NAME, ...) NAME

// Two-argument TEST_CASE: name and tags
#define TEST_CASE_2(TestName, Tags) INTERNAL_CATCH_TESTCASE(TestName, Tags LLT_MODULE_TAG)
// One-argument TEST_CASE: name only
#define TEST_CASE_1(TestName) INTERNAL_CATCH_TESTCASE(TestName, LLT_MODULE_TAG)
#define TEST_CASE(...) LLT_GET_MACRO_2(__VA_ARGS__, TEST_CASE_2, TEST_CASE_1)(__VA_ARGS__)

// Three-argument TEST_CASE_METHOD: className, name, and tags
#define TEST_CASE_METHOD_3(ClassName, TestName, Tags) INTERNAL_CATCH_TEST_CASE_METHOD(ClassName, TestName, Tags LLT_MODULE_TAG)
// Two-argument TEST_CASE_METHOD: className and name
#define TEST_CASE_METHOD_2(ClassName, TestName) INTERNAL_CATCH_TEST_CASE_METHOD(ClassName, TestName, LLT_MODULE_TAG)
#define TEST_CASE_METHOD(...) LLT_GET_MACRO_3(__VA_ARGS__, TEST_CASE_METHOD_3, TEST_CASE_METHOD_2)(__VA_ARGS__)

// Three-argument METHOD_AS_TEST_CASE: method, name, and tags
#define METHOD_AS_TEST_CASE_3(Method, TestName, Tags) INTERNAL_CATCH_METHOD_AS_TEST_CASE(Method, TestName, Tags LLT_MODULE_TAG)
// Two-argument METHOD_AS_TEST_CASE: method and name
#define METHOD_AS_TEST_CASE_2(Method, TestName) INTERNAL_CATCH_METHOD_AS_TEST_CASE(Method, TestName, LLT_MODULE_TAG)
#define METHOD_AS_TEST_CASE(...) LLT_GET_MACRO_3(__VA_ARGS__, METHOD_AS_TEST_CASE_3, METHOD_AS_TEST_CASE_2)(__VA_ARGS__)

// Three-argument REGISTER_TEST_CASE: function, name, and tags
#define REGISTER_TEST_CASE_3(Function, TestName, Tags) INTERNAL_CATCH_REGISTER_TESTCASE(Function, TestName, Tags LLT_MODULE_TAG)
// Two-argument REGISTER_TEST_CASE: function and name
#define REGISTER_TEST_CASE_2(Function, TestName) INTERNAL_CATCH_REGISTER_TESTCASE(Function, TestName, LLT_MODULE_TAG)
#define REGISTER_TEST_CASE(...) LLT_GET_MACRO_3(__VA_ARGS__, REGISTER_TEST_CASE_3, REGISTER_TEST_CASE_2)(__VA_ARGS__)
#endif // UE_LLT_WITH_MODULE_TAGS

#define DISABLED_TEST_CASE_METHOD_INTERNAL(TestName, ClassName, ...) \
	CATCH_INTERNAL_START_WARNINGS_SUPPRESSION \
	CATCH_INTERNAL_SUPPRESS_GLOBALS_WARNINGS \
	namespace \
	{ \
		struct TestName : INTERNAL_CATCH_REMOVE_PARENS(ClassName) \
		{ \
			void test(); \
		}; \
	} \
	CATCH_INTERNAL_STOP_WARNINGS_SUPPRESSION \
	void TestName::test()

#define DISABLED_TEST_CASE(...) static void LLT_CONCAT(disabled_test_,__LINE__)()
#define DISABLED_TEST_CASE_METHOD(ClassName, ...) \
	DISABLED_TEST_CASE_METHOD_INTERNAL(INTERNAL_CATCH_UNIQUE_NAME( CATCH2_INTERNAL_TEST_ ), ClassName, __VA_ARGS__)
#define DISABLED_SCENARIO(...) static void LLT_CONCAT(disabled_scenario_,__LINE__)()
#define DISABLED_SECTION(...) auto LLT_CONCAT(disabled_section_,__LINE__) = []()

// Tell Catch how to print TTuple<KeyType, ValueType>
template <typename KeyType, typename ValueType>
struct Catch::StringMaker<TTuple<KeyType, ValueType>>
{
	static std::string convert(const TTuple<KeyType, ValueType>& Value)
	{
		return "{ " + StringMaker<KeyType>::convert(Value.Key) + " , " + StringMaker<ValueType>::convert(Value.Value) + " }";
	}
};

#define TEST_CASE_NAMED(ClassName, ...) TEST_CASE(__VA_ARGS__)

#define VERIFY(What, Actual)\
	CAPTURE(What);\
	CHECK(Actual == true)

#define ADD_WARNING(What)\
	WARN(What)

#define ADD_ERROR(What)\
	FAIL_CHECK(What)

#define FAIL_ON_MESSAGE(What)

#define CHECK_EQUAL(Actual, Expected)\
	CHECK(Actual == Expected)

#define CHECK_NOT_EQUAL(Actual, Expected)\
	CHECK(Actual != Expected)

#define CHECK_MESSAGE(What, Value) do { \
	INFO(What); \
	CHECK((Value)==true); \
} while (false)

#define CHECK_FALSE_MESSAGE(What, Value) do { \
	INFO(What); \
	CHECK_FALSE(Value); \
} while (false)

#define REQUIRE_EQUAL(Actual, Expected)\
	REQUIRE(Actual == Expected)

#define REQUIRE_NOT_EQUAL(Actual, Expected)\
	REQUIRE(Actual != Expected)

#define REQUIRE_MESSAGE(What, Value) do { \
	INFO(What); \
	REQUIRE((Value)==true); \
} while (false)

#define TEST_TRUE(What, Value)\
	INFO(What);\
	CHECK((Value)==true)

#define TEST_FALSE(What, Value)\
	INFO(What);\
	CHECK((Value)==false)

#define TEST_IF_EQUAL(What, Actual, Expected)\
	INFO(What);\
	CHECKED_IF(Actual == Expected)

#define TEST_EQUAL(What, Actual, Expected)\
	INFO(What);\
	CHECK((Actual) == (Expected))

#define TEST_EQUAL_STR(What, Expected, Actual)\
	INFO(What);\
	CAPTURE(Actual);\
	CHECK(FCString::Strcmp(ToCStr((Expected)), ToCStr((Actual))) == 0)

#define TEST_NOT_EQUAL(What, Actual, Expected)\
	INFO(What);\
	CHECK((Actual) != (Expected))

#define TEST_NULL(What, Value)\
	INFO(What);\
	CHECK((Value)==nullptr)

#define TEST_NOT_NULL(What, Value)\
	INFO(What);\
	CHECK((Value)!=nullptr)

#define TEST_VALID(What, Value)\
	INFO(What);\
	CHECK(Value.IsValid()==true)

#define TEST_INVALID(What, Value)\
	INFO(What);\
	CHECK(Value.IsValid()==false)

#endif // UE_ENABLE_TESTHARNESS_ENGINE_SUPPORT