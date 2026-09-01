// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_LOW_LEVEL_TESTS

#include "stb_preprocess/cond_expr.h"
#include "stb_preprocess/preprocessor.h"
#include "ShaderSource.h"
#include "TestHarness.h"

int TestEvaluate(const char* Expression, int& Result)
{
	return evaluate_integer_constant_expression(const_cast<char*>(Expression), &Result);
}

TEST_CASE("Shaders::ShaderPreprocessor::ConditionalExpression", "[EditorContext][EngineFilter]")
{
	int Result;
	CHECK(TestEvaluate("4+3*2", Result) == 10);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("4+3*2==10", Result) == 1);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("4-3*2", Result) == -2);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("-4/2u", Result) == -2);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("4u-5", Result) == -1);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("4U-5", Result) == -1);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("10000000000000000000000", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("0xffffffff+1", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("0xffffffff*2", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("-2147483647 - 2", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1+=1", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("1+(", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	TestEvaluate("(1+", Result);
	CHECK(Result == CE_RESULT_syntax_error);
	CHECK(TestEvaluate("2/1", Result) == 2);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("1/0", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("1 || 1/0", Result);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("0 || 1/0", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("1 && 1/0", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("0 && 1/0", Result);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("0 ? 1/0 : 2/1", Result);
	CHECK(Result == CE_RESULT_ok);
	TestEvaluate("1 ? 1/0 : 2/1", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("0 ? 2/1 : 1/0", Result);
	CHECK(Result == CE_RESULT_division_by_zero);
	TestEvaluate("1 ? 2/1 : 1/0", Result);
	CHECK(Result == CE_RESULT_ok);

	// Negating INT_MIN has no representable result. Note that the literal 2147483648 is itself out of
	// range, so INT_MIN has to be built by subtraction rather than written directly.
	TestEvaluate("-(-2147483647 - 1)", Result);
	CHECK(Result == CE_RESULT_overflow);
	CHECK(TestEvaluate("-(-2147483647)", Result) == 2147483647);
	CHECK(Result == CE_RESULT_ok);

	// INT_MIN / -1 has no representable quotient. The remainder is mathematically zero, so it is
	// reported as a value rather than an error, even though the same instruction computes both.
	TestEvaluate("(-2147483647 - 1) / -1", Result);
	CHECK(Result == CE_RESULT_overflow);
	CHECK(TestEvaluate("(-2147483647 - 1) % -1", Result) == 0);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("(-2147483647 - 1) / 2", Result) == -1073741824);
	CHECK(Result == CE_RESULT_ok);

	// Shift counts must be at least zero and less than the width of the type.
	TestEvaluate("1 << 32", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1 << 64", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1 >> 32", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1 << -1", Result);
	CHECK(Result == CE_RESULT_overflow);
	TestEvaluate("1 >> -1", Result);
	CHECK(Result == CE_RESULT_overflow);

	// In-range shifts still evaluate, including ones that move bits into or out of the sign bit.
	CHECK(TestEvaluate("1 << 0", Result) == 1);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("1 << 31", Result) == -2147483647 - 1);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("-1 << 1", Result) == -2);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("-8 >> 2", Result) == -2);
	CHECK(Result == CE_RESULT_ok);
	CHECK(TestEvaluate("1 << 3 >> 2", Result) == 2);
	CHECK(Result == CE_RESULT_ok);
}


const ANSICHAR* TestLoadFile(const ANSICHAR* Filename, void* RawContext, size_t* OutLength)
{
	const FShaderSource::FViewType* View = reinterpret_cast<const FShaderSource::FViewType*>(RawContext);
	*OutLength = View->Len();
	return View->GetData();
}

void TestFreeFile(const ANSICHAR* Filename, const ANSICHAR* Contents, void* RawContext)
{
	// noop, no files are loaded for these tests but preprocessor calls the freefile callback unconditionally
}

struct FPreprocessTestResult
{
	char* Source = nullptr;
	int NumDiagnostics = 0;
	pp_diagnostic* Diagnostics = nullptr;
	~FPreprocessTestResult()
	{
		preprocessor_file_free(Source, Diagnostics);
	}
};

FPreprocessTestResult ExecutePreprocessTest(const FShaderSource& Source)
{
	FPreprocessTestResult Result;
	static bool bInitialized = false;
	if (!bInitialized)
	{
		init_preprocessor(&TestLoadFile, &TestFreeFile, nullptr, nullptr, nullptr);
		bInitialized = true;
	}
	FShaderSource::FViewType SourceView = Source.GetView();
	Result.Source = preprocess_file("preprocessor_test", &SourceView, nullptr, 0u, &Result.Diagnostics, &Result.NumDiagnostics, nullptr, 0u);
	return Result;
}

bool ResultContains(const FPreprocessTestResult& Result, const char* Substring)
{
    if (Result.Source != nullptr)
    {
        return strstr(Result.Source, Substring) != nullptr;
    }
    return false;
}

// As ResultContains, but treating any run of whitespace in either string as insignificant.
//
// Substituting a macro argument leaves extra spaces around the substituted text, so expanding
// TWOARG(a, b) yields "x =   a b ;" rather than "x = a b;". An expectation written with natural
// spacing will therefore never match the expansion of a function-like macro. Use this when the
// assertion is about which tokens were produced; it cannot distinguish "foo bar" from "foobar",
// so keep using ResultContains where token pasting is what's under test.
bool ResultContainsIgnoringWhitespace(const FPreprocessTestResult& Result, const char* Substring)
{
	if (Result.Source == nullptr)
	{
		return false;
	}

	auto SkipWhitespace = [](const char* Cursor)
	{
		while (*Cursor == ' ' || *Cursor == '\t' || *Cursor == '\r' || *Cursor == '\n')
		{
			++Cursor;
		}
		return Cursor;
	};

	for (const char* Start = Result.Source; *Start != '\0'; ++Start)
	{
		const char* Haystack = Start;
		const char* Needle = Substring;

		while (true)
		{
			Needle = SkipWhitespace(Needle);
			if (*Needle == '\0')
			{
				return true;
			}

			Haystack = SkipWhitespace(Haystack);
			if (*Haystack != *Needle)
			{
				break;
			}

			++Haystack;
			++Needle;
		}
	}

	return false;
}

bool HasDiagnosticContaining(const FPreprocessTestResult& Result, const char* Substring)
{
	for (int Index = 0; Index < Result.NumDiagnostics; ++Index)
	{
		if (Result.Diagnostics[Index].message != nullptr && strstr(Result.Diagnostics[Index].message, Substring) != nullptr)
		{
			return true;
		}
	}
	return false;
}

TEST_CASE("Shaders::ShaderPreprocessor::ConditionalExpressionErrorReporting", "[EditorContext][EngineFilter]")
{
	// need this dance of multiple assembled string literal fragments to avoid the C++ preprocessor parsing directives inside the literal
	FShaderSource Source(ANSITEXTVIEW(
		"#" "if 0xFFFFFFFF+1 == 2\n"
		"#" "error \"Unreachable\n\""
		"#" "endif\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 1);
	CHECK(Result.Diagnostics[0].where->line_number == 1);
    CHECK(HasDiagnosticContaining(Result, "Overflow"));
}

TEST_CASE("Shaders::ShaderPreprocessor::ConditionalExpressionShiftOverflowReporting", "[EditorContext][EngineFilter]")
{
	// An out-of-range shift count used to be undefined behaviour that produced whatever the hardware
	// happened to do, silently and with no diagnostic; check that it is now reported.
	// need this dance of multiple assembled string literal fragments to avoid the C++ preprocessor parsing directives inside the literal
	FShaderSource Source(ANSITEXTVIEW(
		"#" "if 1 << 64\n"
		"#" "error \"Unreachable\n\""
		"#" "endif\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 1);
	CHECK(Result.Diagnostics[0].where->line_number == 1);
    CHECK(HasDiagnosticContaining(Result, "Overflow"));
}

TEST_CASE("Shaders::ShaderPreprocessor::InvalidCharErrors", "[EditorContext][EngineFilter]")
{
	{
		// EOF after #define
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 1);
		CHECK(HasDiagnosticContaining(Result, "Invalid character EOF"));
	}

	{
		// Invalid printable char in define param list
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define BLAH(abc,#) abc\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 1);
		CHECK(HasDiagnosticContaining(Result, "Invalid character '#'"));
	}

	{
		// Invalid non-printable char in define param list
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define BLAH(abc,\3) abc\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 1);
		CHECK(HasDiagnosticContaining(Result, "Invalid character value 3"));
	}

	{
		// Unexpected char after #if defined(
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define BLAH 1\n"
			"#" "if defined(BLAH*)\n"
			"#" "endif\n"
		));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 1);
		CHECK(Result.Diagnostics[0].where->line_number == 2);
		CHECK(HasDiagnosticContaining(Result, "unexpected character '*'"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::BuiltinMacros", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"int A = __" "LINE__;\n"
		"int B = __" "COUNTER__;\n"
		"int C = __" "COUNTER__;\n"
	));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	CHECK(ResultContains(Result, "int A = 1"));
	CHECK(ResultContains(Result, "int B = 0"));
	CHECK(ResultContains(Result, "int C = 1"));
}

TEST_CASE("Shaders::ShaderPreprocessor::EmitLineDirective", "[EditorContext][EngineFilter]")
{
	// line directive will be emitted if 12 or more lines are removed due to an inactive preprocessor block
	// (otherwise the inactive code will be replaced with empty lines)
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define MYDIR 0\n"
		"#" "if MYDIR\n"
		"int A = 0;\n"
		"#" "endif\n"
		"#" "if MYDIR\n"
		"int B = 0;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"B++;\n"
		"#" "endif\n"
		"int C = 0;\n"
	));

	// exactly two line directives will be emitted, one on the first line (done for all files) and one after the second inactive block (starting with the newline on line 18)
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	ANSICHAR* Directive = strstr(Result.Source, "#line");
	if (Directive)
	{
		CHECK(strstr(Directive, "1 \"preprocessor_test\"") != nullptr);
		ANSICHAR* NextDirective = strstr(Directive + 5, "#line");
		if (NextDirective)
		{
			CHECK(strstr(NextDirective, "18 \"preprocessor_test\"") != nullptr);
		}
		else
		{
			FAIL_CHECK("No second line directive found");
		}
	}
	else
	{
		FAIL_CHECK("No line directive found");
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroArgumentTrimming", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define CAT(a,b) a##b\n"
		"int CAT(foo , bar) = 0;\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	REQUIRE(Result.Source != nullptr);
	CHECK(ResultContains(Result, "foobar"));
}

TEST_CASE("Shaders::ShaderPreprocessor::NestedMacroErrorNamesOuterMacro", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define INNER(a) a\n"
		"#" "define OUTER(x) x INNER(\n"
		"OUTER(1)\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	REQUIRE(Result.NumDiagnostics >= 1);
	CHECK(HasDiagnosticContaining(Result, "INNER"));
	CHECK(HasDiagnosticContaining(Result, "OUTER"));
}

TEST_CASE("Shaders::ShaderPreprocessor::UnterminatedTokenInMacroArgument", "[EditorContext][EngineFilter]")
{
	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define ONEARG(a) a\n"
			"ONEARG(\"unterminated"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics >= 1);
	}

	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define ONEARG(a) a\n"
			"ONEARG(x /* unterminated"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics >= 1);
	}

	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define ONEARG(a) a\n"
			"ONEARG(x // unterminated"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics >= 1);
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroArgumentIsEntirelyWhitespace", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define TWOARG(a,b) a b\n"
		"int x = TWOARG(/**/ /**/, 1);\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	REQUIRE(Result.Source != nullptr);
    CHECK(ResultContains(Result, "1"));
    CHECK(ResultContains(Result, "TWOARG") == false);
}

TEST_CASE("Shaders::ShaderPreprocessor::IncorrectIdentifier", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
        "#define NORMAL_DEFINE 1\n"
        "#defineBAD_DEFINE_WITH_A_VERY_LONG_NAME_OVER_64_CHARACTERS_USED_TO_CAUSE_A_CRASH_SO_TEST_IT 1\n"
        "int x = NORMAL_DEFINE;\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 1);
	CHECK(HasDiagnosticContaining(Result, "Unrecognized preprocessor directive '#defineBAD_DEFINE_WITH_A_VERY_LONG_NAME_OVER_64_CHARACTERS_USED_'"));
}

TEST_CASE("Shaders::ShaderPreprocessor::SelfReferentialMacroExpansion", "[EditorContext][EngineFilter]")
{
    FShaderSource Source(ANSITEXTVIEW(
        "#define MaxNodes NaniteRaster.MaxNodes\n"
        "#define TmpMacro2(Arg)  TmpMacro(Arg)\n"
        "#define TmpMacro(Arg)   Arg\n"
        "uint A = MaxNodes;\n"
        "uint B = TmpMacro(MaxNodes);\n"
        "uint C = TmpMacro2(MaxNodes);\n"
    ));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	INFO(Result.Source);
	// MaxNodes must expand exactly once however it reaches the output: its own name inside its own
	// expansion is permanently ineligible for expansion, including after it has been substituted
	// into a macro body and that body rescanned.
	CHECK(ResultContainsIgnoringWhitespace(Result, "uint A = NaniteRaster.MaxNodes;"));
	CHECK(ResultContainsIgnoringWhitespace(Result, "uint B = NaniteRaster.MaxNodes;"));
	CHECK(ResultContainsIgnoringWhitespace(Result, "uint C = NaniteRaster.MaxNodes;"));
}

// The expected results below were cross-checked against clang's preprocessor.
TEST_CASE("Shaders::ShaderPreprocessor::MacroSelfReferenceThroughArguments", "[EditorContext][EngineFilter]")
{
	{
		// the body's own mention of MaxNodes is a distinct use and must still expand
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define TWO(a) a + MaxNodes\n"
			"uint D = TWO(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "uint D = NaniteRaster.MaxNodes + NaniteRaster.MaxNodes;"));
	}

	{
		// suppressing one argument's expansion must not suppress a sibling argument's
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define PAIR(a,b) a | b\n"
			"uint E = PAIR(MaxNodes, MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "uint E = NaniteRaster.MaxNodes | NaniteRaster.MaxNodes;"));
	}

	{
		// suppression must survive an arbitrary number of rescans, not just one
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define M1(a) a\n"
			"#" "define M2(a) M1(a)\n"
			"#" "define M3(a) M2(a)\n"
			"uint t = M3(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "uint t = NaniteRaster.MaxNodes;"));
	}

	{
		// the same applies to a self-referential function-like macro reached through an argument
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define WRAP(x) inner(WRAP(x))\n"
			"#" "define ID(a) a\n"
			"int u = ID(WRAP(1));\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "int u = inner(WRAP(1));"));
	}

	{
		// independent uses on one line each expand once
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define ID(a) a\n"
			"uint w = ID(MaxNodes) + ID(MaxNodes) + MaxNodes;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result,
			"uint w = NaniteRaster.MaxNodes + NaniteRaster.MaxNodes + NaniteRaster.MaxNodes;"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroSelfReferenceInConditionals", "[EditorContext][EngineFilter]")
{
	{
		// RECUR expands to itself, leaving an identifier the expression evaluator treats as zero
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define RECUR RECUR\n"
			"#" "if RECUR\n"
			"int m = 1;\n"
			"#" "else\n"
			"int m = 2;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "int m = 2;"));
	}

	{
		// same, but reaching the condition through a function-like macro's argument
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define VAL VAL\n"
			"#" "define ID(a) a\n"
			"#" "if ID(VAL)\n"
			"int m2 = 1;\n"
			"#" "else\n"
			"int m2 = 2;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "int m2 = 2;"));
	}

	{
		// a macro-expanded condition still evaluates arithmetically
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define TWO 2\n"
			"#" "define ID(a) a\n"
			"#" "if ID(TWO) + 1 == 3\n"
			"int m3 = 1;\n"
			"#" "else\n"
			"int m3 = 2;\n"
			"#" "endif\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "int m3 = 1;"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroOperandsOfPastingAndStringify", "[EditorContext][EngineFilter]")
{
	{
		// a stringified argument is never macro-expanded
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define STR(a) #a\n"
			"const char* j = STR(MaxNodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContains(Result, "\"MaxNodes\""));
	}

	{
		// pasting forms the macro name MaxNodes, which the rescan then expands
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define CAT(a,b) a##b\n"
			"int k = CAT(Max,Nodes);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "int k = NaniteRaster.MaxNodes;"));
	}

	{
		// only the first token of a ## operand is pasted; the remainder is rescanned as usual
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define MaxNodes NaniteRaster.MaxNodes\n"
			"#" "define ID(a) a\n"
			"#" "define CAT(a,b) a##b\n"
			"int k2 = CAT(pre_, ID(MaxNodes));\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "int k2 = pre_ID(NaniteRaster.MaxNodes);"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::NestedMacroExpansion", "[EditorContext][EngineFilter]")
{
	{
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define X Y\n"
			"#" "define Y Z\n"
			"#" "define Z 42\n"
			"int n = X;\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "int n = 42;"));
	}

	{
		// a function-like macro's name without a following '(' is not an invocation
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define foo(x) [x]\n"
			"int o = foo(foo);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "int o = [foo];"));
	}

	{
		// mutually recursive macros terminate rather than expanding forever (C17 6.10.3.4 example)
		FShaderSource Source(ANSITEXTVIEW(
			"#" "define f(a) a*g\n"
			"#" "define g(a) f(a)\n"
			"int r = f(2)(9);\n"));
		FPreprocessTestResult Result = ExecutePreprocessTest(Source);
		CHECK(Result.NumDiagnostics == 0);
		INFO(Result.Source);
		CHECK(ResultContainsIgnoringWhitespace(Result, "int r = 2*9*g;"));
	}
}

TEST_CASE("Shaders::ShaderPreprocessor::VariadicMacroExpansion", "[EditorContext][EngineFilter]")
{
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define LOG(fmt,...) printf(fmt, __" "VA_ARGS__)\n"
		"LOG(\"%d %d\", 1, 2);\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	INFO(Result.Source);
	CHECK(ResultContainsIgnoringWhitespace(Result, "printf(\"%d %d\", 1, 2);"));
	// whitespace inside the literal is significant, and the comparison above ignores it
	CHECK(ResultContains(Result, "\"%d %d\""));
}

TEST_CASE("Shaders::ShaderPreprocessor::MacroArgumentExpandedOnce", "[EditorContext][EngineFilter]")
{
	// __COUNTER__ increments per expansion, so it detects an argument being expanded more than once
	FShaderSource Source(ANSITEXTVIEW(
		"#" "define ID(a) a\n"
		"int F1 = ID(__" "COUNTER__);\n"
		"int F2 = __" "COUNTER__;\n"));
	FPreprocessTestResult Result = ExecutePreprocessTest(Source);
	CHECK(Result.NumDiagnostics == 0);
	INFO(Result.Source);
	CHECK(ResultContainsIgnoringWhitespace(Result, "int F1 = 0;"));
	CHECK(ResultContainsIgnoringWhitespace(Result, "int F2 = 1;"));
}

#endif
