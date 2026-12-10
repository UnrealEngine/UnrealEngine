// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A USL compiler for Niagara custom code. The lexer and the precedence climbing parser follow the UMSL
// compiler of the material UMSL expression, but where that emits MIR this emits hlsl: every construct it
// accepts is type checked and written back out by this file, so no text the user typed reaches the shader verbatim.

#include "CustomCode/NiagaraCustomCodeCompiler.h"

#include "Algo/AllOf.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "NiagaraCommon.h"
#include "NiagaraDataInterface.h"
#include "NiagaraHlslTranslator.h"
#include "NiagaraTypes.h"
#include "UObject/Class.h"

namespace UE::Niagara::CustomCode
{
namespace Private
{

// Packs a 2 or 3 character operator into an int32 token id, e.g. CC_TOKEN(+=), CC_TOKEN(<<=).
#define CC_TOKEN(op) \
	((sizeof(#op) == 3) \
		? ((int32((#op)[0]) << 8) | int32((#op)[1])) \
		: ((int32((#op)[0]) << 16) | (int32((#op)[1]) << 8) | int32((#op)[2])))

enum : int32
{
	TK_EndOfSource = 0,
	TK_Identifier = -1,
	TK_IntLiteral = -2,
	TK_FloatLiteral = -3,
	TK_true = -4,
	TK_false = -5,
	TK_bool = -6,
	TK_int = -7,
	TK_float = -8,
	TK_auto = -9,
	TK_out = -10,
	TK_if = -11,
	TK_else = -12,
	// An hlsl keyword this language deliberately leaves out (loops, return, ...), named so the error can say so.
	TK_Unsupported = -13,
};

// Bounds that keep a hostile or runaway body from exhausting the stack or producing an unbounded shader.
constexpr int32 MaxSourceLength = 64 * 1024;
constexpr int32 MaxExpressionDepth = 64;
constexpr int32 MaxBranchDepth = 32;
constexpr int32 MaxElseIfChain = 256;
// Operators, calls, swizzles and constructors in one statement. A left associative chain never deepens the parser, so
// this is what bounds the size and nesting of a statement's emitted hlsl.
constexpr int32 MaxStatementNodes = 256;

// Ordered so that the wider of two base types is the greater.
enum class EBaseType : uint8
{
	Bool,
	Int,
	Float,
};

struct FValueType
{
	EBaseType Base = EBaseType::Float;

	// 0 for no value (a call that returns nothing), otherwise 1 to 4.
	int32 NumComponents = 0;

	static FValueType Make(EBaseType InBase, int32 InNumComponents)
	{
		FValueType Type;
		Type.Base = InBase;
		Type.NumComponents = InNumComponents;
		return Type;
	}

	bool IsVoid() const
	{
		return NumComponents == 0;
	}

	bool IsScalar() const
	{
		return NumComponents == 1;
	}

	bool IsBool() const
	{
		return !IsVoid() && Base == EBaseType::Bool;
	}

	bool operator==(const FValueType& Other) const
	{
		return Base == Other.Base && NumComponents == Other.NumComponents;
	}

	bool operator!=(const FValueType& Other) const
	{
		return !(*this == Other);
	}
};

static FString GetTypeName(FValueType Type)
{
	const TCHAR* BaseName = Type.Base == EBaseType::Bool ? TEXT("bool") : Type.Base == EBaseType::Int ? TEXT("int") : TEXT("float");
	return Type.NumComponents > 1 ? FString::Printf(TEXT("%s%d"), BaseName, Type.NumComponents) : FString(BaseName);
}

static TOptional<FValueType> GetValueTypeForPinType(const FNiagaraTypeDefinition& Type)
{
	if (Type == FNiagaraTypeDefinition::GetFloatDef())
	{
		return FValueType::Make(EBaseType::Float, 1);
	}
	if (Type == FNiagaraTypeDefinition::GetVec2Def())
	{
		return FValueType::Make(EBaseType::Float, 2);
	}
	if (Type == FNiagaraTypeDefinition::GetVec3Def() || Type == FNiagaraTypeDefinition::GetPositionDef())
	{
		return FValueType::Make(EBaseType::Float, 3);
	}
	if (Type == FNiagaraTypeDefinition::GetVec4Def() || Type == FNiagaraTypeDefinition::GetColorDef() || Type == FNiagaraTypeDefinition::GetQuatDef())
	{
		return FValueType::Make(EBaseType::Float, 4);
	}
	if (Type == FNiagaraTypeDefinition::GetIntDef() || (Type.IsEnum() && !Type.IsStatic()))
	{
		return FValueType::Make(EBaseType::Int, 1);
	}
	if (Type == FNiagaraTypeDefinition::GetBoolDef())
	{
		return FValueType::Make(EBaseType::Bool, 1);
	}
	return {};
}

enum class EBuiltin : uint8
{
	FloatMath,
	Abs,
	Sign,
	FloatTest,
	BoolReduce,
	Length,
	Normalize,
	FloatBinary,
	MinMax,
	Dot,
	Distance,
	Cross,
	Lerp,
	Clamp,
	Smoothstep,
	// Reads the instance the script runs for rather than computing a value from the arguments.
	ExecIndex,
};

struct FBuiltinDesc
{
	EBuiltin Kind = EBuiltin::FloatMath;
	int32 NumArgs = 1;
	// As get_global_functions lists it; floatN is float to float4, and T any of the float and int types.
	FString Signature;
	FString Description;
};

template <typename TValue>
struct TStringViewCaseSensitiveKeyFuncs : BaseKeyFuncs<TPair<FStringView, TValue>, FStringView, false>
{
	static FStringView GetSetKey(const TPair<FStringView, TValue>& Element)
	{
		return Element.Key;
	}

	static bool Matches(FStringView A, FStringView B)
	{
		return A.Equals(B, ESearchCase::CaseSensitive);
	}

	static uint32 GetKeyHash(FStringView Key)
	{
		return FCrc::MemCrc32(Key.GetData(), Key.Len() * sizeof(TCHAR));
	}
};

template <typename TValue>
using TStringViewMap = TMap<FStringView, TValue, FDefaultSetAllocator, TStringViewCaseSensitiveKeyFuncs<TValue>>;

// Only intrinsics that are pure, defined for every component count they accept, and supported by both the VM and gpu
// backends. Anything else is an unknown function.
static const TStringViewMap<FBuiltinDesc>& GetBuiltins()
{
	static const TStringViewMap<FBuiltinDesc> Map = []()
	{
		TStringViewMap<FBuiltinDesc> Builtins;
		auto Add = [&Builtins](const TCHAR* Name, EBuiltin Kind, int32 NumArgs, const TCHAR* Signature, const TCHAR* Description)
		{
			Builtins.Add(Name, { Kind, NumArgs, FString(Signature).Replace(TEXT("%s"), Name, ESearchCase::CaseSensitive), Description });
		};
		for (const TCHAR* Name : { TEXT("sin"), TEXT("cos"), TEXT("tan"), TEXT("asin"), TEXT("acos"), TEXT("atan"), TEXT("sinh"), TEXT("cosh"), TEXT("tanh"),
			TEXT("exp"), TEXT("exp2"), TEXT("log"), TEXT("log2"), TEXT("log10"), TEXT("sqrt"), TEXT("rsqrt"), TEXT("rcp"), TEXT("ceil"), TEXT("floor"),
			TEXT("frac"), TEXT("round"), TEXT("trunc"), TEXT("saturate"), TEXT("degrees"), TEXT("radians") })
		{
			Add(Name, EBuiltin::FloatMath, 1, TEXT("floatN %s(floatN X)"), TEXT("Per component, as in HLSL; an int argument is converted to float."));
		}
		for (const TCHAR* Name : { TEXT("isnan"), TEXT("isinf"), TEXT("isfinite") })
		{
			Add(Name, EBuiltin::FloatTest, 1, TEXT("boolN %s(floatN X)"), TEXT("Per component, as in HLSL."));
		}
		Add(TEXT("any"), EBuiltin::BoolReduce, 1, TEXT("bool %s(boolN X)"), TEXT("Whether any component is true; use it to test a vector in an if."));
		Add(TEXT("all"), EBuiltin::BoolReduce, 1, TEXT("bool %s(boolN X)"), TEXT("Whether every component is true; use it to test a vector in an if."));
		for (const TCHAR* Name : { TEXT("pow"), TEXT("fmod"), TEXT("atan2"), TEXT("step") })
		{
			Add(Name, EBuiltin::FloatBinary, 2, TEXT("floatN %s(floatN A, floatN B)"), TEXT("Per component, as in HLSL; a scalar argument is applied to every component."));
		}
		for (const TCHAR* Name : { TEXT("min"), TEXT("max") })
		{
			Add(Name, EBuiltin::MinMax, 2, TEXT("T %s(T A, T B)"), TEXT("Per component, on floats or ints; a scalar argument is applied to every component."));
		}
		Add(TEXT("abs"), EBuiltin::Abs, 1, TEXT("T %s(T X)"), TEXT("Per component, on floats or ints."));
		Add(TEXT("sign"), EBuiltin::Sign, 1, TEXT("floatN %s(floatN X)"), TEXT("-1, 0 or 1 per component, as a float."));
		Add(TEXT("length"), EBuiltin::Length, 1, TEXT("float %s(floatN V)"), TEXT("The length of a vector of two to four components."));
		Add(TEXT("normalize"), EBuiltin::Normalize, 1, TEXT("floatN %s(floatN V)"), TEXT("The vector, of two to four components, scaled to length 1."));
		Add(TEXT("dot"), EBuiltin::Dot, 2, TEXT("float %s(floatN A, floatN B)"), TEXT("The dot product of vectors of two to four components."));
		Add(TEXT("distance"), EBuiltin::Distance, 2, TEXT("float %s(floatN A, floatN B)"), TEXT("The distance between points of two to four components."));
		Add(TEXT("cross"), EBuiltin::Cross, 2, TEXT("float3 %s(float3 A, float3 B)"), TEXT("The cross product."));
		Add(TEXT("lerp"), EBuiltin::Lerp, 3, TEXT("floatN %s(floatN A, floatN B, floatN Alpha)"), TEXT("A + (B - A) * Alpha, per component."));
		Add(TEXT("clamp"), EBuiltin::Clamp, 3, TEXT("T %s(T X, T Min, T Max)"), TEXT("Per component, on floats or ints."));
		Add(TEXT("smoothstep"), EBuiltin::Smoothstep, 3, TEXT("floatN %s(floatN Min, floatN Max, floatN X)"), TEXT("A smooth 0 to 1 ramp of X between Min and Max, per component."));
		Add(TEXT("ExecIndex"), EBuiltin::ExecIndex, 0, TEXT("int %s()"), TEXT("The index of the instance being run within this execution, such as the particle's index among those spawned this frame in a spawn script, or the cell's index in a simulation stage iterating a grid. It is not stable across frames; use Particles.UniqueID for that."));
		return Builtins;
	}();
	return Map;
}

static int32 GetKeywordToken(FStringView Identifier, int32& OutArity)
{
	static const TStringViewMap<int32> Keywords = []()
	{
		TStringViewMap<int32> Map;
		Map.Add(TEXT("true"), TK_true);
		Map.Add(TEXT("false"), TK_false);
		Map.Add(TEXT("bool"), TK_bool);
		Map.Add(TEXT("int"), TK_int);
		Map.Add(TEXT("float"), TK_float);
		Map.Add(TEXT("auto"), TK_auto);
		Map.Add(TEXT("out"), TK_out);
		Map.Add(TEXT("if"), TK_if);
		Map.Add(TEXT("else"), TK_else);
		for (const TCHAR* Name : { TEXT("for"), TEXT("while"), TEXT("do"), TEXT("return"), TEXT("switch"), TEXT("case"), TEXT("default"), TEXT("break"),
			TEXT("continue"), TEXT("discard"), TEXT("struct"), TEXT("cbuffer"), TEXT("static"), TEXT("const"), TEXT("uniform"), TEXT("in"), TEXT("inout"),
			TEXT("groupshared"), TEXT("typedef"), TEXT("namespace"), TEXT("class"), TEXT("void"), TEXT("half"), TEXT("double"), TEXT("uint"), TEXT("matrix"),
			TEXT("vector"), TEXT("register"), TEXT("sampler"), TEXT("Texture2D"), TEXT("RWBuffer"), TEXT("Buffer") })
		{
			Map.Add(Name, TK_Unsupported);
		}
		return Map;
	}();

	OutArity = 0;
	if (const int32* Token = Keywords.Find(Identifier))
	{
		return *Token;
	}

	struct FVectorTypePrefix
	{
		FStringView Prefix;
		int32 Token;
	};
	for (const FVectorTypePrefix& VectorType : { FVectorTypePrefix{ TEXTVIEW("bool"), TK_bool }, FVectorTypePrefix{ TEXTVIEW("int"), TK_int }, FVectorTypePrefix{ TEXTVIEW("float"), TK_float } })
	{
		if (Identifier.Len() == VectorType.Prefix.Len() + 1 && Identifier.StartsWith(VectorType.Prefix, ESearchCase::CaseSensitive))
		{
			const TCHAR Digit = Identifier[VectorType.Prefix.Len()];
			if (Digit >= TEXT('1') && Digit <= TEXT('4'))
			{
				OutArity = Digit - TEXT('0');
				return VectorType.Token;
			}
		}
	}
	return TK_Identifier;
}

static bool IsIdentifierStart(TCHAR Rune)
{
	return Rune == TEXT('_') || (Rune >= TEXT('a') && Rune <= TEXT('z')) || (Rune >= TEXT('A') && Rune <= TEXT('Z'));
}

static bool IsIdentifierRune(TCHAR Rune)
{
	return IsIdentifierStart(Rune) || (Rune >= TEXT('0') && Rune <= TEXT('9'));
}

static bool IsDigit(TCHAR Rune)
{
	return Rune >= TEXT('0') && Rune <= TEXT('9');
}

// Names the generated body uses for its own symbols, and the prefixes the translator gives pins, so a pin never collides.
static bool IsReservedPinPrefix(FStringView Name)
{
	return Name.StartsWith(TEXTVIEW("CCL_"), ESearchCase::CaseSensitive)
		|| Name.StartsWith(TEXTVIEW("CCT_"), ESearchCase::CaseSensitive)
		|| Name.StartsWith(TEXTVIEW("In_"), ESearchCase::CaseSensitive)
		|| Name.StartsWith(TEXTVIEW("Out_"), ESearchCase::CaseSensitive);
}

// Tokens the compilation copy reads as direct particle data access, which would disable partial particle updates.
static bool IsParticleAccessToken(FStringView Name)
{
	return Name == TEXTVIEW("InputDataFloat") || Name == TEXTVIEW("InputDataInt") || Name == TEXTVIEW("InputDataBool") || Name == TEXTVIEW("InputDataHalf");
}

static FString GetOperatorString(int32 Token)
{
	if (Token > 0 && Token < 0x100)
	{
		return FString::Printf(TEXT("%c"), TCHAR(Token));
	}
	TCHAR Chars[4] = {};
	int32 NumChars = 0;
	for (int32 Shift = 16; Shift >= 0; Shift -= 8)
	{
		const TCHAR Char = TCHAR((Token >> Shift) & 0xFF);
		if (Char != 0)
		{
			Chars[NumChars++] = Char;
		}
	}
	return FString::ConstructFromPtrSize(Chars, NumChars);
}

// The C and hlsl precedence order, comparisons binding tighter than the bitwise operators, so code reads as it would in
// hlsl. The UMSL table this was ported from binds the bitwise operators tighter.
static int32 GetBinaryPrecedence(int32 Token)
{
	switch (Token)
	{
		case '*': case '/': case '%':
			return 110;
		case '+': case '-':
			return 100;
		case CC_TOKEN(<<): case CC_TOKEN(>>):
			return 90;
		case '<': case '>': case CC_TOKEN(<=): case CC_TOKEN(>=):
			return 80;
		case CC_TOKEN(==): case CC_TOKEN(!=):
			return 70;
		case '&':
			return 60;
		case '^':
			return 55;
		case '|':
			return 50;
		case CC_TOKEN(&&):
			return 30;
		case CC_TOKEN(||):
			return 20;
		default:
			return -1;
	}
}

static int32 GetCompoundAssignmentBaseOperator(int32 Token)
{
	switch (Token)
	{
		case CC_TOKEN(+=): return '+';
		case CC_TOKEN(-=): return '-';
		case CC_TOKEN(*=): return '*';
		case CC_TOKEN(/=): return '/';
		case CC_TOKEN(%=): return '%';
		case CC_TOKEN(&=): return '&';
		case CC_TOKEN(|=): return '|';
		case CC_TOKEN(^=): return '^';
		case CC_TOKEN(<<=): return CC_TOKEN(<<);
		case CC_TOKEN(>>=): return CC_TOKEN(>>);
		default: return 0;
	}
}

enum class EValueKind : uint8
{
	RValue,
	Input,
	Local,
	Output,
	DataInterface,
};

struct FValue
{
	// A complete hlsl expression, parenthesized wherever its precedence could matter to an enclosing expression.
	FString Hlsl;
	FValueType Type;
	EValueKind Kind = EValueKind::RValue;

	// For a local or output: the identifier written to, the type of the whole target, and the components a swizzle
	// selects relative to it (empty for the whole target).
	FString TargetHlsl;
	FValueType TargetType;
	TArray<uint8, TInlineAllocator<4>> Mask;

	// The pin an input, output or data interface value refers to.
	int32 PinIndex = INDEX_NONE;

	// The scope a local was declared in; outputs are outside every scope.
	int32 TargetScopeDepth = -1;

	bool IsAssignable() const
	{
		return Kind == EValueKind::Local || Kind == EValueKind::Output;
	}

	bool RepeatsComponent() const
	{
		for (int32 Index = 0; Index < Mask.Num(); ++Index)
		{
			for (int32 Other = Index + 1; Other < Mask.Num(); ++Other)
			{
				if (Mask[Index] == Mask[Other])
				{
					return true;
				}
			}
		}
		return false;
	}

	static FValue MakeRValue(FString InHlsl, FValueType InType)
	{
		FValue Value;
		Value.Hlsl = MoveTemp(InHlsl);
		Value.Type = InType;
		return Value;
	}
};

struct FPin
{
	FString Name;
	FValueType Type;
	UClass* DataInterfaceClass = nullptr;
	bool bIsOutput = false;
	bool bAssigned = false;
};

struct FDataInterfaceFunction
{
	// The sanitized name the translator matches in a Custom Hlsl body, and so the name custom code calls.
	FString Name;
	TArray<FValueType> Inputs;
	TArray<FValueType> Outputs;
	// Writes data or otherwise depends on being executed, so it may not be skipped or speculatively evaluated.
	bool bImpure = false;
	FString UnsupportedReason;
	// As custom code calls it, such as "Load(int X, out float4 Value)".
	FString Signature;
	FString Description;
};

static void CollectDataInterfaceFunctions(const UClass* DataInterfaceClass, TArray<FDataInterfaceFunction>& OutFunctions)
{
	// An abstract class's default object can lack what listing its functions needs, such as the array data interfaces' proxy.
	const UNiagaraDataInterface* DataInterface = DataInterfaceClass != nullptr && !DataInterfaceClass->HasAnyClassFlags(CLASS_Abstract) ? Cast<UNiagaraDataInterface>(DataInterfaceClass->GetDefaultObject()) : nullptr;
	if (DataInterface == nullptr)
	{
		return;
	}

	TArray<FNiagaraFunctionSignature> Signatures;
	DataInterface->GetFunctionSignatures(Signatures);
	for (const FNiagaraFunctionSignature& FunctionSignature : Signatures)
	{
		if (FunctionSignature.bHidden)
		{
			continue;
		}

		FDataInterfaceFunction& Function = OutFunctions.AddDefaulted_GetRef();
		Function.Name = FNiagaraHlslTranslator::GetSanitizedDIFunctionName(FunctionSignature.GetNameString());
#if WITH_EDITORONLY_DATA
		Function.Description = FunctionSignature.Description.ToString();
#endif
		Function.bImpure = IsImpureDataInterfaceFunction(DataInterfaceClass, FunctionSignature);
		// Soft deprecated functions can mutate without saying so, and USL has no syntax for specifiers.
		const bool bIsIdentifier = !Function.Name.IsEmpty() && !FChar::IsDigit(Function.Name[0]) && Algo::AllOf(Function.Name, [](TCHAR Char) { return FChar::IsAlnum(Char) || Char == TEXT('_'); });
		if (!bIsIdentifier)
		{
			Function.UnsupportedReason = TEXT("its name is not an identifier, so code cannot name it");
		}
		else if (FunctionSignature.bSoftDeprecatedFunction)
		{
			Function.UnsupportedReason = TEXT("it is deprecated");
		}
		else if (!FunctionSignature.FunctionSpecifiers.IsEmpty())
		{
			TArray<FName> Specifiers;
			FunctionSignature.FunctionSpecifiers.GetKeys(Specifiers);
			Function.UnsupportedReason = FString::Printf(TEXT("it takes the %s specifier, which custom code has no syntax for; call it from the node graph"), *FString::JoinBy(Specifiers, TEXT(", "), [](FName Specifier) { return Specifier.ToString(); }));
		}

		TArray<FString> Parameters;
		auto AddParameter = [&Function, &Parameters](const FNiagaraVariableBase& Parameter, bool bIsOutput, TArray<FValueType>& OutParameters)
		{
			const FNiagaraTypeDefinition& Type = Parameter.GetType();
			if (Type.IsDataInterface() || Type == FNiagaraTypeDefinition::GetParameterMapDef())
			{
				return;
			}
			const TOptional<FValueType> ValueType = GetValueTypeForPinType(Type);
			if (ValueType.IsSet())
			{
				OutParameters.Add(ValueType.GetValue());
			}
			else if (Function.UnsupportedReason.IsEmpty())
			{
				Function.UnsupportedReason = FString::Printf(TEXT("parameter '%s' has type '%s', which custom code cannot pass"), *Parameter.GetName().ToString(), *Type.GetName());
			}
			Parameters.Add(FString::Printf(TEXT("%s%s %s"), bIsOutput ? TEXT("out ") : TEXT(""), ValueType.IsSet() ? *GetTypeName(ValueType.GetValue()) : *Type.GetName(), *FNiagaraHlslTranslator::GetSanitizedSymbolName(Parameter.GetName().ToString())));
		};
		for (const FNiagaraVariable& Input : FunctionSignature.Inputs)
		{
			AddParameter(Input, false, Function.Inputs);
		}
		for (const FNiagaraVariableBase& Output : FunctionSignature.Outputs)
		{
			AddParameter(Output, true, Function.Outputs);
		}
		Function.Signature = FString::Printf(TEXT("%s(%s)"), *Function.Name, *FString::Join(Parameters, TEXT(", ")));
	}
}

// The callable function with the name when there is one, so a deprecated or unsupported function sharing it does not hide it.
static const FDataInterfaceFunction* FindDataInterfaceFunction(TConstArrayView<FDataInterfaceFunction> Functions, FStringView Name)
{
	const FDataInterfaceFunction* Found = nullptr;
	for (const FDataInterfaceFunction& Candidate : Functions)
	{
		if (FStringView(Candidate.Name).Equals(Name, ESearchCase::CaseSensitive) && (Found == nullptr || (!Found->UnsupportedReason.IsEmpty() && Candidate.UnsupportedReason.IsEmpty())))
		{
			Found = &Candidate;
		}
	}
	return Found;
}

struct FLocal
{
	FString Name;
	FString HlslName;
	FValueType Type;
	int32 ScopeDepth = 0;
};

#define CC_CHECK(...) if (bHasError) { return __VA_ARGS__; }

class FUslCompiler
{
public:
	// With bInImportsOnly, only the import lines are parsed, and the imports are not resolved.
	FUslCompiler(const FNiagaraFunctionSignature& InSignature, FStringView InSource, TConstArrayView<FImportedFunction> InImportedFunctions, bool bInImportsOnly)
		: Signature(InSignature)
		, Source(InSource)
		, ImportedFunctions(InImportedFunctions)
		, bImportsOnly(bInImportsOnly)
	{
	}

	TArray<FImport> GetImports() const
	{
		TArray<FImport> Result;
		for (const FImportFunction& Import : Imports)
		{
			Result.Add({ Import.Path, Import.Alias });
		}
		return Result;
	}

	bool Run(FCompileResult& OutResult)
	{
		if (Source.Len() > MaxSourceLength)
		{
			Errorf(TEXT("The code is longer than the %d character limit."), MaxSourceLength);
		}
		else
		{
			CollectPins();
		}

		if (!bHasError)
		{
			EmitOutputInitializers();
			NextRune();
			Scan();
			ParseImportDeclarations();
			if (!bImportsOnly)
			{
				ParseStatements(false);
			}
		}

		if (!bHasError)
		{
			for (const FPin& Pin : Pins)
			{
				if (Pin.bIsOutput && !Pin.bAssigned)
				{
					LookaheadLine = 0;
					Errorf(TEXT("Output '%s' is never assigned."), *Pin.Name);
					break;
				}
			}
		}

		if (bHasError)
		{
			OutResult.Hlsl.Reset();
			OutResult.Errors.Add(FText::FromString(ErrorMessage));
			return false;
		}

		OutResult.Hlsl = MoveTemp(Body);
		return true;
	}

private:
	const FNiagaraFunctionSignature& Signature;
	FStringView Source;
	TConstArrayView<FImportedFunction> ImportedFunctions;
	bool bImportsOnly = false;

	struct FImportFunction
	{
		FString Path;
		FString Alias;
		TArray<FValueType> Inputs;
		TArray<FValueType> Outputs;
	};
	TArray<FImportFunction> Imports;

	TArray<FPin> Pins;
	TArray<FLocal> Locals;
	TMap<UClass*, TArray<FDataInterfaceFunction>> DataInterfaceFunctions;

	FString Body;
	TArray<FString> PendingStatements;
	int32 Indent = 0;
	int32 ScopeDepth = 0;
	int32 NextTempIndex = 0;
	int32 ExpressionDepth = 0;
	int32 BranchDepth = 0;
	// Greater than zero while parsing code that may not run for every instance (an if body, a ternary branch, the right of && or ||).
	int32 ConditionalDepth = 0;

	int32 StatementNodes = 0;
	int32 ElseIfChainLength = 0;
	// Greater than zero inside a ternary branch or the right of && or ||, where nothing predicates a write.
	int32 ExpressionConditionalDepth = 0;

	struct FCondition
	{
		// The bool temporary holding whether the branch is taken, its enclosing branches included.
		FString Name;
		// The scope depth of the branch body; anything declared shallower is written through a select.
		int32 ScopeDepth = 0;
	};
	TArray<FCondition> Conditions;

	bool bHasError = false;
	FString ErrorMessage;

	int32 CurrOffset = -1;
	TCHAR CurrRune = 0;
	int32 CurrLine = 1;
	int32 CurrColumn = 0;

	int32 LookaheadId = TK_EndOfSource;
	FStringView LookaheadStr;
	int32 LookaheadArity = 0;
	int32 LookaheadLine = 0;
	int32 LookaheadColumn = 0;
	int64 LookaheadInt = 0;
	FString LookaheadNumber;

	struct FScopedDepth
	{
		explicit FScopedDepth(int32& InDepth)
			: Depth(InDepth)
		{
			++Depth;
		}

		~FScopedDepth()
		{
			--Depth;
		}

		int32& Depth;
	};

	//---------------------------------------- Pins ----------------------------------------

	bool ValidatePinName(const FString& Name)
	{
		bool bIsIdentifier = Name.Len() > 0 && IsIdentifierStart(Name[0]);
		for (int32 Index = 1; bIsIdentifier && Index < Name.Len(); ++Index)
		{
			bIsIdentifier = IsIdentifierRune(Name[Index]);
		}
		int32 Arity = 0;
		if (!bIsIdentifier)
		{
			Errorf(TEXT("Pin '%s' is not a valid identifier; use letters, digits and underscores only."), *Name);
		}
		else if (GetKeywordToken(Name, Arity) != TK_Identifier || GetBuiltins().Contains(Name) || Name.Equals(TEXT("select"), ESearchCase::CaseSensitive) || IsParticleAccessToken(Name))
		{
			// The translator renames every token matching a pin, so a pin may not share a name with anything emitted here.
			Errorf(TEXT("Pin '%s' uses a reserved word."), *Name);
		}
		else if (IsReservedPinPrefix(Name))
		{
			Errorf(TEXT("Pin '%s' starts with a reserved prefix (CCL_, CCT_, In_ or Out_)."), *Name);
		}
		return !bHasError;
	}

	void CollectPins()
	{
		// Parameter map pins cannot be used by the code, but their names are still validated: the translator renames
		// tokens matching them too.
		for (const FNiagaraVariable& Input : Signature.Inputs)
		{
			const FNiagaraTypeDefinition& Type = Input.GetType();
			if (Type == FNiagaraTypeDefinition::GetParameterMapDef())
			{
				if (!ValidatePinName(Input.GetName().ToString()))
				{
					return;
				}
				continue;
			}

			FPin& Pin = Pins.AddDefaulted_GetRef();
			Pin.Name = Input.GetName().ToString();
			if (!ValidatePinName(Pin.Name))
			{
				return;
			}
			if (Type.IsDataInterface())
			{
				Pin.DataInterfaceClass = Type.GetClass();
				continue;
			}
			const TOptional<FValueType> ValueType = GetValueTypeForPinType(Type);
			if (!ValueType.IsSet())
			{
				Errorf(TEXT("Input '%s' has type '%s', which custom code cannot read."), *Pin.Name, *Type.GetName());
				return;
			}
			Pin.Type = ValueType.GetValue();
		}

		for (const FNiagaraVariableBase& Output : Signature.Outputs)
		{
			const FNiagaraTypeDefinition& Type = Output.GetType();
			if (Type == FNiagaraTypeDefinition::GetParameterMapDef())
			{
				if (!ValidatePinName(Output.GetName().ToString()))
				{
					return;
				}
				continue;
			}

			FPin& Pin = Pins.AddDefaulted_GetRef();
			Pin.Name = Output.GetName().ToString();
			Pin.bIsOutput = true;
			if (!ValidatePinName(Pin.Name))
			{
				return;
			}
			const TOptional<FValueType> ValueType = Type.IsDataInterface() ? TOptional<FValueType>() : GetValueTypeForPinType(Type);
			if (!ValueType.IsSet())
			{
				Errorf(TEXT("Output '%s' has type '%s', which custom code cannot write."), *Pin.Name, *Type.GetName());
				return;
			}
			Pin.Type = ValueType.GetValue();
		}
	}

	int32 FindPin(FStringView Name) const
	{
		return Pins.IndexOfByPredicate([Name](const FPin& Pin) { return FStringView(Pin.Name).Equals(Name, ESearchCase::CaseSensitive); });
	}

	// Outputs are out parameters, so one an if never assigns would otherwise be read uninitialized.
	void EmitOutputInitializers()
	{
		for (const FPin& Pin : Pins)
		{
			if (Pin.bIsOutput)
			{
				EmitLine(FString::Printf(TEXT("%s = %s;"), *Pin.Name, *GetZeroValue(Pin.Type)));
			}
		}
	}

	static FString GetZeroValue(FValueType Type)
	{
		return FString::Printf(TEXT("((%s)%s)"), *GetTypeName(Type), Type.Base == EBaseType::Bool ? TEXT("false") : TEXT("0"));
	}

	const TArray<FDataInterfaceFunction>& GetDataInterfaceFunctions(UClass* DataInterfaceClass)
	{
		if (const TArray<FDataInterfaceFunction>* Existing = DataInterfaceFunctions.Find(DataInterfaceClass))
		{
			return *Existing;
		}

		TArray<FDataInterfaceFunction>& Functions = DataInterfaceFunctions.Add(DataInterfaceClass);
		CollectDataInterfaceFunctions(DataInterfaceClass, Functions);
		return Functions;
	}

	//---------------------------------------- Emission ----------------------------------------

	void EmitLine(FStringView Line)
	{
		for (int32 Index = 0; Index < Indent; ++Index)
		{
			Body.AppendChar(TEXT('\t'));
		}
		Body.Append(Line);
		Body.AppendChar(TEXT('\n'));
	}

	// Statements a sub-expression needs run first (data interface calls, which hlsl only offers through out parameters).
	void FlushPendingStatements()
	{
		for (const FString& Statement : PendingStatements)
		{
			EmitLine(Statement);
		}
		PendingStatements.Reset();
	}

	FString MakeTempName()
	{
		return FString::Printf(TEXT("CCT_%d"), NextTempIndex++);
	}

	static FString CastTo(const FValue& Value, FValueType Type)
	{
		return Value.Type == Type ? Value.Hlsl : FString::Printf(TEXT("((%s)(%s))"), *GetTypeName(Type), *Value.Hlsl);
	}

	bool CountNode()
	{
		if (++StatementNodes > MaxStatementNodes)
		{
			Errorf(TEXT("The statement is too complex; split it across locals."));
			return false;
		}
		return !bHasError;
	}

	bool RequireValue(const FValue& Value)
	{
		CC_CHECK(false);
		if (Value.Kind == EValueKind::DataInterface)
		{
			Errorf(TEXT("Data interface '%s' can only be used to call its functions, as in %s.Function(...)."), *Pins[Value.PinIndex].Name, *Pins[Value.PinIndex].Name);
		}
		else if (Value.Type.IsVoid())
		{
			Errorf(TEXT("This expression does not produce a value."));
		}
		return !bHasError;
	}

	// Converts for an assignment, an argument or an initializer: the base type may change between numeric types and a
	// scalar may broadcast, but bool never converts to or from a number, since the VM and gpu disagree on its encoding.
	bool Convert(const FValue& Value, FValueType Type, FString& OutHlsl)
	{
		if (!RequireValue(Value))
		{
			return false;
		}
		if (Value.Type.IsBool() != Type.IsBool())
		{
			Errorf(TEXT("Cannot convert %s to %s; use a ternary such as (x ? 1.0 : 0.0) or a comparison instead."), *GetTypeName(Value.Type), *GetTypeName(Type));
			return false;
		}
		if (Value.Type.NumComponents != Type.NumComponents && !Value.Type.IsScalar())
		{
			Errorf(TEXT("Cannot convert %s to %s; use a swizzle or a constructor to change the component count."), *GetTypeName(Value.Type), *GetTypeName(Type));
			return false;
		}
		OutHlsl = CastTo(Value, Type);
		return true;
	}

	// The type a set of operands combine to: the widest vector with scalars broadcast to it, and the widest base type of
	// at least MinBase. Bools are only accepted when bAllowBool, and then never mixed with numbers.
	bool UnifyTypes(TConstArrayView<const FValue*> Operands, EBaseType MinBase, bool bAllowBool, const TCHAR* What, FValueType& OutType)
	{
		int32 NumComponents = 1;
		EBaseType Base = MinBase;
		bool bAnyBool = false;
		bool bAnyNumeric = false;
		for (const FValue* Operand : Operands)
		{
			if (!RequireValue(*Operand))
			{
				return false;
			}
			if (Operand->Type.IsBool())
			{
				bAnyBool = true;
			}
			else
			{
				bAnyNumeric = true;
				Base = FMath::Max(Base, Operand->Type.Base);
			}
			if (!Operand->Type.IsScalar())
			{
				if (NumComponents != 1 && NumComponents != Operand->Type.NumComponents)
				{
					Errorf(TEXT("%s: mismatched vector sizes (%d and %d components)."), What, NumComponents, Operand->Type.NumComponents);
					return false;
				}
				NumComponents = Operand->Type.NumComponents;
			}
		}
		if (bAnyBool && (!bAllowBool || bAnyNumeric))
		{
			Errorf(TEXT("%s does not accept a mix of bool and numeric operands."), What);
			return false;
		}
		OutType = FValueType::Make(bAnyBool ? EBaseType::Bool : Base, NumComponents);
		return true;
	}

	//---------------------------------------- Statements ----------------------------------------

	void ParseStatements(bool bInBraces)
	{
		while (!Peek(TK_EndOfSource) && !(bInBraces && Peek('}')))
		{
			ParseStatement();
			CC_CHECK();
		}
	}

	void ParseStatement()
	{
		StatementNodes = 0;
		switch (LookaheadId)
		{
			case ';':
				Scan();
				return;

			case '{':
			{
				Scan();
				CC_CHECK();
				ParseScopedBlock(true);
				return;
			}

			case TK_if:
				ParseIf();
				return;

			case TK_else:
				Errorf(TEXT("'else' without a matching 'if'."));
				return;

			case TK_bool:
			case TK_int:
			case TK_float:
			case TK_auto:
				ParseLocalDeclaration();
				return;

			case TK_Unsupported:
			{
				const FString Word(LookaheadStr);
				if (Word == TEXT("for") || Word == TEXT("while") || Word == TEXT("do"))
				{
					Errorf(TEXT("Loops are not supported."));
				}
				else if (Word == TEXT("return"))
				{
					Errorf(TEXT("'return' is not supported; assign to the outputs instead."));
				}
				else
				{
					Errorf(TEXT("'%s' is not supported."), *Word);
				}
				return;
			}

			default:
				if (IsImportKeyword())
				{
					Errorf(TEXT("Imports must come before any other code."));
					return;
				}
				ParseExpressionStatement();
				return;
		}
	}

	//---------------------------------------- Imports ----------------------------------------

	// 'import' is not reserved, so a pin or local of that name keeps working.
	bool IsImportKeyword() const
	{
		return Peek(TK_Identifier) && LookaheadStr.Equals(TEXT("import"), ESearchCase::CaseSensitive) && FindPin(LookaheadStr) == INDEX_NONE && FindLocal(LookaheadStr) == nullptr;
	}

	void ParseImportDeclarations()
	{
		while (!bHasError && IsImportKeyword())
		{
			ParseImportDeclaration();
		}
	}

	// import Root.Folder.Function; as in Slang, the code calls it by its last name.
	void ParseImportDeclaration()
	{
		if (!bImportsOnly && FindPin(TEXT("Context")) != INDEX_NONE)
		{
			Errorf(TEXT("Rename the pin 'Context' to use imports; calls to imported functions pass the simulation context under that name."));
			return;
		}
		// The parts name the package's folders, so Game.Functions.MyFunction is /Game/Functions/MyFunction.MyFunction.
		TArray<FString> Parts;
		do
		{
			Scan();
			CC_CHECK();
			if (LookaheadStr.IsEmpty() || !IsIdentifierStart(LookaheadStr[0]) || Peek(TK_EndOfSource))
			{
				Errorf(TEXT("Expected the function script's path after 'import', as in import Game.Functions.MyFunction; for /Game/Functions/MyFunction."));
				return;
			}
			Parts.Emplace(LookaheadStr);
			Scan();
			CC_CHECK();
		} while (Peek('.'));
		if (Peek(TK_Identifier) && LookaheadStr.Equals(TEXT("as"), ESearchCase::CaseSensitive))
		{
			Errorf(TEXT("Expected ';' after import %s; an import cannot be renamed, so call the function %s."), *FString::Join(Parts, TEXT(".")), *Parts.Last());
			return;
		}
		if (!Peek(';'))
		{
			Errorf(TEXT("Expected ';' after import %s; each part of the path must be a name of letters, digits and underscores."), *FString::Join(Parts, TEXT(".")));
			return;
		}
		if (Parts.Num() < 2)
		{
			Errorf(TEXT("Expected the function script's full path, starting at its content root, as in import Game.Functions.%s;"), *Parts[0]);
			return;
		}
		const FString Alias = Parts.Last();
		const FString Path = FString::Printf(TEXT("/%s.%s"), *FString::Join(Parts, TEXT("/")), *Alias);
		if (!ValidateImportAlias(Alias, Path))
		{
			return;
		}
		Consume(';');
		CC_CHECK();

		FImportFunction& Import = Imports.AddDefaulted_GetRef();
		Import.Path = Path;
		Import.Alias = Alias;
		if (!bImportsOnly)
		{
			ResolveImport(Import);
		}
	}

	bool ValidateImportAlias(const FString& Alias, const FString& Path)
	{
		int32 Arity = 0;
		if (GetKeywordToken(Alias, Arity) != TK_Identifier || GetBuiltins().Contains(Alias) || IsParticleAccessToken(Alias)
			|| Alias.Equals(TEXT("select"), ESearchCase::CaseSensitive) || Alias.Equals(TEXT("Context"), ESearchCase::CaseSensitive)
			|| Alias.Equals(TEXT("import"), ESearchCase::CaseSensitive))
		{
			Errorf(TEXT("'%s' is a reserved word; rename the function script \"%s\" to import it."), *Alias, *Path);
		}
		else if (IsReservedPinPrefix(Alias))
		{
			Errorf(TEXT("'%s' starts with a reserved prefix (CCL_, CCT_, In_ or Out_)."), *Alias);
		}
		else if (FindPin(Alias) != INDEX_NONE)
		{
			Errorf(TEXT("'%s' is already the name of a pin; rename the pin or the function script \"%s\"."), *Alias, *Path);
		}
		else if (const FImportFunction* SamePath = Imports.FindByPredicate([&Path](const FImportFunction& Import) { return Import.Path.Equals(Path, ESearchCase::IgnoreCase); }))
		{
			Errorf(TEXT("\"%s\" is already imported."), *SamePath->Path);
		}
		else if (const FImportFunction* Existing = FindImport(Alias))
		{
			Errorf(TEXT("'%s' is already the name of the import of \"%s\"; two imports cannot end in the same name."), *Alias, *Existing->Path);
		}
		return !bHasError;
	}

	void ResolveImport(FImportFunction& Import)
	{
		const FImportedFunction* Function = ImportedFunctions.FindByPredicate([&Import](const FImportedFunction& Candidate) { return Candidate.Path.Equals(Import.Path, ESearchCase::IgnoreCase); });
		if (Function == nullptr)
		{
			Errorf(TEXT("Cannot find the function script \"%s\"."), *Import.Path);
			return;
		}
		if (!Function->UnsupportedReason.IsEmpty())
		{
			Errorf(TEXT("\"%s\" cannot be imported: %s"), *Import.Path, *Function->UnsupportedReason);
			return;
		}
		auto AddTypes = [this, &Import](TConstArrayView<FNiagaraVariableBase> Variables, const TCHAR* What, TArray<FValueType>& OutTypes)
		{
			for (const FNiagaraVariableBase& Variable : Variables)
			{
				const TOptional<FValueType> Type = GetValueTypeForPinType(Variable.GetType());
				if (!Type.IsSet())
				{
					Errorf(TEXT("\"%s\" cannot be imported: its %s '%s' is a %s, and custom code passes float, int and bool values of one to four components."), *Import.Path, What, *Variable.GetName().ToString(), *Variable.GetType().GetName());
					return false;
				}
				OutTypes.Add(Type.GetValue());
			}
			return true;
		};
		TArray<FNiagaraVariableBase> Inputs(Function->Inputs);
		if (AddTypes(Inputs, TEXT("input"), Import.Inputs))
		{
			AddTypes(Function->Outputs, TEXT("output"), Import.Outputs);
		}
	}

	const FImportFunction* FindImport(FStringView Alias) const
	{
		return Imports.FindByPredicate([Alias](const FImportFunction& Import) { return FStringView(Import.Alias).Equals(Alias, ESearchCase::CaseSensitive); });
	}

	FValue ParseImportCall(const FImportFunction& Import)
	{
		if (!CountNode())
		{
			return {};
		}
		return ParseCallArguments(Import.Alias, Import.Inputs, Import.Outputs, TEXT("Context"));
	}

	// Emits a braced block in its own scope. When bOpened the '{' has been consumed and the block runs to '}', otherwise
	// the block is the single statement that follows (an if body without braces).
	void ParseScopedBlock(bool bOpened)
	{
		if (ScopeDepth >= MaxBranchDepth)
		{
			Errorf(TEXT("Blocks are nested more than %d deep."), MaxBranchDepth);
			return;
		}

		EmitLine(TEXT("{"));
		++Indent;
		++ScopeDepth;

		if (bOpened)
		{
			ParseStatements(true);
			CC_CHECK();
			Consume('}');
		}
		else
		{
			ParseStatement();
		}
		CC_CHECK();

		Locals.RemoveAll([this](const FLocal& Local) { return Local.ScopeDepth >= ScopeDepth; });
		--ScopeDepth;
		--Indent;
		EmitLine(TEXT("}"));
	}

	// Parses a branch body that runs under ConditionName. The body is emitted unconditionally, in its own scope, and
	// BuildAssignment predicates every write it makes to anything declared outside it.
	void ParseBranchBody(const FString& ConditionName)
	{
		FScopedDepth Conditional(ConditionalDepth);
		Conditions.Add({ ConditionName, ScopeDepth + 1 });
		if (Accept('{'))
		{
			ParseScopedBlock(true);
		}
		else
		{
			ParseScopedBlock(false);
		}
		Conditions.Pop();
	}

	// An if is lowered to predication rather than emitted as an hlsl if: the VM compiler's branch flattening rejects
	// branches that read or partially write a vector, and a select on every write is what Niagara's own If node amounts
	// to there anyway. Both sides are evaluated, which is why only pure code may appear in a branch.
	void ParseIf()
	{
		FScopedDepth Branch(BranchDepth);
		if (BranchDepth > MaxBranchDepth)
		{
			Errorf(TEXT("Branches are nested more than %d deep."), MaxBranchDepth);
			return;
		}

		Scan();
		CC_CHECK();
		Consume('(');
		CC_CHECK();

		const FValue Condition = ParseExpression();
		CC_CHECK();
		if (!RequireValue(Condition))
		{
			return;
		}
		if (!Condition.Type.IsBool() || !Condition.Type.IsScalar())
		{
			Errorf(TEXT("An if condition must be a single bool, not %s; use any() or all() to test a vector."), *GetTypeName(Condition.Type));
			return;
		}

		Consume(')');
		CC_CHECK();

		// Captured before the body runs, so the else tests the condition as it was rather than after the body's writes.
		FlushPendingStatements();
		const FString ParentCondition = Conditions.Num() > 0 ? Conditions.Last().Name : FString();
		const FString RawCondition = MakeTempName();
		EmitLine(FString::Printf(TEXT("bool %s = %s;"), *RawCondition, *Condition.Hlsl));
		FString ThenCondition = RawCondition;
		if (!ParentCondition.IsEmpty())
		{
			ThenCondition = MakeTempName();
			EmitLine(FString::Printf(TEXT("bool %s = (%s && %s);"), *ThenCondition, *ParentCondition, *RawCondition));
		}

		ParseBranchBody(ThenCondition);
		CC_CHECK();

		if (Accept(TK_else))
		{
			const FString ElseCondition = MakeTempName();
			if (ParentCondition.IsEmpty())
			{
				EmitLine(FString::Printf(TEXT("bool %s = (!%s);"), *ElseCondition, *RawCondition));
			}
			else
			{
				EmitLine(FString::Printf(TEXT("bool %s = (%s && (!%s));"), *ElseCondition, *ParentCondition, *RawCondition));
			}

			if (Peek(TK_if))
			{
				// A chain of else ifs is not nesting the user wrote, so it has its own, longer, limit. It still recurses.
				FScopedDepth Conditional(ConditionalDepth);
				FScopedDepth Chain(ElseIfChainLength);
				if (ElseIfChainLength > MaxElseIfChain)
				{
					Errorf(TEXT("An else if chain is longer than %d."), MaxElseIfChain);
					return;
				}
				Conditions.Add({ ElseCondition, ScopeDepth + 1 });
				--BranchDepth;
				// The else if is a statement of its own, so it does not carry the count of the one before it.
				StatementNodes = 0;
				ParseIf();
				++BranchDepth;
				Conditions.Pop();
			}
			else
			{
				ParseBranchBody(ElseCondition);
			}
		}
	}

	void ParseLocalDeclaration()
	{
		const bool bIsAuto = Peek(TK_auto);
		FValueType DeclaredType;
		if (!bIsAuto)
		{
			const EBaseType Base = Peek(TK_bool) ? EBaseType::Bool : Peek(TK_int) ? EBaseType::Int : EBaseType::Float;
			DeclaredType = FValueType::Make(Base, FMath::Max(LookaheadArity, 1));
		}
		Scan();
		CC_CHECK();

		if (Peek('('))
		{
			Errorf(TEXT("A constructor on its own has no effect; assign it to a local or an output."));
			return;
		}

		do
		{
			if (!Peek(TK_Identifier))
			{
				Errorf(TEXT("Expected a local name, found '%s'."), *FString(LookaheadStr));
				return;
			}
			const FString Name(LookaheadStr);
			Scan();
			CC_CHECK();

			if (FindPin(Name) != INDEX_NONE || FindLocal(Name) != nullptr || FindImport(Name) != nullptr)
			{
				Errorf(TEXT("'%s' is already declared."), *Name);
				return;
			}
			if (GetBuiltins().Contains(Name))
			{
				Errorf(TEXT("Local '%s' would hide the builtin function of that name."), *Name);
				return;
			}

			FValueType Type = DeclaredType;
			FString Initializer;
			if (Accept('='))
			{
				CC_CHECK();
				const FValue Value = ParseExpression();
				CC_CHECK();
				if (bIsAuto)
				{
					if (!RequireValue(Value))
					{
						return;
					}
					Type = Value.Type;
					Initializer = Value.Hlsl;
				}
				else if (!Convert(Value, Type, Initializer))
				{
					return;
				}
			}
			else if (bIsAuto)
			{
				Errorf(TEXT("'auto' local '%s' needs an initializer."), *Name);
				return;
			}
			else
			{
				Initializer = GetZeroValue(Type);
			}

			FLocal& Local = Locals.AddDefaulted_GetRef();
			Local.Name = Name;
			Local.HlslName = TEXT("CCL_") + Name;
			Local.Type = Type;
			Local.ScopeDepth = ScopeDepth;

			FlushPendingStatements();
			EmitLine(FString::Printf(TEXT("%s %s = %s;"), *GetTypeName(Type), *Local.HlslName, *Initializer));
		} while (Accept(','));
		CC_CHECK();

		ExpectEndOfStatement();
	}

	void ParseExpressionStatement()
	{
		const FValue Target = ParseExpression();
		CC_CHECK();

		if (Peek(CC_TOKEN(++)) || Peek(CC_TOKEN(--)))
		{
			Errorf(TEXT("'%s' is not supported; use += 1 or -= 1."), *FString(LookaheadStr));
			return;
		}

		const int32 CompoundOperator = GetCompoundAssignmentBaseOperator(LookaheadId);
		if (Peek('=') || CompoundOperator != 0)
		{
			Scan();
			CC_CHECK();
			const FValue Value = ParseExpression();
			CC_CHECK();

			FString Assignment;
			if (!BuildAssignment(Target, CompoundOperator, Value, Assignment))
			{
				return;
			}
			FlushPendingStatements();
			EmitLine(Assignment);
		}
		else if (Target.Kind == EValueKind::RValue && Target.Type.IsVoid())
		{
			// A data interface call made for its side effects or its out arguments; the call itself is already pending.
			FlushPendingStatements();
		}
		else
		{
			Errorf(TEXT("The result of this expression is not used; assign it to a local or an output."));
			return;
		}

		ExpectEndOfStatement();
	}

	bool BuildAssignment(const FValue& Target, int32 CompoundOperator, const FValue& Value, FString& OutAssignment)
	{
		if (!Target.IsAssignable())
		{
			if (Target.Kind == EValueKind::Input)
			{
				Errorf(TEXT("Input '%s' is read only; copy it into a local to change it."), *Pins[Target.PinIndex].Name);
			}
			else
			{
				Errorf(TEXT("The left hand side cannot be assigned to."));
			}
			return false;
		}
		if (Target.RepeatsComponent())
		{
			Errorf(TEXT("A swizzle that repeats a component cannot be assigned to."));
			return false;
		}

		FValue SourceValue = Value;
		if (CompoundOperator != 0)
		{
			FValue Current = Target;
			Current.Kind = EValueKind::RValue;
			SourceValue = MakeBinary(CompoundOperator, Current, Value);
			if (bHasError)
			{
				return false;
			}
		}

		FString Converted;
		if (!Convert(SourceValue, Target.Type, Converted))
		{
			return false;
		}

		if (Target.Kind == EValueKind::Output)
		{
			Pins[Target.PinIndex].bAssigned = true;
		}

		// Inside a branch, a write to anything that outlives the branch keeps its old value when the branch is not taken.
		if (Conditions.Num() > 0 && Target.TargetScopeDepth < Conditions.Last().ScopeDepth)
		{
			OutAssignment = FString::Printf(TEXT("%s = (%s ? %s : %s);"), *Target.Hlsl, *Conditions.Last().Name, *Converted, *Target.Hlsl);
		}
		else
		{
			OutAssignment = FString::Printf(TEXT("%s = %s;"), *Target.Hlsl, *Converted);
		}
		return true;
	}

	//---------------------------------------- Expressions ----------------------------------------

	FValue ParseExpression()
	{
		FScopedDepth Depth(ExpressionDepth);
		if (ExpressionDepth > MaxExpressionDepth)
		{
			Errorf(TEXT("The expression is nested too deeply."));
			return {};
		}

		FValue Condition = ParseBinaryExpression(ParseUnaryExpression(), 0);
		CC_CHECK({});

		if (!Accept('?'))
		{
			return Condition;
		}
		CC_CHECK({});
		if (!CountNode())
		{
			return {};
		}

		FValue TrueValue;
		FValue FalseValue;
		{
			FScopedDepth Conditional(ConditionalDepth);
			FScopedDepth ExpressionConditional(ExpressionConditionalDepth);
			TrueValue = ParseExpression();
			CC_CHECK({});
			Consume(':');
			CC_CHECK({});
			FalseValue = ParseExpression();
			CC_CHECK({});
		}

		if (!RequireValue(Condition) || !Condition.Type.IsBool())
		{
			if (!bHasError)
			{
				Errorf(TEXT("A ternary condition must be bool, not %s."), *GetTypeName(Condition.Type));
			}
			return {};
		}

		FValueType ResultType;
		if (!UnifyTypes({ &TrueValue, &FalseValue }, EBaseType::Int, true, TEXT("A ternary"), ResultType))
		{
			return {};
		}

		if (Condition.Type.IsScalar())
		{
			return FValue::MakeRValue(FString::Printf(TEXT("(%s ? %s : %s)"), *Condition.Hlsl, *CastTo(TrueValue, ResultType), *CastTo(FalseValue, ResultType)), ResultType);
		}

		// A vector condition selects per component, which hlsl 2021 only allows through select().
		if (!ResultType.IsScalar() && ResultType.NumComponents != Condition.Type.NumComponents)
		{
			Errorf(TEXT("A %s condition cannot select between %s values."), *GetTypeName(Condition.Type), *GetTypeName(ResultType));
			return {};
		}
		ResultType.NumComponents = Condition.Type.NumComponents;
		return FValue::MakeRValue(FString::Printf(TEXT("select(%s, %s, %s)"), *Condition.Hlsl, *CastTo(TrueValue, ResultType), *CastTo(FalseValue, ResultType)), ResultType);
	}

	FValue ParseBinaryExpression(FValue Lhs, int32 MinPrecedence)
	{
		CC_CHECK({});
		for (;;)
		{
			const int32 Operator = LookaheadId;
			const int32 Precedence = GetBinaryPrecedence(Operator);
			if (Precedence < 0 || Precedence < MinPrecedence)
			{
				return Lhs;
			}

			Scan();
			CC_CHECK({});

			FValue Rhs;
			{
				// The right of && and || is a branch in hlsl 2021, so it gets the same restrictions as an if body.
				TOptional<FScopedDepth> Conditional;
				TOptional<FScopedDepth> ExpressionConditional;
				if (Operator == CC_TOKEN(&&) || Operator == CC_TOKEN(||))
				{
					Conditional.Emplace(ConditionalDepth);
					ExpressionConditional.Emplace(ExpressionConditionalDepth);
				}

				Rhs = ParseUnaryExpression();
				CC_CHECK({});

				const int32 NextPrecedence = GetBinaryPrecedence(LookaheadId);
				if (NextPrecedence > Precedence)
				{
					Rhs = ParseBinaryExpression(Rhs, Precedence + 1);
					CC_CHECK({});
				}
			}

			Lhs = MakeBinary(Operator, Lhs, Rhs);
			CC_CHECK({});
		}
	}

	FValue MakeBinary(int32 Operator, const FValue& Lhs, const FValue& Rhs)
	{
		if (!CountNode())
		{
			return {};
		}
		const FString OperatorString = GetOperatorString(Operator);
		const FString What = FString::Printf(TEXT("Operator '%s'"), *OperatorString);
		FValueType Type;

		switch (Operator)
		{
			case '+': case '-': case '*': case '/':
			{
				if (!UnifyTypes({ &Lhs, &Rhs }, EBaseType::Int, false, *What, Type))
				{
					return {};
				}
				return FValue::MakeRValue(FString::Printf(TEXT("(%s %s %s)"), *CastTo(Lhs, Type), *OperatorString, *CastTo(Rhs, Type)), Type);
			}

			case '%': case '&': case '|': case '^': case CC_TOKEN(<<): case CC_TOKEN(>>):
			{
				if (!UnifyTypes({ &Lhs, &Rhs }, EBaseType::Int, false, *What, Type))
				{
					return {};
				}
				if (Type.Base != EBaseType::Int)
				{
					if (Operator == '%')
					{
						Errorf(TEXT("Operator '%%' needs int operands; use fmod() for floats."));
					}
					else
					{
						Errorf(TEXT("Operator '%s' needs int operands."), *OperatorString);
					}
					return {};
				}
				if (Operator == '%')
				{
					// The VM has no integer remainder, so it is written as a - (a / b) * b, which truncates the same way.
					// The operands go through temporaries so neither is evaluated twice.
					const FString TypeName = GetTypeName(Type);
					const FString Dividend = MakeTempName();
					const FString Divisor = MakeTempName();
					PendingStatements.Add(FString::Printf(TEXT("%s %s = %s;"), *TypeName, *Dividend, *CastTo(Lhs, Type)));
					PendingStatements.Add(FString::Printf(TEXT("%s %s = %s;"), *TypeName, *Divisor, *CastTo(Rhs, Type)));
					return FValue::MakeRValue(FString::Printf(TEXT("(%s - ((%s / %s) * %s))"), *Dividend, *Dividend, *Divisor, *Divisor), Type);
				}
				if (Operator == CC_TOKEN(<<) || Operator == CC_TOKEN(>>))
				{
					// A shift by 32 or more, or a negative count, is undefined; the gpu masks the count and the VM need not.
					return FValue::MakeRValue(FString::Printf(TEXT("(%s %s (%s & 31))"), *CastTo(Lhs, Type), *OperatorString, *CastTo(Rhs, Type)), Type);
				}
				return FValue::MakeRValue(FString::Printf(TEXT("(%s %s %s)"), *CastTo(Lhs, Type), *OperatorString, *CastTo(Rhs, Type)), Type);
			}

			case '<': case '>': case CC_TOKEN(<=): case CC_TOKEN(>=):
			case CC_TOKEN(==): case CC_TOKEN(!=):
			{
				const bool bIsEquality = Operator == CC_TOKEN(==) || Operator == CC_TOKEN(!=);
				if (!UnifyTypes({ &Lhs, &Rhs }, EBaseType::Int, bIsEquality, *What, Type))
				{
					return {};
				}
				return FValue::MakeRValue(FString::Printf(TEXT("(%s %s %s)"), *CastTo(Lhs, Type), *OperatorString, *CastTo(Rhs, Type)), FValueType::Make(EBaseType::Bool, Type.NumComponents));
			}

			case CC_TOKEN(&&): case CC_TOKEN(||):
			{
				if (!RequireValue(Lhs) || !RequireValue(Rhs))
				{
					return {};
				}
				if (!Lhs.Type.IsBool() || !Lhs.Type.IsScalar() || !Rhs.Type.IsBool() || !Rhs.Type.IsScalar())
				{
					Errorf(TEXT("Operator '%s' needs single bool operands; use any() or all() to reduce a vector."), *OperatorString);
					return {};
				}
				return FValue::MakeRValue(FString::Printf(TEXT("(%s %s %s)"), *Lhs.Hlsl, *OperatorString, *Rhs.Hlsl), Lhs.Type);
			}

			default:
				Errorf(TEXT("Unexpected operator '%s'."), *OperatorString);
				return {};
		}
	}

	FValue ParseUnaryExpression()
	{
		FScopedDepth Depth(ExpressionDepth);
		if (ExpressionDepth > MaxExpressionDepth)
		{
			Errorf(TEXT("The expression is nested too deeply."));
			return {};
		}

		const int32 Operator = LookaheadId;
		switch (Operator)
		{
			case '-':
			case '+':
			case '!':
			case '~':
			{
				Scan();
				CC_CHECK({});
				if (Operator == '-' && LookaheadId == TK_IntLiteral && LookaheadInt == int64(MAX_int32) + 1)
				{
					// hlsl has no literal for the smallest int either.
					Scan();
					CC_CHECK({});
					return FValue::MakeRValue(TEXT("(-2147483647 - 1)"), FValueType::Make(EBaseType::Int, 1));
				}
				const FValue Operand = ParseUnaryExpression();
				CC_CHECK({});
				if (!CountNode())
				{
					return {};
				}
				if (!RequireValue(Operand))
				{
					return {};
				}

				const bool bValid = Operator == '!' ? (Operand.Type.IsBool() && Operand.Type.IsScalar())
					: Operator == '~' ? Operand.Type.Base == EBaseType::Int
					: !Operand.Type.IsBool();
				if (!bValid)
				{
					if (Operator == '!')
					{
						Errorf(TEXT("Operator '!' needs a single bool operand."));
					}
					else if (Operator == '~')
					{
						Errorf(TEXT("Operator '~' needs an int operand."));
					}
					else
					{
						Errorf(TEXT("Unary '+' and '-' need numeric operands."));
					}
					return {};
				}
				return Operator == '+' ? FValue::MakeRValue(Operand.Hlsl, Operand.Type) : FValue::MakeRValue(FString::Printf(TEXT("(%c %s)"), TCHAR(Operator), *Operand.Hlsl), Operand.Type);
			}

			case CC_TOKEN(++):
			case CC_TOKEN(--):
				Errorf(TEXT("'%s' is not supported; use += 1 or -= 1."), *FString(LookaheadStr));
				return {};

			default:
				return ParsePostfixExpression();
		}
	}

	FValue ParsePostfixExpression()
	{
		FValue Value = ParsePrimaryExpression();
		CC_CHECK({});

		for (;;)
		{
			if (Accept('.'))
			{
				CC_CHECK({});
				if (!Peek(TK_Identifier))
				{
					Errorf(TEXT("Expected a swizzle or a function name after '.', found '%s'."), *FString(LookaheadStr));
					return {};
				}
				const FString Member(LookaheadStr);
				Scan();
				CC_CHECK({});

				Value = Value.Kind == EValueKind::DataInterface ? ParseDataInterfaceCall(Value, Member) : ApplySwizzle(Value, Member);
				CC_CHECK({});
			}
			else if (Peek('['))
			{
				Errorf(TEXT("Indexing with [] is not supported; use a swizzle such as .x instead."));
				return {};
			}
			else
			{
				return Value;
			}
		}
	}

	FValue ApplySwizzle(const FValue& Value, const FString& Member)
	{
		if (!CountNode())
		{
			return {};
		}
		if (!RequireValue(Value))
		{
			return {};
		}
		if (Member.Len() < 1 || Member.Len() > 4)
		{
			Errorf(TEXT("'%s' is not a valid swizzle."), *Member);
			return {};
		}

		static const TCHAR* const XyzwSet = TEXT("xyzw");
		static const TCHAR* const RgbaSet = TEXT("rgba");
		const TCHAR* ComponentSet = FCString::Strchr(XyzwSet, Member[0]) != nullptr ? XyzwSet : RgbaSet;
		TArray<uint8, TInlineAllocator<4>> Components;
		for (const TCHAR Char : Member)
		{
			const TCHAR* Found = Char != 0 ? FCString::Strchr(ComponentSet, Char) : nullptr;
			if (Found == nullptr)
			{
				Errorf(TEXT("'%s' is not a valid swizzle; use xyzw or rgba without mixing them."), *Member);
				return {};
			}
			const int32 Component = int32(Found - ComponentSet);
			if (Component >= Value.Type.NumComponents)
			{
				Errorf(TEXT("Swizzle '%s' reads past the end of a %s."), *Member, *GetTypeName(Value.Type));
				return {};
			}
			Components.Add(uint8(Component));
		}

		const FValueType ResultType = FValueType::Make(Value.Type.Base, Components.Num());
		auto GetSwizzleText = [](TConstArrayView<uint8> Mask)
		{
			FString Text;
			for (const uint8 Component : Mask)
			{
				Text.AppendChar(TEXT("xyzw")[Component]);
			}
			return Text;
		};

		// A scalar can be swizzled in hlsl, but not every backend accepts that, so broadcast it with a cast instead.
		if (Value.Type.IsScalar())
		{
			if (ResultType.IsScalar())
			{
				return Value;
			}
			return FValue::MakeRValue(FString::Printf(TEXT("((%s)(%s))"), *GetTypeName(ResultType), *Value.Hlsl), ResultType);
		}

		if (Value.IsAssignable())
		{
			// Composed onto the target, so a.xy.x is written as a.x and stays assignable.
			FValue Result = Value;
			TArray<uint8, TInlineAllocator<4>> Composed;
			for (const uint8 Component : Components)
			{
				Composed.Add(Value.Mask.Num() > 0 ? Value.Mask[Component] : Component);
			}
			Result.Mask = MoveTemp(Composed);
			Result.Type = ResultType;
			Result.Hlsl = Result.TargetType.IsScalar() ? Result.TargetHlsl : FString::Printf(TEXT("%s.%s"), *Result.TargetHlsl, *GetSwizzleText(Result.Mask));
			return Result;
		}

		return FValue::MakeRValue(FString::Printf(TEXT("(%s).%s"), *Value.Hlsl, *GetSwizzleText(Components)), ResultType);
	}

	FValue ParsePrimaryExpression()
	{
		switch (LookaheadId)
		{
			case '(':
			{
				Scan();
				CC_CHECK({});
				const FValue Inner = ParseExpression();
				CC_CHECK({});
				Consume(')');
				CC_CHECK({});
				if (!RequireValue(Inner))
				{
					return {};
				}
				// Every compound expression is emitted already parenthesized, so the source's own parentheses add nothing.
				return FValue::MakeRValue(Inner.Hlsl, Inner.Type);
			}

			case TK_IntLiteral:
			{
				if (LookaheadInt > MAX_int32)
				{
					Errorf(TEXT("'%s' is out of range for an int."), *FString(LookaheadStr));
					return {};
				}
				FValue Value = FValue::MakeRValue(LexToString(LookaheadInt), FValueType::Make(EBaseType::Int, 1));
				Scan();
				return Value;
			}

			case TK_FloatLiteral:
			{
				FValue Value = FValue::MakeRValue(LookaheadNumber, FValueType::Make(EBaseType::Float, 1));
				Scan();
				return Value;
			}

			case TK_true:
			case TK_false:
			{
				FValue Value = FValue::MakeRValue(Peek(TK_true) ? TEXT("true") : TEXT("false"), FValueType::Make(EBaseType::Bool, 1));
				Scan();
				return Value;
			}

			case TK_bool:
			case TK_int:
			case TK_float:
			{
				const EBaseType Base = Peek(TK_bool) ? EBaseType::Bool : Peek(TK_int) ? EBaseType::Int : EBaseType::Float;
				const FValueType Type = FValueType::Make(Base, FMath::Max(LookaheadArity, 1));
				Scan();
				CC_CHECK({});
				return ParseConstructor(Type);
			}

			case TK_Identifier:
			{
				const FString Name(LookaheadStr);
				const int32 NameLine = LookaheadLine;
				const int32 NameColumn = LookaheadColumn;
				Scan();
				CC_CHECK({});

				if (Peek('('))
				{
					if (const FImportFunction* Import = FindImport(Name))
					{
						return ParseImportCall(*Import);
					}
					if (!GetBuiltins().Contains(Name))
					{
						LookaheadLine = NameLine;
						LookaheadColumn = NameColumn;
					}
					return ParseBuiltinCall(Name);
				}
				if (const FLocal* Local = FindLocal(Name))
				{
					FValue Value;
					Value.Kind = EValueKind::Local;
					Value.Hlsl = Local->HlslName;
					Value.Type = Local->Type;
					Value.TargetHlsl = Local->HlslName;
					Value.TargetType = Local->Type;
					Value.TargetScopeDepth = Local->ScopeDepth;
					return Value;
				}
				const int32 PinIndex = FindPin(Name);
				if (PinIndex != INDEX_NONE)
				{
					const FPin& Pin = Pins[PinIndex];
					FValue Value;
					Value.PinIndex = PinIndex;
					Value.Hlsl = Pin.Name;
					Value.Type = Pin.Type;
					if (Pin.DataInterfaceClass != nullptr)
					{
						Value.Kind = EValueKind::DataInterface;
					}
					else if (Pin.bIsOutput)
					{
						Value.Kind = EValueKind::Output;
						Value.TargetHlsl = Pin.Name;
						Value.TargetType = Pin.Type;
					}
					else
					{
						Value.Kind = EValueKind::Input;
					}
					return Value;
				}
				LookaheadLine = NameLine;
				LookaheadColumn = NameColumn;
				Errorf(TEXT("Unknown identifier '%s'. Only the node's pins and declared locals can be used."), *Name);
				return {};
			}

			case TK_out:
				Errorf(TEXT("'out' is not supported; pass a variable to a data interface call to receive an output."));
				return {};

			case TK_EndOfSource:
				Errorf(TEXT("Unexpected end of code."));
				return {};

			default:
				SyntaxError();
				return {};
		}
	}

	bool ParseArguments(TArray<FValue>& OutArguments)
	{
		Consume('(');
		CC_CHECK(false);
		if (!Peek(')'))
		{
			do
			{
				OutArguments.Add(ParseExpression());
				CC_CHECK(false);
			} while (Accept(','));
		}
		Consume(')');
		return !bHasError;
	}

	FValue ParseConstructor(FValueType Type)
	{
		if (!CountNode())
		{
			return {};
		}
		TArray<FValue> Arguments;
		if (!ParseArguments(Arguments))
		{
			return {};
		}
		if (Arguments.Num() == 0)
		{
			Errorf(TEXT("%s() needs at least one argument."), *GetTypeName(Type));
			return {};
		}

		if (Arguments.Num() == 1 && !Arguments[0].Type.IsVoid() && Arguments[0].Kind != EValueKind::DataInterface && Arguments[0].Type.IsScalar())
		{
			FString Converted;
			if (!Convert(Arguments[0], Type, Converted))
			{
				return {};
			}
			return FValue::MakeRValue(CastTo(Arguments[0], Type), Type);
		}

		int32 NumComponents = 0;
		TArray<FString> Converted;
		for (const FValue& Argument : Arguments)
		{
			if (!RequireValue(Argument))
			{
				return {};
			}
			const FValueType ArgumentType = FValueType::Make(Type.Base, Argument.Type.NumComponents);
			FString& ArgumentHlsl = Converted.AddDefaulted_GetRef();
			if (!Convert(Argument, ArgumentType, ArgumentHlsl))
			{
				return {};
			}
			NumComponents += Argument.Type.NumComponents;
		}
		if (NumComponents != Type.NumComponents)
		{
			Errorf(TEXT("%s() needs %d components, but was given %d."), *GetTypeName(Type), Type.NumComponents, NumComponents);
			return {};
		}
		return FValue::MakeRValue(FString::Printf(TEXT("%s(%s)"), *GetTypeName(Type), *FString::Join(Converted, TEXT(", "))), Type);
	}

	FValue ParseBuiltinCall(const FString& Name)
	{
		if (!CountNode())
		{
			return {};
		}
		const FBuiltinDesc* Builtin = GetBuiltins().Find(Name);
		if (Builtin == nullptr)
		{
			Errorf(TEXT("Unknown function '%s'. To call a function script, import it at the top of the code, as in import Game.Functions.%s;"), *Name, *Name);
			return {};
		}
		if (Builtin->Kind == EBuiltin::ExecIndex)
		{
			return ParseExecIndexCall(Name);
		}

		TArray<FValue> Arguments;
		if (!ParseArguments(Arguments))
		{
			return {};
		}
		if (Arguments.Num() != Builtin->NumArgs)
		{
			Errorf(TEXT("%s() takes %d argument%s, but was given %d."), *Name, Builtin->NumArgs, Builtin->NumArgs == 1 ? TEXT("") : TEXT("s"), Arguments.Num());
			return {};
		}

		TArray<const FValue*, TInlineAllocator<3>> Operands;
		for (const FValue& Argument : Arguments)
		{
			Operands.Add(&Argument);
		}

		const FString What = FString::Printf(TEXT("%s()"), *Name);
		const bool bFloatOnly = Builtin->Kind != EBuiltin::Abs && Builtin->Kind != EBuiltin::MinMax && Builtin->Kind != EBuiltin::Clamp && Builtin->Kind != EBuiltin::BoolReduce;
		FValueType ArgumentType;
		if (!UnifyTypes(Operands, bFloatOnly ? EBaseType::Float : EBaseType::Int, Builtin->Kind == EBuiltin::BoolReduce, *What, ArgumentType))
		{
			return {};
		}
		if (Builtin->Kind == EBuiltin::BoolReduce && !ArgumentType.IsBool())
		{
			Errorf(TEXT("%s needs a bool argument."), *What);
			return {};
		}

		// The VM only lowers these for vectors.
		const bool bNeedsVector = Builtin->Kind == EBuiltin::Length || Builtin->Kind == EBuiltin::Normalize || Builtin->Kind == EBuiltin::Dot || Builtin->Kind == EBuiltin::Distance;
		if (bNeedsVector && ArgumentType.NumComponents < 2)
		{
			Errorf(TEXT("%s needs vector arguments."), *What);
			return {};
		}

		FValueType ResultType = ArgumentType;
		switch (Builtin->Kind)
		{
			case EBuiltin::FloatTest:
				ResultType.Base = EBaseType::Bool;
				break;
			case EBuiltin::BoolReduce:
			case EBuiltin::Length:
			case EBuiltin::Dot:
			case EBuiltin::Distance:
				ResultType.NumComponents = 1;
				break;
			case EBuiltin::Cross:
				if (ArgumentType.NumComponents != 3)
				{
					Errorf(TEXT("cross() needs float3 arguments."));
					return {};
				}
				break;
			default:
				break;
		}

		TArray<FString> Converted;
		for (const FValue& Argument : Arguments)
		{
			Converted.Add(CastTo(Argument, ArgumentType));
		}
		FString Call = FString::Printf(TEXT("%s(%s)"), *Name, *FString::Join(Converted, TEXT(", ")));
		Call = LowerForVectorVM(Name, Converted, ArgumentType, Call);

		// hlsl's sign() returns int, which reads surprisingly next to the float math it is used in.
		if (Builtin->Kind == EBuiltin::Sign)
		{
			Call = FString::Printf(TEXT("((%s)%s)"), *GetTypeName(ResultType), *Call);
		}
		return FValue::MakeRValue(MoveTemp(Call), ResultType);
	}

	// A temporary holding the value, run before the statement, so a lowering can repeat it without repeating its code. Values are pure, as data
	// interface calls already sit in temporaries, so running it unconditionally is safe.
	FString Hoist(const FString& Hlsl, FValueType Type)
	{
		const FString Name = MakeTempName();
		PendingStatements.Add(FString::Printf(TEXT("%s %s = %s;"), *GetTypeName(Type), *Name, *Hlsl));
		return Name;
	}

	// The Vector VM backend has no operation for these intrinsics, so they are written in operations it has; the gpu gets the same code.
	FString LowerForVectorVM(const FString& Name, TConstArrayView<FString> Arguments, FValueType Type, const FString& Call)
	{
		// The largest finite float. The tests are written so that negating one, which the optimizer may push into a comparison, still treats NaN right.
		const TCHAR* MaxFloat = TEXT("3.402823466e+38");
		auto IsNanOf = [MaxFloat](const FString& X) { return FString::Printf(TEXT("((abs(%s) <= %s) == (abs(%s) > %s))"), *X, MaxFloat, *X, MaxFloat); };
		if (Name == TEXT("sinh") || Name == TEXT("cosh"))
		{
			// The halving goes inside the exponentials, as exp(x - ln 2), so a result near the float limit does not overflow on the way.
			const FString X = Hoist(Arguments[0], Type);
			return FString::Printf(TEXT("(exp(%s - 0.69314718) %s exp(-%s - 0.69314718))"), *X, Name == TEXT("sinh") ? TEXT("-") : TEXT("+"), *X);
		}
		if (Name == TEXT("tanh"))
		{
			return FString::Printf(TEXT("(1.0 - 2.0 / (exp(2.0 * (%s)) + 1.0))"), *Arguments[0]);
		}
		if (Name == TEXT("smoothstep"))
		{
			const FString Min = Hoist(Arguments[0], Type);
			const FString T = Hoist(FString::Printf(TEXT("saturate(((%s) - %s) / ((%s) - %s))"), *Arguments[2], *Min, *Arguments[1], *Min), Type);
			return FString::Printf(TEXT("(%s * %s * (3.0 - 2.0 * %s))"), *T, *T, *T);
		}
		if (Name == TEXT("isnan"))
		{
			return IsNanOf(Hoist(Arguments[0], Type));
		}
		if (Name == TEXT("isinf"))
		{
			const FString X = Hoist(Arguments[0], Type);
			return FString::Printf(TEXT("(!((abs(%s) <= %s) || %s))"), *X, MaxFloat, *IsNanOf(X));
		}
		if (Name == TEXT("isfinite"))
		{
			const FString X = Hoist(Arguments[0], Type);
			return FString::Printf(TEXT("(!((abs(%s) > %s) || %s))"), *X, MaxFloat, *IsNanOf(X));
		}
		if (Name == TEXT("distance"))
		{
			return FString::Printf(TEXT("length((%s) - (%s))"), *Arguments[0], *Arguments[1]);
		}
		if ((Name == TEXT("any") || Name == TEXT("all")) && Type.NumComponents > 0)
		{
			if (Type.NumComponents == 1)
			{
				return FString::Printf(TEXT("(%s)"), *Arguments[0]);
			}
			static const TCHAR* Components[] = { TEXT("x"), TEXT("y"), TEXT("z"), TEXT("w") };
			const FString X = Hoist(Arguments[0], Type);
			TArray<FString> Parts;
			for (int32 Index = 0; Index < Type.NumComponents; ++Index)
			{
				Parts.Add(FString::Printf(TEXT("%s.%s"), *X, Components[Index]));
			}
			return FString::Printf(TEXT("(%s)"), *FString::Join(Parts, Name == TEXT("any") ? TEXT(" || ") : TEXT(" && ")));
		}
		return Call;
	}

	FValue ParseExecIndexCall(const FString& Name)
	{
		TArray<FValue> Arguments;
		if (!ParseArguments(Arguments))
		{
			return {};
		}
		if (Arguments.Num() != 0)
		{
			Errorf(TEXT("%s() takes no arguments."), *Name);
			return {};
		}
		return FValue::MakeRValue(TEXT("ExecIndex()"), FValueType::Make(EBaseType::Int, 1));
	}

	FValue ParseDataInterfaceCall(const FValue& Owner, const FString& FunctionName)
	{
		if (!CountNode())
		{
			return {};
		}
		const FPin& Pin = Pins[Owner.PinIndex];
		const TArray<FDataInterfaceFunction>& Functions = GetDataInterfaceFunctions(Pin.DataInterfaceClass);
		const FDataInterfaceFunction* Function = FindDataInterfaceFunction(Functions, FunctionName);
		const FString CallName = FString::Printf(TEXT("%s.%s"), *Pin.Name, *FunctionName);
		if (Function == nullptr)
		{
			TArray<FString> Callable;
			for (const FDataInterfaceFunction& Candidate : Functions)
			{
				if (Candidate.UnsupportedReason.IsEmpty())
				{
					Callable.Add(Candidate.Signature);
				}
			}
			Errorf(TEXT("Data interface '%s' has no function '%s'. It has: %s."), *Pin.Name, *FunctionName, Callable.IsEmpty() ? TEXT("none custom code can call") : *FString::Join(Callable, TEXT(", ")));
			return {};
		}
		if (!Function->UnsupportedReason.IsEmpty())
		{
			Errorf(TEXT("'%s' cannot be called from custom code: %s."), *CallName, *Function->UnsupportedReason);
			return {};
		}
		if (Function->bImpure && ConditionalDepth > 0)
		{
			Errorf(TEXT("'%s' changes data, so it cannot be called inside an if, a ternary or on the right of && or ||. Call it unconditionally and choose what it writes in its arguments, e.g. %s(..., bCondition ? NewValue : OldValue)."), *CallName, *CallName);
			return {};
		}

		return ParseCallArguments(CallName, Function->Inputs, Function->Outputs, nullptr);
	}

	// The arguments of a call to a data interface function or an import, and the call, which goes into the pending
	// statements. TrailingArgument, when given, is passed after the outputs.
	FValue ParseCallArguments(const FString& CallName, TConstArrayView<FValueType> Inputs, TConstArrayView<FValueType> Outputs, const TCHAR* TrailingArgument)
	{
		Consume('(');
		CC_CHECK({});
		// Arguments follow the translator's own call convention: the inputs, then a variable for each output. A call
		// given only its inputs returns its output instead, when it has exactly one.
		TArray<FValue> InputArguments;
		TArray<FValue> OutputArguments;
		if (!Peek(')'))
		{
			do
			{
				if (Peek(TK_out))
				{
					Errorf(TEXT("'%s': HLSL has no 'out' at a call; pass the variable on its own."), *CallName);
					return {};
				}
				InputArguments.Add(ParseExpression());
				CC_CHECK({});
			} while (Accept(','));
		}
		Consume(')');
		CC_CHECK({});

		auto DescribeParameters = [](TConstArrayView<FValueType> Parameters)
		{
			TArray<FString> Names;
			for (const FValueType& Parameter : Parameters)
			{
				Names.Add(GetTypeName(Parameter));
			}
			return Names.Num() > 0 ? FString::Join(Names, TEXT(", ")) : FString(TEXT("none"));
		};
		const int32 NumInputs = Inputs.Num();
		const int32 NumOutputs = Outputs.Num();
		const bool bReturnsOutput = InputArguments.Num() == NumInputs && NumOutputs <= 1;
		if (!bReturnsOutput && InputArguments.Num() != NumInputs + NumOutputs)
		{
			Errorf(TEXT("'%s' takes %d input%s (%s) followed by a variable for each of its %d output%s (%s), but was given %d argument%s."),
				*CallName, NumInputs, NumInputs == 1 ? TEXT("") : TEXT("s"), *DescribeParameters(Inputs),
				NumOutputs, NumOutputs == 1 ? TEXT("") : TEXT("s"), *DescribeParameters(Outputs),
				InputArguments.Num(), InputArguments.Num() == 1 ? TEXT("") : TEXT("s"));
			return {};
		}
		if (!bReturnsOutput)
		{
			for (int32 Index = NumInputs; Index < InputArguments.Num(); ++Index)
			{
				if (!InputArguments[Index].IsAssignable())
				{
					Errorf(TEXT("'%s': argument %d receives output %d (%s), so it must be a local or an output."), *CallName, Index + 1, Index - NumInputs + 1, *GetTypeName(Outputs[Index - NumInputs]));
					return {};
				}
				OutputArguments.Add(MoveTemp(InputArguments[Index]));
			}
			InputArguments.SetNum(NumInputs);
		}
		if (OutputArguments.Num() > 0 && ExpressionConditionalDepth > 0)
		{
			// Unlike an if body there is no condition to predicate the writes on, so they would happen regardless.
			Errorf(TEXT("'%s' cannot write its outputs into arguments inside a ternary or on the right of && or ||; call it as a statement."), *CallName);
			return {};
		}

		TArray<FString> CallArguments;
		for (int32 Index = 0; Index < InputArguments.Num(); ++Index)
		{
			FString& Argument = CallArguments.AddDefaulted_GetRef();
			if (!Convert(InputArguments[Index], Inputs[Index], Argument))
			{
				return {};
			}
		}

		// Each output lands in a temporary of exactly the declared type, so the out arguments can convert or swizzle freely.
		// The temporary is left uninitialized as the translator's own calls do: the VM compiler folds an initialized one
		// into a constant and then rejects it as an out argument.
		TArray<FString> Temps;
		for (const FValueType& OutputType : Outputs)
		{
			const FString& Temp = Temps.Add_GetRef(MakeTempName());
			PendingStatements.Add(FString::Printf(TEXT("%s %s;"), *GetTypeName(OutputType), *Temp));
			CallArguments.Add(Temp);
		}
		if (TrailingArgument != nullptr)
		{
			CallArguments.Add(TrailingArgument);
		}
		PendingStatements.Add(FString::Printf(TEXT("%s(%s);"), *CallName, *FString::Join(CallArguments, TEXT(", "))));

		for (int32 Index = 0; Index < OutputArguments.Num(); ++Index)
		{
			FString Assignment;
			if (!BuildAssignment(OutputArguments[Index], 0, FValue::MakeRValue(Temps[Index], Outputs[Index]), Assignment))
			{
				return {};
			}
			PendingStatements.Add(MoveTemp(Assignment));
		}

		if (OutputArguments.Num() == 0 && Outputs.Num() == 1)
		{
			return FValue::MakeRValue(Temps[0], Outputs[0]);
		}
		return FValue::MakeRValue(FString(), FValueType());
	}

	const FLocal* FindLocal(FStringView Name) const
	{
		for (int32 Index = Locals.Num() - 1; Index >= 0; --Index)
		{
			if (FStringView(Locals[Index].Name).Equals(Name, ESearchCase::CaseSensitive))
			{
				return &Locals[Index];
			}
		}
		return nullptr;
	}

	//---------------------------------------- Parser helpers ----------------------------------------

	bool Peek(int32 TokenId) const
	{
		return LookaheadId == TokenId;
	}

	bool Accept(int32 TokenId)
	{
		if (Peek(TokenId))
		{
			Scan();
			return true;
		}
		return false;
	}

	void Consume(int32 TokenId)
	{
		if (!Peek(TokenId))
		{
			if (Peek(TK_EndOfSource))
			{
				Errorf(TEXT("Unexpected end of code; expected '%s'."), *GetOperatorString(TokenId));
			}
			else
			{
				Errorf(TEXT("Unexpected '%s'; expected '%s'."), *FString(LookaheadStr), *GetOperatorString(TokenId));
			}
			return;
		}
		Scan();
	}

	void ExpectEndOfStatement()
	{
		if (!Accept(';') && !Peek(TK_EndOfSource))
		{
			Errorf(TEXT("Expected ';' but found '%s'."), *FString(LookaheadStr));
		}
	}

	void SyntaxError()
	{
		Errorf(TEXT("Unexpected '%s'."), *FString(LookaheadStr));
	}

	template <typename... TArgs>
	void Errorf(UE::Core::TCheckedFormatString<FString::FmtCharType, TArgs...> Format, TArgs... Args)
	{
		if (bHasError)
		{
			return;
		}
		bHasError = true;
		const FString Message = FString::Printf(Format, Args...);
		ErrorMessage = LookaheadLine > 0 ? FString::Printf(TEXT("Line %d, column %d: %s"), LookaheadLine, LookaheadColumn, *Message) : Message;
	}

	//---------------------------------------- Lexer ----------------------------------------

	void NextRune()
	{
		if (CurrRune == TEXT('\n'))
		{
			++CurrLine;
			CurrColumn = 0;
		}

		++CurrOffset;
		++CurrColumn;

		if (CurrOffset >= Source.Len())
		{
			CurrOffset = Source.Len();
			CurrRune = 0;
		}
		else
		{
			CurrRune = Source[CurrOffset];
		}
	}

	TCHAR PeekNextRune() const
	{
		return CurrOffset + 1 < Source.Len() ? Source[CurrOffset + 1] : TCHAR(0);
	}

	bool AcceptRune(TCHAR Rune)
	{
		if (CurrRune == Rune)
		{
			NextRune();
			return true;
		}
		return false;
	}

	void Scan()
	{
		LookaheadId = TK_EndOfSource;
		LookaheadStr = {};
		LookaheadArity = 0;
		CC_CHECK();

		for (;;)
		{
			while (CurrRune == TEXT(' ') || CurrRune == TEXT('\t') || CurrRune == TEXT('\r') || CurrRune == TEXT('\n'))
			{
				NextRune();
			}

			if (CurrRune == TEXT('/') && PeekNextRune() == TEXT('/'))
			{
				while (CurrRune != 0 && CurrRune != TEXT('\n'))
				{
					NextRune();
				}
				continue;
			}

			if (CurrRune == TEXT('/') && PeekNextRune() == TEXT('*'))
			{
				LookaheadLine = CurrLine;
				LookaheadColumn = CurrColumn;
				NextRune();
				NextRune();
				while (CurrRune != 0 && !(CurrRune == TEXT('*') && PeekNextRune() == TEXT('/')))
				{
					NextRune();
				}
				if (CurrRune == 0)
				{
					Errorf(TEXT("Unterminated /* comment."));
					return;
				}
				NextRune();
				NextRune();
				continue;
			}
			break;
		}

		LookaheadLine = CurrLine;
		LookaheadColumn = CurrColumn;
		const int32 Start = CurrOffset;

		if (CurrRune == 0)
		{
			return;
		}

		if (IsIdentifierStart(CurrRune))
		{
			do
			{
				NextRune();
			} while (IsIdentifierRune(CurrRune));
			LookaheadStr = Source.Mid(Start, CurrOffset - Start);
			LookaheadId = GetKeywordToken(LookaheadStr, LookaheadArity);
			return;
		}

		if (IsDigit(CurrRune) || (CurrRune == TEXT('.') && IsDigit(PeekNextRune())))
		{
			ScanNumber(Start);
			return;
		}

		ScanPunctuation(Start);
	}

	void ScanNumber(int32 Start)
	{
		bool bIsFloat = false;
		while (IsDigit(CurrRune))
		{
			NextRune();
		}
		if (CurrRune == TEXT('.'))
		{
			bIsFloat = true;
			NextRune();
			while (IsDigit(CurrRune))
			{
				NextRune();
			}
		}
		const int32 MantissaEnd = CurrOffset;
		if (CurrRune == TEXT('e') || CurrRune == TEXT('E'))
		{
			bIsFloat = true;
			NextRune();
			if (CurrRune == TEXT('+') || CurrRune == TEXT('-'))
			{
				NextRune();
			}
			if (!IsDigit(CurrRune))
			{
				Errorf(TEXT("Expected a digit in the exponent."));
				return;
			}
			while (IsDigit(CurrRune))
			{
				NextRune();
			}
		}
		const int32 NumberEnd = CurrOffset;
		if (CurrRune == TEXT('f') || CurrRune == TEXT('F'))
		{
			bIsFloat = true;
			NextRune();
		}

		LookaheadStr = Source.Mid(Start, CurrOffset - Start);
		if (IsIdentifierRune(CurrRune))
		{
			Errorf(TEXT("'%s%c' is not a valid number."), *FString(LookaheadStr), CurrRune);
			return;
		}

		const FStringView Mantissa = Source.Mid(Start, MantissaEnd - Start);
		const FStringView Exponent = Source.Mid(MantissaEnd, NumberEnd - MantissaEnd);
		if (bIsFloat)
		{
			// Written back in a canonical form (a leading and a trailing digit around the point, no suffix) that every
			// backend parses the same way.
			FString Canonical(Mantissa);
			if (Canonical.StartsWith(TEXT(".")))
			{
				Canonical.InsertAt(0, TEXT('0'));
			}
			int32 PointIndex = INDEX_NONE;
			if (!Canonical.FindChar(TEXT('.'), PointIndex))
			{
				Canonical += TEXT(".0");
			}
			else if (PointIndex == Canonical.Len() - 1)
			{
				Canonical += TEXT("0");
			}
			Canonical += Exponent;

			const double Value = FCString::Atod(*Canonical);
			if (!FMath::IsFinite(Value) || FMath::Abs(Value) > double(MAX_FLT))
			{
				Errorf(TEXT("'%s' is out of range for a float."), *FString(LookaheadStr));
				return;
			}
			LookaheadId = TK_FloatLiteral;
			LookaheadNumber = MoveTemp(Canonical);
			return;
		}

		if (Mantissa.Len() > 1 && Mantissa[0] == TEXT('0'))
		{
			// hlsl reads a leading zero as octal.
			Errorf(TEXT("'%s': integers cannot start with 0."), *FString(LookaheadStr));
			return;
		}
		int64 Value = 0;
		for (const TCHAR Digit : Mantissa)
		{
			Value = Value * 10 + (Digit - TEXT('0'));
			// One past the largest int is still scanned: negated, it is the smallest one.
			if (Value > int64(MAX_int32) + 1)
			{
				Errorf(TEXT("'%s' is out of range for an int."), *FString(LookaheadStr));
				return;
			}
		}
		LookaheadId = TK_IntLiteral;
		LookaheadInt = Value;
	}

	void ScanPunctuation(int32 Start)
	{
		const TCHAR Rune = CurrRune;
		NextRune();

		switch (Rune)
		{
			case '(': case ')': case '{': case '}': case '[': case ']': case ';': case ',': case '?': case ':': case '.': case '~':
				LookaheadId = Rune;
				break;
			case '+':
				LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(+=) : AcceptRune(TEXT('+')) ? CC_TOKEN(++) : int32('+');
				break;
			case '-':
				LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(-=) : AcceptRune(TEXT('-')) ? CC_TOKEN(--) : int32('-');
				break;
			case '*':
				LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(*=) : int32('*');
				break;
			case '/':
				LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(/=) : int32('/');
				break;
			case '%':
				LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(%=) : int32('%');
				break;
			case '^':
				LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(^=) : int32('^');
				break;
			case '!':
				LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(!=) : int32('!');
				break;
			case '=':
				LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(==) : int32('=');
				break;
			case '<':
				if (AcceptRune(TEXT('=')))
				{
					LookaheadId = CC_TOKEN(<=);
				}
				else if (AcceptRune(TEXT('<')))
				{
					LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(<<=) : CC_TOKEN(<<);
				}
				else
				{
					LookaheadId = '<';
				}
				break;
			case '>':
				if (AcceptRune(TEXT('=')))
				{
					LookaheadId = CC_TOKEN(>=);
				}
				else if (AcceptRune(TEXT('>')))
				{
					LookaheadId = AcceptRune(TEXT('=')) ? CC_TOKEN(>>=) : CC_TOKEN(>>);
				}
				else
				{
					LookaheadId = '>';
				}
				break;
			case '&':
				LookaheadId = AcceptRune(TEXT('&')) ? CC_TOKEN(&&) : AcceptRune(TEXT('=')) ? CC_TOKEN(&=) : int32('&');
				break;
			case '|':
				LookaheadId = AcceptRune(TEXT('|')) ? CC_TOKEN(||) : AcceptRune(TEXT('=')) ? CC_TOKEN(|=) : int32('|');
				break;
			case '#':
				Errorf(TEXT("Preprocessor directives are not supported. To call a function script, import it at the top of the code, as in import Game.Functions.MyFunction;"));
				return;
			case '"':
			case '\'':
				Errorf(TEXT("String and character literals are not supported."));
				return;
			default:
				Errorf(TEXT("Unexpected character '%c'."), Rune);
				return;
		}
		LookaheadStr = Source.Mid(Start, CurrOffset - Start);
	}
};

#undef CC_CHECK
#undef CC_TOKEN

} // namespace Private

bool IsImpureDataInterfaceFunction(const UClass* DataInterfaceClass, const FNiagaraFunctionSignature& FunctionSignature)
{
	// Data Channel Consume advances the read cursor but is declared as a plain read.
	const bool bConsumesDataChannel = DataInterfaceClass != nullptr && DataInterfaceClass->GetFName() == TEXT("NiagaraDataInterfaceDataChannelRead") && FunctionSignature.Name == TEXT("Consume");
	return FunctionSignature.bRequiresExecPin || FunctionSignature.bWriteFunction || bConsumesDataChannel;
}

bool IsSupportedPinType(const FNiagaraTypeDefinition& Type)
{
	return Type.IsDataInterface() || Private::GetValueTypeForPinType(Type).IsSet();
}

TArray<FFunctionInfo> GetDataInterfaceFunctions(const UClass* DataInterfaceClass)
{
	TArray<Private::FDataInterfaceFunction> Functions;
	Private::CollectDataInterfaceFunctions(DataInterfaceClass, Functions);
	TArray<FFunctionInfo> Infos;
	for (const Private::FDataInterfaceFunction& Function : Functions)
	{
		Infos.Add({ Function.Signature, Function.bImpure, Function.UnsupportedReason, Function.Description });
	}
	return Infos;
}

TArray<FFunctionInfo> GetGlobalFunctions()
{
	TArray<FFunctionInfo> Infos;
	for (const TPair<FStringView, Private::FBuiltinDesc>& Builtin : Private::GetBuiltins())
	{
		Infos.Add({ Builtin.Value.Signature, false, FString(), Builtin.Value.Description });
	}
	return Infos;
}

bool ParseImports(FStringView Source, TArray<FImport>& OutImports, FText& OutError)
{
	static const FNiagaraFunctionSignature NoPins;
	Private::FUslCompiler Compiler(NoPins, Source, {}, true);
	FCompileResult Result;
	const bool bParsed = Compiler.Run(Result);
	// The lines read before a malformed one are still returned, so they resolve and the compile reports the malformed one.
	OutImports = Compiler.GetImports();
	if (!bParsed)
	{
		OutError = Result.Errors.Num() > 0 ? Result.Errors[0] : FText();
	}
	return bParsed;
}

bool GetImportLine(FStringView ObjectPath, FString& OutLine, FText& OutError)
{
	int32 DotIndex = INDEX_NONE;
	const FString Path(ObjectPath);
	if (!Path.FindLastChar(TEXT('.'), DotIndex) || !Path.StartsWith(TEXT("/")))
	{
		OutError = FText::Format(INVTEXT("\"{0}\" is not an object path."), FText::FromString(Path));
		return false;
	}
	const FString PackageName = Path.Left(DotIndex);
	const FString ObjectName = Path.RightChop(DotIndex + 1);
	if (!FPaths::GetBaseFilename(PackageName).Equals(ObjectName, ESearchCase::CaseSensitive))
	{
		OutError = FText::Format(INVTEXT("\"{0}\" cannot be imported: its object is not named after its package, and an import line names the package."), FText::FromString(Path));
		return false;
	}
	const FString Line = FString::Printf(TEXT("import %s;"), *PackageName.RightChop(1).Replace(TEXT("/"), TEXT(".")));
	TArray<FImport> Imports;
	FText ParseError;
	if (!ParseImports(Line, Imports, ParseError) || Imports.Num() != 1)
	{
		OutError = FText::Format(INVTEXT("\"{0}\" cannot be imported: {1}"), FText::FromString(Path), ParseError);
		return false;
	}
	OutLine = Line;
	return true;
}

void DescribeImportCall(const FImportedFunction& Function, FString& OutSignature, FString& OutExampleCall)
{
	int32 DotIndex = INDEX_NONE;
	const FString Name = Function.Path.FindLastChar(TEXT('.'), DotIndex) ? Function.Path.RightChop(DotIndex + 1) : Function.Path;
	// An argument is named after its pin, as an identifier, numbered when two pins come to the same one.
	TSet<FString> UsedNames;
	TMap<const FNiagaraVariableBase*, FString> ArgumentNames;
	auto GetArgumentName = [&UsedNames, &ArgumentNames](const FNiagaraVariableBase& Variable)
	{
		if (const FString* Existing = ArgumentNames.Find(&Variable))
		{
			return *Existing;
		}
		FString Base;
		for (const TCHAR Rune : Variable.GetName().ToString())
		{
			if (Private::IsIdentifierRune(Rune))
			{
				Base.AppendChar(Rune);
			}
		}
		if (Base.IsEmpty() || !Private::IsIdentifierStart(Base[0]))
		{
			Base = TEXT("Arg") + Base;
		}
		FString Result = Base;
		for (int32 Suffix = 2; UsedNames.Contains(Result); ++Suffix)
		{
			Result = FString::Printf(TEXT("%s%d"), *Base, Suffix);
		}
		UsedNames.Add(Result);
		return ArgumentNames.Add(&Variable, Result);
	};
	auto GetArgumentType = [](const FNiagaraVariableBase& Variable)
	{
		const TOptional<Private::FValueType> Type = Private::GetValueTypeForPinType(Variable.GetType());
		return Type.IsSet() ? Private::GetTypeName(Type.GetValue()) : Variable.GetType().GetName();
	};
	TArray<FString> Parameters;
	TArray<FString> Arguments;
	for (const FNiagaraVariable& Input : Function.Inputs)
	{
		Parameters.Add(FString::Printf(TEXT("%s %s"), *GetArgumentType(Input), *GetArgumentName(Input)));
		Arguments.Add(GetArgumentName(Input));
	}
	for (const FNiagaraVariableBase& Output : Function.Outputs)
	{
		Parameters.Add(FString::Printf(TEXT("out %s %s"), *GetArgumentType(Output), *GetArgumentName(Output)));
	}
	OutSignature = FString::Printf(TEXT("%s(%s)"), *Name, *FString::Join(Parameters, TEXT(", ")));
	if (Function.Outputs.Num() == 1)
	{
		OutExampleCall = FString::Printf(TEXT("%s = %s(%s);"), *GetArgumentName(Function.Outputs[0]), *Name, *FString::Join(Arguments, TEXT(", ")));
		return;
	}
	for (const FNiagaraVariableBase& Output : Function.Outputs)
	{
		Arguments.Add(GetArgumentName(Output));
	}
	OutExampleCall = FString::Printf(TEXT("%s(%s);"), *Name, *FString::Join(Arguments, TEXT(", ")));
}

bool CanImportPinType(const FNiagaraTypeDefinition& Type)
{
	return Private::GetValueTypeForPinType(Type).IsSet();
}

bool CompileUsl(const FNiagaraFunctionSignature& Signature, FStringView Source, TConstArrayView<FImportedFunction> Imports, FCompileResult& OutResult)
{
	Private::FUslCompiler Compiler(Signature, Source, Imports, false);
	return Compiler.Run(OutResult);
}

bool CompileUsl(const FNiagaraFunctionSignature& Signature, FStringView Source, FCompileResult& OutResult)
{
	return CompileUsl(Signature, Source, {}, OutResult);
}

} // namespace UE::Niagara::CustomCode
