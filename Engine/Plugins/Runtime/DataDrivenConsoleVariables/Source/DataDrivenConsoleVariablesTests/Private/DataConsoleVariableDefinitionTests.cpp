// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "CQTest.h"
#include "DataConsoleVariableDefinition.h"

TEST_CLASS(FDataConsoleVariableDefinitionTests, "Plugins.DataDrivenConsoleVariables")
{
	TEST_METHOD(GetSanitizedName_TrimsLeadingAndTrailingWhitespace)
	{
		FDataConsoleVariableDefinition Definition;
		Definition.Name = TEXT("  \t a.MyVariable \r\n ");

		ASSERT_THAT(AreEqual(FString(TEXT("a.MyVariable")), Definition.GetSanitizedName()));
	}

	TEST_METHOD(GetSanitizedName_PreservesInteriorWhitespace)
	{
		FDataConsoleVariableDefinition Definition;
		Definition.Name = TEXT(" a.My Variable ");

		ASSERT_THAT(AreEqual(FString(TEXT("a.My Variable")), Definition.GetSanitizedName()));
	}

	TEST_METHOD(GetSanitizedName_ReturnsEmptyForWhitespaceOnlyName)
	{
		FDataConsoleVariableDefinition Definition;
		Definition.Name = TEXT("  \t ");

		ASSERT_THAT(IsTrue(Definition.GetSanitizedName().IsEmpty()));
	}

	TEST_METHOD(IsValid_IsFalseForUnsetName)
	{
		FDataConsoleVariableDefinition Definition;

		ASSERT_THAT(IsFalse(Definition.IsValid()));
	}

	TEST_METHOD(IsValid_IsFalseForWhitespaceOnlyName)
	{
		FDataConsoleVariableDefinition Definition;
		Definition.Name = TEXT(" \t\r\n ");

		ASSERT_THAT(IsFalse(Definition.IsValid()));
	}

	TEST_METHOD(IsValid_IsTrueForNameNeedingTrimming)
	{
		FDataConsoleVariableDefinition Definition;
		Definition.Name = TEXT("  a.MyVariable  ");

		ASSERT_THAT(IsTrue(Definition.IsValid()));
	}

	TEST_METHOD(DefaultType_IsFloat)
	{
		FDataConsoleVariableDefinition Definition;

		ASSERT_THAT(IsTrue(Definition.Type == EDataConsoleVariableType::Float));
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
