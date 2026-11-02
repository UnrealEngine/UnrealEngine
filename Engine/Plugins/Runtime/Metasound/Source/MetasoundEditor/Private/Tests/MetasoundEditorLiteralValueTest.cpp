// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MetasoundEditorLiteralValue.h"
#include "MetasoundFrontendLiteral.h"

BEGIN_DEFINE_SPEC(
	FMetaSoundEditorLiteralValueSpec,
	TEXT("Audio.Editor.MetaSoundEditor.LiteralValue"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	const FName FloatType = TEXT("Float");
	const FName IntType = TEXT("Int32");

	void ExpectRejected(const FString& Value, FName DataType)
	{
		FMetasoundFrontendLiteral Literal;
		FString Error;
		TestFalse(FString::Printf(TEXT("'%s' as %s parses"), *Value, *DataType.ToString()),
			Metasound::Editor::TryParseLiteralValue(Value, DataType, Literal, Error));
	}

END_DEFINE_SPEC(FMetaSoundEditorLiteralValueSpec)

void FMetaSoundEditorLiteralValueSpec::Define()
{
	Describe(TEXT("TryParseLiteralValue"), [this]()
	{
		It(TEXT("reads exponent floats"), [this]()
		{
			for (const TPair<FString, float>& Case : TArray<TPair<FString, float>>{
				{ TEXT("1e-5"), 1e-5f }, { TEXT("-2.5E+6"), -2.5e6f }, { TEXT(".5"), 0.5f }, { TEXT("3"), 3.0f } })
			{
				FMetasoundFrontendLiteral Literal;
				FString Error;
				float Parsed = 0.0f;
				if (TestTrue(Case.Key + TEXT(" parses"), Metasound::Editor::TryParseLiteralValue(Case.Key, FloatType, Literal, Error))
					&& TestTrue(Case.Key + TEXT(" is a float"), Literal.TryGet(Parsed)))
				{
					TestEqual(Case.Key, Parsed, Case.Value);
				}
			}
		});

		It(TEXT("rejects a float with no digits in a part"), [this]()
		{
			for (const TCHAR* Value : { TEXT("1e-"), TEXT("1e+"), TEXT("1e"), TEXT("-e5"), TEXT("e5"), TEXT("-"), TEXT("+"), TEXT(".") })
			{
				ExpectRejected(Value, FloatType);
			}
		});

		It(TEXT("rejects an integer with no digits"), [this]()
		{
			for (const TCHAR* Value : { TEXT("-"), TEXT("+") })
			{
				ExpectRejected(Value, IntType);
			}
		});
	});
}

#endif
