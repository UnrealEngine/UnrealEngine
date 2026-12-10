// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/UMSLCompiler.h"
#include "Materials/UMSLCompilerPrivate.h"

#if WITH_EDITOR
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialAttributesAggregate.h"
#include "Materials/Translation/VirtualTextureTranslation.h"

FUMSLType FUMSLType::OfEnum(const FUMSLEnum& InEnum)
{
	FUMSLType Type{ InEnum.GetType() };
	Type.Enum = &InEnum;
	return Type;
}

FUMSLParam FUMSLParam::OfEnum(FStringView InName, const FUMSLEnum& InEnum)
{
	return { .Name = InName, .Type = FUMSLType::OfEnum(InEnum) };
}

FString FUMSLEnum::GetSpelling() const
{
	return Symbol ? UE::UMSL::Private::GetQualifiedName(*Symbol) : Name;
}

namespace UE::UMSL::Private
{

// Converts a compound assignment token (+=, -=, etc.) to its base binary operator (+, -, etc.).
// Returns -1 if the token is not a compound assignment operator.
static int32 CompoundOpToBaseOp(int32 Token)
{
	switch (Token)
	{
		case CharToken("+="): return '+';
		case CharToken("-="): return '-';
		case CharToken("*="): return '*';
		case CharToken("/="): return '/';
		case CharToken("%="): return '%';
		case CharToken("&="): return '&';
		case CharToken("|="): return '|';
		case CharToken("^="): return '^';
		case CharToken("<<="): return CharToken("<<");
		case CharToken(">>="): return CharToken(">>");
		default:   return -1;
	}
}

// Returns the precedence of the binary operator token, or -1 if not a binary operator. Unlike in C and HLSL, the bitwise
// operators bind tighter than the comparisons, so A & B == C is (A & B) == C.
static int32 GetBinaryPrecedence(int32 TokenId)
{
	switch (TokenId)
	{
		case '*': case '/': case '%':
			return 110;

		case '+': case '-':
			return 100;

		case CharToken("<<"): case CharToken(">>"):
			return 90;

		case '&':
			return 80;

		case '^':
			return 75;

		case '|':
			return 70;

		case '<': case '>': case CharToken("<="): case CharToken(">="):
			return 50;

		case CharToken("=="): case CharToken("!="):
			return 40;

		case CharToken("&&"):
			return 30;

		case CharToken("||"):
			return 20;

		default:
			return -1;
	}
}

// Converts a binary operator token ID to its corresponding MIR operator enum.
static MIR::EOperator TokenIdToBinaryOperator(int32 TokenId)
{
	switch (TokenId)
	{
		case '*':			return MIR::BO_Multiply;
		case '/':			return MIR::BO_Divide;
		case '%':			return MIR::BO_Modulo;
		case '+':			return MIR::BO_Add;
		case '-':			return MIR::BO_Subtract;
		case CharToken("<<"):	return MIR::BO_BitShiftLeft;
		case CharToken(">>"):	return MIR::BO_BitShiftRight;
		case '&':			return MIR::BO_BitwiseAnd;
		case '^':			return MIR::BO_BitwiseXor;
		case '|':			return MIR::BO_BitwiseOr;
		case '<':			return MIR::BO_LessThan;
		case CharToken("<="): return MIR::BO_LessThanOrEquals;
		case '>':   		return MIR::BO_GreaterThan;
		case CharToken(">="):	return MIR::BO_GreaterThanOrEquals;
		case CharToken("=="): return MIR::BO_Equals;
		case CharToken("!="): return MIR::BO_NotEquals;
		case CharToken("&&"): return MIR::BO_And;
		case CharToken("||"): return MIR::BO_Or;
		default:    		return MIR::OperatorCount;
	}
}

// How the code spells Type (see FUMSLType::GetSpelling).
FString SpellType(const FUMSLType& InType)
{
	if (InType.Enum)
	{
		return InType.Enum->GetSpelling();
	}
	const MIR::FType Type = InType.MIRType;
	if (Type.IsVoid())
	{
		return TEXT("auto");
	}
	// A scalar or a vector; the code declares no matrix, which is spelled as MIR spells it.
	if (const TOptional<MIR::FPrimitive> Primitive = Type.AsPrimitive(); Primitive && (Primitive->IsScalar() || Primitive->IsRowVector()))
	{
		const TCHAR* ScalarName = Primitive->IsBoolean() ? TEXT("bool") : Primitive->IsInteger() ? TEXT("int") : Primitive->IsDouble() ? TEXT("double") : TEXT("float");
		const int32 NumComponents = Primitive->NumComponents();
		return NumComponents > 1 ? FString::Printf(TEXT("%s%d"), ScalarName, NumComponents) : FString(ScalarName);
	}
	// A type of the language, e.g. Texture2D or UE::FNoiseOptions, else as MIR spells it.
	const FTypeSymbol* Symbol = FUMSLBuiltins::Get().FindType(Type);
	return Symbol ? GetQualifiedName(*Symbol) : Type.GetSpelling();
}

// The place an assignable expression refers to: a variable, an attribute of it (see AttributePath) or components of it
// (see Mask), which an assignment writes.
struct FLValue
{
	FVariableSymbol* Variable = nullptr;

	// Indices of the aggregate attribute the place is within the variable, outermost first (e.g. two for a.Layer.Color).
	// Empty for the variable itself.
	TArray<int32, TInlineAllocator<4>> AttributePath;

	// The components of the attribute, or of the variable, the place is, e.g. xz in V.xz. None for all of them.
	MIR::FSwizzleMask Mask;
};

// The result of an expression: either a symbol it names, which has no value, e.g. the type UE::ESpace or the namespace UE,
// or a value, of a type and of an enum if any (see GetType). An assignable expression also refers to its place (see
// LValue). The accessors of one kind check it isn't the other.
struct FExpr
{
	// The expression naming Symbol, a type or a namespace.
	static FExpr OfSymbol(const FSymbol& InSymbol)
	{
		FExpr Expr;
		Expr.Symbol = &InSymbol;
		return Expr;
	}

	// The expression of Value, of the enum InEnum if any.
	static FExpr OfValue(MIR::FValueRef InValue, const FEnumDesc* InEnum = nullptr)
	{
		FExpr Expr;
		Expr.SetValue(InValue);
		Expr.SetEnum(InEnum);
		return Expr;
	}

	// Whether the expression names a symbol rather than computing a value.
	bool IsSymbol() const
	{
		return Symbol != nullptr;
	}

	// The symbol the expression names, of type T, null if it names none of it.
	template <typename T>
	const T* GetSymbol() const
	{
		return Symbol ? Symbol->As<T>() : nullptr;
	}

	const FSymbol* GetSymbol() const
	{
		return Symbol;
	}

	// The value, null for a variable that has none yet.
	MIR::FValueRef GetValue() const
	{
		check(!Symbol);
		return Value;
	}

	void SetValue(MIR::FValueRef InValue)
	{
		check(!Symbol);
		Value = InValue;
	}

	// The enum the value is of, e.g. ESpace for ESpace::Tangent (see FEnumDesc). Null if none.
	const FEnumDesc* GetEnum() const
	{
		check(!Symbol);
		return Enum;
	}

	void SetEnum(const FEnumDesc* InEnum)
	{
		check(!Symbol);
		Enum = InEnum;
	}

	// The type of the value: its MIR type, and its enum if any. Any for a symbol or no value.
	FUMSLType GetType() const
	{
		FUMSLType Type{ !Symbol && Value && !Value.IsPoison() ? Value->Type : MIR::FType{} };
		Type.Enum = Symbol ? nullptr : Enum;
		return Type;
	}

	// The place the expression refers to, if assignable (see FLValue::Variable).
	FLValue LValue;

	// The names of the components of the value the code reads like a swizzle, e.g. of a vector parameter or of the sample
	// of a texture parameter (see FUMSLHostValue::Channels). Empty if none.
	TConstArrayView<FString> ChannelNames;

	// The code of the expression, e.g. 'Scale' or 'Tex.Sample(UV)', which errors name it by; empty if unknown.
	FStringView Source;

	// The value of a float literal, possibly negated, e.g. -0.1. The value of the expression is the float closest to it,
	// and where a double is expected, a double of it (see FParser::GetValueFor). None for any other expression, and for a
	// literal spelled as a float, e.g. 0.1f.
	TOptional<double> FloatLiteral;

private:
	const FSymbol* Symbol = nullptr;
	MIR::FValueRef Value;
	const FEnumDesc* Enum = nullptr;
};

// The defaults the code gives the attributes of a struct it declares, null for those without one. Kept in the module
// user data, as the struct is, which reads them as the context of its constructor.
struct FStructDefaults
{
	TConstArrayView<FValueRef> Defaults;
};

// Constructs the attributes of a struct declared in UMSL code left unassigned with their defaults; null for those
// without one, which get their zero value.
static FValueRef ConstructStructAttribute(MIR::FEmitter& Em, const MIR::FAggregate& Aggregate, int32 AttributeIndex)
{
	return static_cast<const FStructDefaults*>(Aggregate.ConstructorContext)->Defaults[AttributeIndex];
}

// Returns from the parsing function if the parse has failed (see FParser::HasFailed).
#define EE_CHECK() if (HasFailed()) return {}

// The parser of UMSL: builds MIR values from the tokens of the lexer, by recursive descent.
struct FParser : TLexer<FParser>
{
	// The parser goes over the bodies of functions and loops more than once (see TLexer::Scan).
	static constexpr bool bReplaysTokens = true;

	// The memory the symbols, the scopes and the names the code and the host declare are in, which it owns. First, so
	// that it goes last.
	FMemStackBase Allocator;
	MIR::FUserData Owned{ Allocator };

	// The MIR emitter for generating instructions.
	FMaterialEmitter& Em;

	// The inputs the code reads as in[i], their value once read (see FUMSLCompiler::DeclareInputs).
	TFunction<FValueRef(FMaterialEmitter&, int32)> ReadInput;
	TArray<TOptional<FValueRef>> InputValues;

	// The number of outputs, out[i] (see FUMSLCompiler::DeclareOutputs).
	int32 NumOutputs = 1;

	// The first error, as a poison-typed value for the host to flow to its outputs (see FinishError).
	FValueRef LastError;

	// The values of the outputs once the code is parsed (see GetOutputs).
	TArray<FValueRef, TInlineAllocator<4>> OutputValues;

	// Value of the last statement parsed at the top level.
	FValueRef LastValue;

	// The outputs, out[i].
	TArray<FVariableSymbol*, TInlineAllocator<4>> OutputVariables;

	FParser(FMaterialEmitter& Em, FStringView Code)
		: TLexer{ Code }
		, Em{ Em }
	{
		HostScope = PushScope(nullptr);
		ModuleScope = PushScope(HostScope);
		CurrentScope = PushScope(ModuleScope);
	}

	// Parses the entire code string: initializes lexer and output slots, parses all statements, then checks that every
	// output has a value.
	bool Run()
	{
		FErrorScope ErrorScope(*this);
		Setup();
		if (!HasFailed())
		{
			ParseOutputs();
		}
		FinishError();
		return !HasFailed();
	}

	// Parses the code and gathers the values of its outputs.
	int32 ParseOutputs()
	{
		// The outputs start unassigned. They are the first variables, which the locals follow.
		for (int32 Index = 0; Index < NumOutputs; ++Index)
		{
			OutputVariables.Add(Owned.New<FVariableSymbol>(FVariableSymbol::MakeOutput(Index)));
			Variables.Add(OutputVariables.Last());
		}

		// Parse all statements in the code block.
		LastValue = ParseBlock();
		EE_CHECK();

		// The first output takes the value of the last statement, if an expression, when the code doesn't assign it.
		OutputValues.Reset();
		for (int32 Index = 0; Index < OutputVariables.Num(); ++Index)
		{
			const FValueRef Value = OutputVariables[Index]->Value;
			OutputValues.Add(Value || Index > 0 ? Value : LastValue);
			if (!OutputValues.Last())
			{
				Errorf(TEXT("Unspecified output with index '%d' (missing 'out[%d] = ...')."), Index, Index);
				return {};
			}
		}
		return {};
	}

	//---------------------------------------- Errors ----------------------------------------
	//
	// Every error of the code is reported through the emitter, by the parser (see Errorf) or by the emitter itself, e.g. a
	// cast that fails. While the code is parsed, the parser is the frontend of the emitter (see FErrorScope): it locates
	// each error where the code is being parsed, and an error ends the parse (see HasFailed), in every profile: UMSL has no
	// legacy translator to mirror, whose errors the compatibility profile only reports if their value is used.

	// A position in the code.
	struct FLocation
	{
		int32 Line = 0;
		int32 Column = 0;
	};

	// Where the errors reported now are, if not at the lookahead token: set while a construct parsed before it is checked
	// or emitted (see FErrorLocationScope).
	TOptional<FLocation> ErrorLocation;

	// The calls of the functions of the code being expanded, the innermost last, which the errors of their bodies tell.
	struct FCallFrame
	{
		FLocation Location;
		FStringView FunctionName;
	};
	TArray<FCallFrame, TInlineAllocator<4>> CallStack;

	// Whether an error was reported, and its text as the frontend formats it, for the first one.
	bool bHasError = false;
	FString FirstError;

	// Whether the parse has failed: an error was reported, or the emitter waits for a value the host isn't done building.
	// Parsing functions then return (see EE_CHECK).
	bool HasFailed() const
	{
		return Em.IsInvalid() || bHasError;
	}

	// While in scope, the errors reported are located at Line and Column rather than at the lookahead token.
	struct FErrorLocationScope : TGuardValue<TOptional<FLocation>>
	{
		FErrorLocationScope(FParser& Parser, int32 Line, int32 Column)
			: TGuardValue(Parser.ErrorLocation, FLocation{ Line, Column })
		{
		}
	};

	// While in scope, the frontend of the emitter: it starts each error emitted with its location in the code, after the
	// calls of the functions of the code it comes from, and notes that the parse failed.
	struct FErrorScope : MIR::FFrontendOverrideScope
	{
		explicit FErrorScope(FParser& InParser)
			: FFrontendOverrideScope(InParser.Em)
			, Parser(InParser)
		{
		}

		virtual FString FormatError(FStringView Message, TConstArrayView<const void*> Sources) override
		{
			FString Located;
			for (const FCallFrame& Frame : Parser.CallStack)
			{
				Located.Appendf(TEXT("%sIn the call of '%.*s': "), *FormatErrorLocation(Frame.Location.Line, Frame.Location.Column), Frame.FunctionName.Len(), Frame.FunctionName.GetData());
			}
			const FLocation Location = Parser.ErrorLocation.Get(FLocation{ Parser.LookaheadLine, Parser.LookaheadColumn });
			Located += FormatErrorLocation(Location.Line, Location.Column);
			Located += Message;

			FString Formatted = FFrontendOverrideScope::FormatError(Located, Sources);
			if (!Parser.bHasError)
			{
				Parser.bHasError = true;
				Parser.FirstError = Formatted;
			}
			return Formatted;
		}

	private:
		FParser& Parser;
	};

	// Reports an error, located at the lookahead token, or where FErrorLocationScope says.
	template <typename... TArgs>
	void Errorf(UE::Core::TCheckedFormatString<FString::FmtCharType, TArgs...> Fmt, TArgs... Args)
	{
		const FValueRef Error = Em.Error(FString::Printf(Fmt, Args...));
		if (!LastError)
		{
			LastError = Error;
		}
	}

	// Reports an error located at Line and Column.
	template <typename... TArgs>
	void ErrorfAt(int32 Line, int32 Column, UE::Core::TCheckedFormatString<FString::FmtCharType, TArgs...> Fmt, TArgs... Args)
	{
		const FErrorLocationScope Location(*this, Line, Column);
		Errorf(Fmt, Args...);
	}

	// Reports an error of the host of the code, located at the lookahead token (see FUMSLCompiler::Errorf).
	void ReportHostError(const FString& Message)
	{
		FErrorScope ErrorScope(*this);
		Errorf(TEXT("%s"), *Message);
		FinishError();
	}

	// Makes sure the host has the poison value of the first error to flow to its outputs. An error the emitter reported
	// may have left the parser none: in the compatibility profile the emitter defers its errors into values, which the
	// parse, ending there, never gets to use.
	void FinishError()
	{
		if (!bHasError || LastError)
		{
			return;
		}
		LastError = Em.IsCompatibilityMode() ? Em.AnalysisError(MIR::FType::MakePoison(), FirstError) : Em.Invalid();
	}

	// Ends the parse on a poison value, e.g. the value of an input whose expression failed, which the host flows to its
	// outputs. Call before inspecting the type of a value, as the poison type isn't the type the code expects, e.g. not a
	// primitive.
	bool CheckIsPoison(FValueRef Value)
	{
		if (!Value.IsPoison())
		{
			return false;
		}
		bHasError = true;
		if (!LastError)
		{
			LastError = Value;
		}
		return true;
	}

	// The parser recurses into the statements and expressions nested in the ones it parses, and into the bodies of the
	// functions the code calls, so it bounds how deep they nest rather than overflow its stack, and how many calls the code
	// expands, as each call of a function emits its body again.
	static constexpr int32 MaxNestingDepth = 64;
	static constexpr int32 MaxFunctionExpansions = 4096;
	int32 NestingDepth = 0;
	int32 NumFunctionExpansions = 0;

	// Returns whether the statement or expression being entered, which the caller counted in NestingDepth, is within the
	// depth the parser supports. Reports an error otherwise.
	bool CheckNestingDepth()
	{
		if (NestingDepth <= MaxNestingDepth)
		{
			return true;
		}
		Errorf(TEXT("The code is nested too deeply: more than %d statements, expressions and calls of functions within each other."), MaxNestingDepth);
		return false;
	}

	//---------------------------------------- Parser ----------------------------------------

	// Parses a sequence of statements, separated by optional semicolons.
	FValueRef ParseBlock()
	{
		// Skip leading semicolons.
		while (Accept(';'))
		{ }

		FValueRef Last{};
		while (!Peek(TK_EndOfSource))
		{
			Last = ParseStatement();
			EE_CHECK();

			// Skip trailing semicolons.
			while (Accept(';'))
			{ }
		}

		return Last;
	}

	// Parses a braced block of statements, in a scope of its own.
	int32 ParseScopedBlock()
	{
		Consume('{');
		EE_CHECK();

		const int32 Scope = EnterScope();
		while (!Accept('}'))
		{
			if (Peek(TK_EndOfSource))
			{
				Errorf(TEXT("Expected '}'."));
				return {};
			}
			if (!Accept(';'))
			{
				ParseStatement();
			}
			EE_CHECK();
		}
		LeaveScope(Scope);
		return {};
	}

	// Parses the body of an 'if', 'else' or 'for' in a scope of its own: a braced block or a single statement.
	int32 ParseEmbeddedStatement()
	{
		if (Peek('{'))
		{
			return ParseScopedBlock();
		}

		const int32 Scope = EnterScope();
		ParseStatement();
		EE_CHECK();
		Accept(';');
		LeaveScope(Scope);
		return {};
	}

	// Opens the scope of a block for the locals declared from now on. Returns the scope to pass to LeaveScope().
	int32 EnterScope()
	{
		++ScopeDepth;
		CurrentScope = PushScope(CurrentScope);
		return Variables.Num();
	}

	// Closes the scope of the block, whose locals go out of scope.
	void LeaveScope(int32 Scope)
	{
		Variables.SetNum(Scope);
		CurrentScope = PopScope();
		--ScopeDepth;
	}

	// Pushes a scope in Parent, null for the outermost one, and returns it. It reuses one popped before, if any.
	FScope* PushScope(FScope* Parent)
	{
		FScope* const Scope = FreeScopes.IsEmpty() ? Owned.New<FScope>() : FreeScopes.Pop(EAllowShrinking::No);
		Scope->Parent = Parent;
		return ScopeStack.Add_GetRef(Scope);
	}

	// Pops the innermost scope and returns the one around it.
	FScope* PopScope()
	{
		FScope* const Parent = ScopeStack.Last()->Parent;
		PopScopes(ScopeStack.Num() - 1);
		return Parent;
	}

	// Pops the innermost scopes, until NumScopes are left, keeping them for the scopes pushed next.
	void PopScopes(int32 NumScopes)
	{
		while (ScopeStack.Num() > NumScopes)
		{
			FScope* const Scope = ScopeStack.Pop(EAllowShrinking::No);
			Scope->Symbols.Reset();
			FreeScopes.Add(Scope);
		}
	}

	// Declares the local Name of Type, holding Value, in the current scope.
	FVariableSymbol* DeclareLocal(FStringView Name, FUMSLType Type, FValueRef Value)
	{
		FVariableSymbol* const Local = Owned.New<FVariableSymbol>(Name, Type, Value);
		CurrentScope->Add(*Local);
		Variables.Add(Local);
		return Local;
	}

	// Declares the constant Name of Type, of Value. At the top level, it is declared in the scope of the module, where the
	// functions declared after it see it. It isn't part of the state of the control flow, as it never changes.
	void DeclareConstant(FStringView Name, FUMSLType Type, FValueRef Value)
	{
		FScope* const Scope = ScopeDepth == 0 && !CurrentFunction ? ModuleScope : CurrentScope;
		Scope->Add(*Owned.New<FVariableSymbol>(Name, Type, Value, /*bConstant*/ true));
	}

	// Declares the index Name of a 'for' loop, an int of Value in the iteration being parsed, in the current scope. The
	// code can't assign it, so it isn't part of the state of the control flow either.
	void DeclareLoopIndex(FStringView Name, FValueRef Value)
	{
		FVariableSymbol* const Index = Owned.New<FVariableSymbol>(Name, FUMSLType(MIR::FType::MakeIntScalar()), Value);
		Index->bLoopIndex = true;
		CurrentScope->Add(*Index);
	}

	// Declares the TType of Args in the scope of the module, where the functions see it.
	template <typename TType, typename... TArgs>
	TType& DeclareType(TArgs&&... Args)
	{
		return UE::UMSL::Private::DeclareType(*ModuleScope, *Owned.New<TType>(Forward<TArgs>(Args)...));
	}

	// The symbol declared by the code or the host that Name refers to from Scope, null if none.
	FSymbol* LookupDeclared(FStringView Name, const FScope* Scope) const
	{
		for (; Scope; Scope = Scope->Parent)
		{
			if (FSymbol* const Symbol = Scope->Find(Name))
			{
				return Symbol;
			}
		}
		return nullptr;
	}

	// The symbol Name refers to from Scope, the current one by default: one the code or the host declares in it or around
	// it, or a symbol of the language. Null if none.
	const FSymbol* Lookup(FStringView Name, const FScope* Scope = nullptr) const
	{
		if (const FSymbol* Declared = LookupDeclared(Name, Scope ? Scope : CurrentScope))
		{
			return Declared;
		}
		return FUMSLBuiltins::Get().GetScope().Find(Name);
	}

	// Parses a name, qualified by '::' for a member of a namespace or of a type, e.g. Scale, UE::GameTime or
	// UE::ESpace::World, whose first identifier is the lookahead token. Returns its symbol, and where its last identifier
	// is in OutLine and OutColumn; null if it names none, which it reports if bReportErrors. In scan mode, a name may be
	// unknown (see EMode::Scan): it is parsed to its end, and only its syntax errors are reported.
	const FSymbol* ParseQualifiedName(bool bReportErrors, int32& OutLine, int32& OutColumn)
	{
		const bool bReportUnknown = bReportErrors && !IsScanning();
		const FStringView Name = LookaheadStr;
		OutLine = LookaheadLine;
		OutColumn = LookaheadColumn;
		Scan();
		const FSymbol* Symbol = Lookup(Name);
		if (!Symbol && bReportUnknown)
		{
			ErrorfAt(OutLine, OutColumn, TEXT("Unknown identifier '%.*s'.%s"), Name.Len(), Name.GetData(), *SuggestQualifiedName(Name));
			return nullptr;
		}

		// The members of an unknown name are unknown too.
		while ((!Symbol || Symbol->Members) && Peek(CharToken("::")))
		{
			Scan();
			if (!Peek(TK_Identifier))
			{
				if (bReportErrors)
				{
					Expect(TK_Identifier);
				}
				return nullptr;
			}
			const FStringView Member = LookaheadStr;
			OutLine = LookaheadLine;
			OutColumn = LookaheadColumn;
			Scan();
			if (!Symbol)
			{
				continue;
			}
			const FSymbol* const Found = Symbol->Members->Find(Member);
			if (!Found && bReportUnknown)
			{
				const FErrorLocationScope Location(*this, OutLine, OutColumn);
				ReportNoScopeMember(*Symbol, Member);
				return nullptr;
			}
			Symbol = Found;
		}
		return Symbol;
	}

	// Reports that Owner, a namespace or a type, has no member Member.
	void ReportNoScopeMember(const FSymbol& Owner, FStringView Member)
	{
		const FString OwnerName = GetQualifiedName(Owner);
		const FTypeSymbol* Type = Owner.As<FTypeSymbol>();
		if (Owner.As<FNamespaceSymbol>())
		{
			Errorf(TEXT("'%.*s' is not a member of namespace '%s'."), Member.Len(), Member.GetData(), *OwnerName);
		}
		else if (Type && Type->Type.Enum)
		{
			Errorf(TEXT("'%.*s' is not a value of '%s' (expected %s)."), Member.Len(), Member.GetData(), *OwnerName, *Type->Type.Enum->JoinValueNames());
		}
		else
		{
			Errorf(TEXT("'%.*s' is not a member of '%s'."), Member.Len(), Member.GetData(), *OwnerName);
		}
	}

	// The suggestion of an error about the unknown name Name: the members of the namespaces of the language it may mean,
	// e.g. " Did you mean 'UE::GameTime'?", or empty if none.
	static FString SuggestQualifiedName(FStringView Name)
	{
		const TArray<FString> Names = FUMSLBuiltins::Get().FindQualifiedNames(Name);
		return Names.IsEmpty() ? FString() : FString::Printf(TEXT(" Did you mean '%s'?"), *FString::Join(Names, TEXT("' or '")));
	}

	// How errors name Symbol, e.g. "a local" or "an input".
	FString DescribeSymbol(const FSymbol& Symbol) const
	{
		switch (Symbol.Kind)
		{
			case ESymbolKind::Variable:
			{
				const FVariableSymbol& Variable = *Symbol.As<FVariableSymbol>();
				return Variable.bConstant ? TEXT("a constant") : Variable.bLoopIndex ? TEXT("the index of a 'for' loop") : TEXT("a local");
			}

			case ESymbolKind::Function:
			{
				const FFunctionSymbol& Function = *Symbol.As<FFunctionSymbol>();
				return Function.Origin == EFunctionOrigin::Code ? TEXT("a function")
					: Function.Origin == EFunctionOrigin::Extern ? TEXT("an external declaration")
					: Function.Function->Kind == EUMSLFunctionKind::Value ? TEXT("a builtin")
					: TEXT("a builtin function");
			}

			case ESymbolKind::Type:
				return Symbol.As<FTypeSymbol>()->Type.Enum ? TEXT("an enum") : TEXT("a type");

			case ESymbolKind::EnumValue:
				return TEXT("a value of an enum");

			case ESymbolKind::HostValue:
				return Symbol.As<FHostSymbol>()->Desc.KindNoun;

			case ESymbolKind::Namespace:
				return TEXT("a namespace");

			case ESymbolKind::Pins:
				return Symbol.As<FPinsSymbol>()->bOutputs ? TEXT("the outputs") : TEXT("the inputs");
		}
		return {};
	}

	//------------------------------------- Control flow -------------------------------------
	//
	// Code is emitted as it is parsed, so control flow is resolved by tracking the values of the locals and outputs:
	// the state. An 'if' parses each arm from the same state, then merges the states the arms leave by branching on
	// the values that differ. A 'for' carries the state the loop assigns as the iteration value of a MIR loop, and its
	// 'break' and 'continue' statements record the state at their point with the condition of the path to it. When
	// several values flow through a branch or a loop, they are packed in a MIR tuple so they share it, rather than
	// emitting a branch or loop per value.

	// A slot of the state is a variable in scope, by index in Variables: the outputs, then the locals.
	using FState = TArray<FValueRef, TInlineAllocator<16>>;

	// Returns the current values of the first NumVariables variables declared.
	FState CaptureState(int32 NumVariables) const
	{
		FState State;
		State.Reserve(NumVariables);
		for (int32 i = 0; i < NumVariables; ++i)
		{
			State.Add(Variables[i]->Value);
		}
		return State;
	}

	// Sets the values of the first NumVariables variables declared to the state.
	void RestoreState(const FState& State, int32 NumVariables)
	{
		for (int32 i = 0; i < NumVariables; ++i)
		{
			Variables[i]->Value = State[i];
		}
	}

	// Returns whether the value of the variable of the slot can flow through branches and loops (see
	// MIR::FType::IsStorable). Reports an error otherwise (e.g. for a texture).
	bool CheckSlotIsStorable(int32 Slot, FValueRef Value)
	{
		if (Value->Type.IsStorable())
		{
			return true;
		}
		Errorf(TEXT("%s of type '%s' cannot be assigned under control flow; only primitives and structs can."), *Variables[Slot]->GetDisplayName(), *Value->Type.GetSpelling());
		return false;
	}

	// A 'break' or 'continue' of a loop body: the condition of the path to it within the iteration (null when always
	// taken), and the state at that point.
	struct FLoopExit
	{
		FValueRef Condition;
		FState State;
		bool bIsBreak = false;
	};

	// A loop whose body is being parsed.
	struct FLoopContext
	{
		// The number of outer variables in the state of the loop.
		int32 NumVariables = 0;

		// The 'break' and 'continue' statements reached, in order.
		TArray<FLoopExit, TInlineAllocator<2>> Exits;
	};

	// The loops being parsed, the innermost last. On the heap, as the contexts are large, and a call expanded sets them
	// aside (see ExpandFunction).
	TArray<FLoopContext> LoopStack;

	// The condition of the path being parsed within the innermost loop iteration, null when always taken.
	FValueRef PathCondition;

	// Whether the path being parsed has reached a 'break' or 'continue', making the code that follows unreachable.
	bool bPathExited = false;

	// Returns the condition of the path being parsed, further conditioned by Condition.
	FValueRef GetSubPathCondition(FValueRef Condition)
	{
		return PathCondition ? Em.And(PathCondition, Condition) : Condition;
	}

	// Parses an if statement, with an optional else:
	//   if (Condition) Statement [else Statement]
	// Both arms are parsed, and the locals and outputs they leave different are selected by a single branch on the tuple
	// of their values, so work feeding a single arm can stay scoped to it. A constant condition selects its arm instead,
	// which may then assign values no branch can select, e.g. textures.
	// An arm that always breaks or continues doesn't reach the code after the 'if', which continues from the other arm.
	int32 ParseIf()
	{
		const int32 IfLine = LookaheadLine;
		const int32 IfColumn = LookaheadColumn;
		Scan();
		EE_CHECK();

		const FValueRef Condition = ParseCondition();
		EE_CHECK();

		// In scan mode, the condition is unknown: the arms are only parsed.
		if (IsScanning())
		{
			ParseEmbeddedStatement();
			EE_CHECK();
			if (Accept(TK_else))
			{
				EE_CHECK();
				ParseEmbeddedStatement();
			}
			return {};
		}

		// Parse each arm from the state before the 'if'. In a loop, track the path condition for 'break' and 'continue'.
		const int32 NumVariables = Variables.Num();
		const FState BeforeState = CaptureState(NumVariables);
		const bool bIsInLoop = !LoopStack.IsEmpty();
		const FValueRef OuterPathCondition = PathCondition;
		const bool bOuterPathExited = bPathExited;

		if (bIsInLoop)
		{
			PathCondition = GetSubPathCondition(Condition);
		}
		ParseEmbeddedStatement();
		EE_CHECK();
		const FState ThenState = CaptureState(NumVariables);
		const bool bThenExited = bPathExited;

		FState ElseState = BeforeState;
		RestoreState(BeforeState, NumVariables);
		PathCondition = OuterPathCondition;
		bPathExited = bOuterPathExited;
		if (Accept(TK_else))
		{
			EE_CHECK();
			if (bIsInLoop)
			{
				PathCondition = GetSubPathCondition(Em.Not(Condition));
			}
			ParseEmbeddedStatement();
			EE_CHECK();
			ElseState = CaptureState(NumVariables);
		}
		const bool bElseExited = bPathExited;
		PathCondition = OuterPathCondition;

		bPathExited = bThenExited && bElseExited;
		if (bThenExited || bElseExited)
		{
			RestoreState(bThenExited ? ElseState : ThenState, NumVariables);
			return {};
		}
		MergeArms(Condition, ThenState, ElseState, IfLine, IfColumn, TEXT("'if'"));
		return {};
	}

	// Continues from the states the arms of the if statement or conditional expression Construct leave, ThenState where
	// Condition is true and ElseState where it is false, selecting the values of the variables they leave different.
	// Errors point at Line and Column.
	void MergeArms(FValueRef Condition, const FState& ThenState, const FState& ElseState, int32 Line, int32 Column, const TCHAR* Construct)
	{
		const FErrorLocationScope Location(*this, Line, Column);
		const int32 NumVariables = ThenState.Num();

		// A constant condition selects its arm at translation time, so the values of the arms aren't branched on, and the
		// other arm may leave an output unassigned.
		if (const TOptional<bool> ConstantCondition = Condition->TryGetConstantBool())
		{
			RestoreState(*ConstantCondition ? ThenState : ElseState, NumVariables);
			return;
		}

		// Collect the slots the arms leave different.
		TArray<int32, TInlineAllocator<16>> Slots;
		TArray<FValueRef, TInlineAllocator<16>> ThenValues;
		TArray<FValueRef, TInlineAllocator<16>> ElseValues;
		for (int32 Slot = 0; Slot < ThenState.Num(); ++Slot)
		{
			FValueRef ThenValue = ThenState[Slot];
			FValueRef ElseValue = ElseState[Slot];
			if (ThenValue == ElseValue)
			{
				continue;
			}
			if (CheckIsPoison(ThenValue) || CheckIsPoison(ElseValue))
			{
				return;
			}

			// Only outputs can be unassigned.
			if (!ThenValue || !ElseValue)
			{
				Errorf(TEXT("%s is assigned on only one side of the %s; assign it on both sides or before the %s."), *Variables[Slot]->GetDisplayName(), Construct, Construct);
				return;
			}

			if (!CheckSlotIsStorable(Slot, ThenValue) || !CheckSlotIsStorable(Slot, ElseValue))
			{
				return;
			}

			Slots.Add(Slot);
			ThenValues.Add(ThenValue);
			ElseValues.Add(ElseValue);
		}

		if (Slots.IsEmpty())
		{
			return;
		}

		// Branch once on the tuple of the values, then unpack the result into the slots. The branch converts outputs
		// assigned values of different types on each side to their common type.
		FValueRef Result = Em.Branch(Condition, Em.Tuple(ThenValues), Em.Tuple(ElseValues));
		if (HasFailed() || CheckIsPoison(Result))
		{
			return;
		}

		// The slots both arms leave the same keep their value, which may differ from the one before the arms.
		FState MergedState = ElseState;
		for (int32 i = 0; i < Slots.Num(); ++i)
		{
			MergedState[Slots[i]] = Em.Subscript(Result, i);
		}
		RestoreState(MergedState, NumVariables);
	}

	// Parses the condition of an 'if', between parentheses, and returns it as a bool; null on error, and in scan mode, where
	// it is unknown.
	FValueRef ParseCondition()
	{
		Consume('(');
		EE_CHECK();

		FValueRef Condition = ParseValueExpression();
		EE_CHECK();
		if (!IsScanning())
		{
			Condition = ToCondition(Condition);
			EE_CHECK();
		}

		Consume(')');
		EE_CHECK();
		return Condition;
	}

	// Converts Value to the bool a condition tests, so a constant condition is recognized whatever its type; null on error.
	FValueRef ToCondition(FValueRef Value)
	{
		if (CheckIsPoison(Value))
		{
			return {};
		}
		const FValueRef Condition = Em.Cast(Value, MIR::FType::MakeBoolScalar());
		EE_CHECK();
		if (CheckIsPoison(Condition))
		{
			return {};
		}
		return Condition;
	}

	// Parses a static if statement, whose 'static' was scanned, with an optional else:
	//   static if (Condition) Statement [else Statement]
	// The condition must be constant. Only the arm it selects is parsed and emitted; the other one is only scanned (see
	// EMode::Scan), so it may use what the translation can't, e.g. a builtin a platform lacks. In scan mode, the condition
	// is unknown, so both arms are scanned.
	int32 ParseStaticIf()
	{
		const int32 IfLine = LookaheadLine;
		const int32 IfColumn = LookaheadColumn;
		Scan();
		EE_CHECK();

		const FValueRef Condition = ParseCondition();
		EE_CHECK();
		TOptional<bool> Constant;
		if (!IsScanning())
		{
			Constant = Condition->TryGetConstantBool();
			if (!Constant)
			{
				ErrorfAt(IfLine, IfColumn, TEXT("The condition of a 'static if' must be constant."));
				return {};
			}
		}

		auto ParseArm = [this](bool bSelected)
		{
			if (bSelected)
			{
				ParseEmbeddedStatement();
				return;
			}
			ParseInScanMode(nullptr, [this] { ParseEmbeddedStatement(); });
		};
		ParseArm(!Constant || *Constant);
		EE_CHECK();
		if (Accept(TK_else))
		{
			EE_CHECK();
			ParseArm(!Constant || !*Constant);
		}
		return {};
	}

	//--------------------------------------- Scan mode --------------------------------------
	//
	// Some code is parsed without being emitted, in scan mode: the body of a 'for' loop before it is emitted, to find the
	// variables it may assign, which make the state of the loop; the arm of a 'static if' its condition doesn't select,
	// which may use what the translation can't, e.g. a builtin a platform lacks; and the body of a function at its
	// declaration, which only its calls emit. The grammar is the same, so the syntax errors are reported, but what the code
	// means isn't known: the values of the expressions are unknown, and so may be names. Nothing is emitted nor read from
	// the host. Declarations declare variables of no value in the scopes, so names resolve to the variables they name, e.g.
	// a local shadowing another, and assignments record the variables they assign (see AssignedVariables).

	enum class EMode : uint8
	{
		// The code is parsed and emitted.
		Emit,

		// The code is only parsed (see above).
		Scan,
	};

	EMode Mode = EMode::Emit;

	// The variables the code assigns, which the scan collects, if any (see ParseInScanMode).
	using FAssignedVariables = TArray<const FVariableSymbol*, TInlineAllocator<16>>;
	FAssignedVariables* AssignedVariables = nullptr;

	bool IsScanning() const
	{
		return Mode == EMode::Scan;
	}

	// Calls Parse in scan mode, collecting the variables the code it parses assigns in Targets if not null, or in the
	// targets of the scan around it otherwise.
	template <typename TParse>
	void ParseInScanMode(FAssignedVariables* Targets, TParse&& Parse)
	{
		const EMode OuterMode = Mode;
		FAssignedVariables* const OuterTargets = AssignedVariables;
		Mode = EMode::Scan;
		if (Targets)
		{
			AssignedVariables = Targets;
		}
		Parse();
		AssignedVariables = OuterTargets;
		Mode = OuterMode;
	}

	// Parses the arguments of a call in scan mode, between parentheses if any, of a function that may be unknown.
	int32 ScanArguments()
	{
		if (!Accept('('))
		{
			return {};
		}
		EE_CHECK();
		if (!Peek(')'))
		{
			do
			{
				ParseExpression();
				EE_CHECK();
			} while (Accept(','));
		}
		Consume(')');
		return {};
	}

	// Parses a for loop, which runs its body a number of times known at translation time:
	//   for (int Index : Count) Statement
	// Index is an int local in [0, Count), declared int or auto, and Count a non-negative constant integer. 'break' and
	// 'continue' in the body, under any condition, end the loop or the current iteration.
	//
	// The loop is emitted as a MIR loop whose iteration value is the tuple of the locals and outputs the body assigns.
	// Each 'break' and 'continue' records the state at that point and the condition of the path to it. The state of the
	// next iteration is selected among them by a chain of branches in the order they appear, as the first one reached
	// wins, and a 'break' reached stops the loop after the current iteration through the condition of the MIR loop.
	int32 ParseFor()
	{
		const int32 ForLine = LookaheadLine;
		const int32 ForColumn = LookaheadColumn;
		Scan();
		EE_CHECK();

		// 1. The header: (int Index : Count).

		Consume('(');
		EE_CHECK();

		// The index is declared with its type, which is int.
		if (!(Peek(TK_int) && LookaheadArity <= 1) && !Peek(TK_auto))
		{
			Errorf(TEXT("A 'for' index is an int: write 'for (int i : 8)' or 'for (auto i : 8)'."));
			return {};
		}
		Scan();
		EE_CHECK();

		Expect(TK_Identifier);
		EE_CHECK();
		const FStringView IndexName = LookaheadStr;
		const int32 IndexLine = LookaheadLine;
		const int32 IndexColumn = LookaheadColumn;
		Scan();
		EE_CHECK();
		if (Peek('='))
		{
			Errorf(TEXT("C-like 'for' loops aren't supported: write 'for (int i : 8)' to run a body 8 times."));
			return {};
		}
		Consume(':');
		EE_CHECK();

		// The count is parsed before the index is declared, so it can't refer to it.
		const FValueRef Count = ParseValueExpression();
		EE_CHECK();
		if (IsScanning())
		{
			Consume(')');
			EE_CHECK();
			return ScanForBody(IndexName);
		}
		if (CheckIsPoison(Count))
		{
			return {};
		}
		const TOptional<MIR::TInteger> CountConstant = Count->Type.IsInteger() && Count->Type.IsScalar() ? Count->TryGetConstantInteger() : TOptional<MIR::TInteger>{};
		if (!CountConstant || *CountConstant < 0)
		{
			ErrorfAt(ForLine, ForColumn, TEXT("The number of iterations of a 'for' loop must be a non-negative constant integer, e.g. 'for (int i : 8)'."));
			return {};
		}
		Consume(')');
		EE_CHECK();

		// 2. The state of the loop: the variables the body may assign, which a scan of the body finds.

		const FLexerState BodyLexer = SaveLexer();
		FAssignedVariables Targets;
		ParseInScanMode(&Targets, [this, IndexName] { ScanForBody(IndexName); });
		EE_CHECK();
		RestoreLexer(BodyLexer);

		// The index is scoped to the loop. Each variable the loop carries has a value before it, of a type it can carry. The
		// errors of the state point at the loop, until the index is declared.
		const int32 LoopScope = EnterScope();
		const int32 NumVariables = LoopScope;
		const FState EntryState = CaptureState(NumVariables);
		TOptional<FErrorLocationScope> StateLocation(InPlace, *this, ForLine, ForColumn);
		TArray<int32, TInlineAllocator<16>> Slots;
		for (int32 Slot = 0; Slot < EntryState.Num(); ++Slot)
		{
			if (!Targets.Contains(Variables[Slot]))
			{
				continue;
			}
			if (CheckIsPoison(EntryState[Slot]))
			{
				return {};
			}
			if (!EntryState[Slot])
			{
				Errorf(TEXT("%s is assigned in the 'for' loop; assign it before the loop too."), *Variables[Slot]->GetDisplayName());
				return {};
			}
			if (!CheckSlotIsStorable(Slot, EntryState[Slot]))
			{
				return {};
			}
			Slots.Add(Slot);
		}

		// The state is carried as the tuple of the values of its slots, which unpacks over the entry state.
		auto PackSlots = [this, &Slots](const FState& State)
		{
			MIR::TTemporaryArray<FValueRef> Values(Slots.Num());
			for (int32 i = 0; i < Slots.Num(); ++i)
			{
				Values[i] = State[Slots[i]];
			}
			return Em.Tuple(Values);
		};
		auto UnpackSlots = [this, &Slots, &EntryState](FValueRef Tuple)
		{
			FState State = EntryState;
			for (int32 i = 0; i < Slots.Num(); ++i)
			{
				State[Slots[i]] = Em.Subscript(Tuple, i);
			}
			return State;
		};

		// 3. The iteration value, which carries the state from an iteration to the next.

		// It is of the type of the initial state, which reports a state too large to carry. A loop assigning nothing still
		// makes one, for its index.
		FValueRef InitialState;
		if (!Slots.IsEmpty())
		{
			FErrorContextScope ErrorContext(Em, []()
			{
				return FString(TEXT("The variables the 'for' loop assigns can't be carried from an iteration to the next: "));
			});
			InitialState = PackSlots(EntryState);
		}
		EE_CHECK();
		if (CheckIsPoison(InitialState))
		{
			return {};
		}

		const FValueRef IterationValue = Em.LoopIterationValue(InitialState ? InitialState->Type : MIR::FType::MakeIntScalar());
		EE_CHECK();
		if (CheckIsPoison(IterationValue))
		{
			return {};
		}
		const FValueRef Index = Em.LoopIterationIndex(IterationValue);
		EE_CHECK();
		StateLocation.Reset();

		// Errors about the index point at it. The body can't assign it: it counts the iterations.
		{
			const FErrorLocationScope Location(*this, IndexLine, IndexColumn);
			if (!CheckDeclaredNameIsFree(TEXT("Local"), IndexName, ESymbolKind::Variable))
			{
				return {};
			}
		}
		DeclareLoopIndex(IndexName, Index);

		// 4. The body, parsed once, from the state the iteration value carries.

		// It is parsed as the first statement of a loop body: on a path always taken. Its 'break's and 'continue's record
		// their exits in the context of the loop.
		const FState IterationState = UnpackSlots(IterationValue);
		RestoreState(IterationState, NumVariables);

		const FValueRef OuterPathCondition = PathCondition;
		const bool bOuterPathExited = bPathExited;
		PathCondition = {};
		bPathExited = false;
		LoopStack.Add({ .NumVariables = NumVariables });

		ParseEmbeddedStatement();
		EE_CHECK();

		const FLoopContext Loop = LoopStack.Pop();
		const bool bBodyExited = bPathExited;
		PathCondition = OuterPathCondition;
		bPathExited = bOuterPathExited;

		// 5. The exits of an iteration: its 'break's and 'continue's, and the end of the body.

		// When every path of the body breaks or continues, the last exit is taken whenever the others aren't.
		const FState FallthroughState = bBodyExited ? Loop.Exits.Last().State : CaptureState(NumVariables);
		const bool bFallthroughBreaks = bBodyExited && Loop.Exits.Last().bIsBreak;
		const int32 NumConditionalExits = Loop.Exits.Num() - (bBodyExited ? 1 : 0);

		// Each exit changes only the variables the loop carries, keeping the type they have before it. The errors of the
		// loop as a whole point at it.
		const FErrorLocationScope Location(*this, ForLine, ForColumn);
		MIR::TTemporaryArray<const FState*> ExitStates(Loop.Exits.Num() + 1);
		ExitStates[0] = &FallthroughState;
		for (int32 i = 0; i < Loop.Exits.Num(); ++i)
		{
			ExitStates[i + 1] = &Loop.Exits[i].State;
		}
		for (const FState* State : ExitStates)
		{
			for (int32 Slot = 0; Slot < State->Num(); ++Slot)
			{
				const FValueRef Value = (*State)[Slot];
				if (Value == IterationState[Slot])
				{
					continue;
				}

				// The scan finds every variable the body may assign, so this only guards against values escaping the loop.
				if (!Slots.Contains(Slot))
				{
					Errorf(TEXT("Unsupported assignment of %s in the 'for' loop."), *Variables[Slot]->GetDisplayName());
					return {};
				}
				if (CheckIsPoison(Value))
				{
					return {};
				}

				// The loop carries a value of the type the variable has before it. A local keeps its declared type, but an output
				// takes the type of the value assigned to it, which would be cast, e.g. a float3 to a float.
				const MIR::FType EntryType = EntryState[Slot]->Type;
				if (Value->Type != EntryType)
				{
					Errorf(TEXT("%s is of type '%s' before the 'for' loop, which assigns it a value of type '%s'; assign it a value of that type before the loop, or convert the values the loop assigns."),
						*Variables[Slot]->GetDisplayName(), *SpellCodeType(EntryType), *SpellCodeType(Value->Type));
					return {};
				}
			}
		}

		// A loop that assigns nothing, or never runs, leaves the state as it was.
		if (Slots.IsEmpty() || *CountConstant == 0)
		{
			RestoreState(EntryState, NumVariables);
			LeaveScope(LoopScope);
			return {};
		}

		// 6. The next iteration: its state, selected among the exits, and whether the exit taken is a 'break'.

		// The branches are chained from the last exit to the first, so the first exit reached wins.
		FValueRef Next = PackSlots(FallthroughState);
		FValueRef Breaks = Em.ConstantBool(bFallthroughBreaks);
		for (int32 i = NumConditionalExits - 1; i >= 0; --i)
		{
			const FLoopExit& Exit = Loop.Exits[i];
			Next = Em.Branch(Exit.Condition, PackSlots(Exit.State), Next);
			Breaks = Exit.bIsBreak ? Em.Or(Exit.Condition, Breaks) : Em.And(Em.Not(Exit.Condition), Breaks);
		}
		EE_CHECK();

		// A 'break' stops the loop through its condition.
		const bool bHasBreak = Loop.Exits.ContainsByPredicate([](const FLoopExit& Exit) { return Exit.bIsBreak; });
		const FValueRef Result = Em.Loop(IterationValue, InitialState, Count, Next, bHasBreak ? Em.Not(Breaks) : FValueRef{});
		EE_CHECK();
		if (CheckIsPoison(Result))
		{
			return {};
		}

		// 7. The state after the loop, which its result carries.

		RestoreState(UnpackSlots(Result), NumVariables);
		LeaveScope(LoopScope);
		return {};
	}

	// Parses the body of a 'for' loop whose index is IndexName in scan mode, the embedded statement at the lookahead token.
	int32 ScanForBody(FStringView IndexName)
	{
		const int32 LoopScope = EnterScope();
		DeclareLoopIndex(IndexName, {});
		LoopStack.Add({ .NumVariables = LoopScope });
		ParseEmbeddedStatement();
		EE_CHECK();
		LoopStack.Pop();
		LeaveScope(LoopScope);
		return {};
	}

	// Parses a 'break' or 'continue' statement, which records the state of the innermost loop at this point and the
	// condition of the path to it. The code that follows it on the same path is unreachable: it is parsed but has no effect.
	int32 ParseBreakOrContinue()
	{
		const bool bIsBreak = Peek(TK_break);
		if (LoopStack.IsEmpty())
		{
			Errorf(TEXT("'%s' outside of a 'for' loop."), bIsBreak ? TEXT("break") : TEXT("continue"));
			return {};
		}
		Scan();
		EE_CHECK();

		if (!IsScanning() && !bPathExited)
		{
			FLoopContext& Loop = LoopStack.Last();
			Loop.Exits.Add({ .Condition = PathCondition, .State = CaptureState(Loop.NumVariables), .bIsBreak = bIsBreak });
			bPathExited = true;
		}
		ExpectEndOfStmt();
		return {};
	}

	// Parses a single statement: control flow, block, struct declaration, variable declaration, assignment, or expression.
	FValueRef ParseStatement()
	{
		const TGuardValue<int32> Nesting(NestingDepth, NestingDepth + 1);
		if (!CheckNestingDepth())
		{
			return {};
		}

		switch (LookaheadId)
		{
			case '{':
			{
				ParseScopedBlock();
				return {};
			}

			case TK_if:
			{
				ParseIf();
				return {};
			}

			case TK_static:
			{
				Scan();
				EE_CHECK();
				if (!Peek(TK_if))
				{
					Errorf(TEXT("Expected 'if' after 'static'."));
					return {};
				}
				ParseStaticIf();
				return {};
			}

			case TK_return:
			{
				ParseReturn();
				return {};
			}

			case TK_for:
			{
				ParseFor();
				return {};
			}

			case TK_break:
			case TK_continue:
			{
				ParseBreakOrContinue();
				return {};
			}

			case TK_else:
			{
				Errorf(TEXT("'else' without a matching 'if'."));
				return {};
			}

			case TK_struct:
			{
				if (ScopeDepth > 0)
				{
					Errorf(TEXT("Structs can only be declared at the top level, outside of blocks."));
					return {};
				}
				ParseStructDecl();
				return {};
			}

			case TK_enum:
			{
				if (ScopeDepth > 0)
				{
					Errorf(TEXT("Enums can only be declared at the top level, outside of blocks."));
					return {};
				}
				ParseEnumDecl();
				return {};
			}

			// Local declaration? float3 v = float3(0,1,2);
			case TK_const:
			{
				Scan();
				EE_CHECK();
				if (!Peek(TK_auto) && !Peek(TK_bool) && !Peek(TK_int) && !Peek(TK_float) && !Peek(TK_double) && !Peek(TK_Identifier))
				{
					Errorf(TEXT("Expected the type of a constant after 'const', got '%.*s'."), LookaheadStr.Len(), LookaheadStr.GetData());
					return {};
				}
				const FUMSLType Type = ParseType();
				EE_CHECK();
				Expect(TK_Identifier);
				EE_CHECK();
				ParseLocalDeclStmt(Type, /*bConstant*/ true);
				return {};
			}

			// A declaration of a local or a function, e.g. float3 V = 1.0 or FMaterialAttributes M, or an expression starting
			// with a type, e.g. float3(V).x, or with a name.
			case TK_auto:
			case TK_bool:
			case TK_int:
			case TK_float:
			case TK_double:
			case TK_Identifier:
			{
				if (IsDeclarationAhead())
				{
					const FUMSLType DeclaredType = ParseType();
					EE_CHECK();
					ParseLocalDeclStmt(DeclaredType);
					return {};
				}
				[[fallthrough]];
			}

			default:
			{
				// Parse an expression statement.
				const FExpr Expr = ParseExpression();
				EE_CHECK();

				FValueRef Value = Expr.GetValue();

				ExpectEndOfStmt();
				return Value;
			}
		}
	}

	// Parses a local variable declaration statement of the given type, any for 'auto', which may optionally include an
	// initializer expression. A local of an enum without initializer is its first value. A constant has a constant
	// initializer. The declaration of a function starts like one (see ParseFunctionDecl).
	int32 ParseLocalDeclStmt(FUMSLType Type, bool bConstant = false)
	{
		const FStringView Name{ LookaheadStr };
		const int32 NameLine = LookaheadLine;
		const int32 NameColumn = LookaheadColumn;
		Scan();
		EE_CHECK();

		if (Peek('('))
		{
			if (bConstant)
			{
				Errorf(TEXT("Functions can't be 'const'."));
				return {};
			}
			return ParseFunctionDecl(Type, Name);
		}
		if (!CheckStringIsConstant(Type, bConstant, NameLine, NameColumn))
		{
			return {};
		}

		// In scan mode, the variable is of no value, and its initializer is only parsed.
		if (IsScanning())
		{
			if (Accept('='))
			{
				EE_CHECK();
				ParseExpression(GetTypeHint(Type));
				EE_CHECK();
			}
			if (bConstant)
			{
				DeclareConstant(Name, Type, {});
			}
			else
			{
				DeclareLocal(Name, Type, {});
			}
			ExpectEndOfStmt();
			return {};
		}

		if (!CheckDeclaredNameIsFree(bConstant ? TEXT("Constant") : TEXT("Local"), Name, ESymbolKind::Variable))
		{
			return {};
		}

		FValueRef Initializer;
		if (Accept('='))
		{
			EE_CHECK();

			// The declared type is the hint, e.g. FLayer L = { .Roughness = 0.5 };
			const FExpr InitializerExpr = ParseExpression(GetTypeHint(Type));
			EE_CHECK();

			// An 'auto' local is of the enum of its initializer; a typed one converts it to its type, e.g. a texture of a
			// collection to a TextureCube. The errors of the conversion point at the name.
			if (Type.IsAny())
			{
				Type.Enum = InitializerExpr.GetEnum();
			}
			const FErrorLocationScope Location(*this, NameLine, NameColumn);
			Initializer = Convert(InitializerExpr, Type);
			EE_CHECK();
			if (!Initializer || CheckIsPoison(Initializer))
			{
				return {};
			}
		}
		else if (bConstant)
		{
			Errorf(TEXT("Constant '%.*s' must be initialized."), Name.Len(), Name.GetData());
			return {};
		}
		else if (IsObjectType(Type.MIRType))
		{
			// Object types (e.g. textures) have no meaningful default value, so an initializer is mandatory.
			Errorf(TEXT("Object variable '%.*s' requires an initializer."), Name.Len(), Name.GetData());
			return {};
		}
		else if (Type.Enum)
		{
			Initializer = Type.Enum->EmitValue(Em, Type.Enum->Values[0]);
		}
		else if (!Type.IsAny())
		{
			// For declarations without an initializer, use the default value for the type (e.g., zero for numeric types).
			Initializer = Em.ConstantDefault(Type.MIRType);
		}
		else
		{
			Errorf(TEXT("Cannot declare variable with 'auto' type without initializer."));
			return {};
		}

		FUMSLType LocalType{ Initializer->Type };
		LocalType.Enum = Type.Enum;
		if (!bConstant)
		{
			DeclareLocal(Name, LocalType, Initializer);
		}
		else if (!Em.IsConstant(Initializer))
		{
			Errorf(TEXT("The value of constant '%.*s' must be constant."), Name.Len(), Name.GetData());
			return {};
		}
		else
		{
			DeclareConstant(Name, LocalType, Initializer);
		}

		ExpectEndOfStmt();
		return {};
	}

	// Returns whether Name can be declared as a symbol of NewKind, spelled Kind in errors (e.g. "Local"), in Scope, the
	// current one by default. Reports an error otherwise: a local can't redeclare another one, nor anything shadow a
	// symbol visible there, of the code, the host or the language.
	bool CheckDeclaredNameIsFree(const TCHAR* Kind, FStringView Name, ESymbolKind NewKind, const FScope* Scope = nullptr)
	{
		const FSymbol* Existing = Lookup(Name, Scope);
		if (!Existing)
		{
			return true;
		}
		const bool bRedeclared = Existing->Kind == NewKind && LookupDeclared(Name, Scope ? Scope : CurrentScope) == Existing;
		if (bRedeclared)
		{
			Errorf(TEXT("%s '%.*s' already declared."), NewKind == ESymbolKind::Type ? TEXT("Type") : Kind, Name.Len(), Name.GetData());
		}
		else
		{
			Errorf(TEXT("%s '%.*s' shadows %s."), Kind, Name.Len(), Name.GetData(), *DescribeSymbol(*Existing));
		}
		return false;
	}

	// Parses a struct declaration, which makes the struct a type of the code from the token following it on:
	//   struct FFoo { float4 Bar = float4(1, 0, 0, 0); FMaterialAttributes Attributes; };
	// Attributes are of primitive or aggregate type and end with ';' or ','. Their defaults must be constant;
	// attributes without one default to zero, or to their own defaults for aggregates.
	int32 ParseStructDecl()
	{
		Scan();
		EE_CHECK();

		Expect(TK_Identifier);
		EE_CHECK();

		const FStringView Name{ LookaheadStr };
		if (!CheckDeclaredNameIsFree(TEXT("Struct"), Name, ESymbolKind::Type))
		{
			return {};
		}
		Scan();
		EE_CHECK();

		Consume('{');
		EE_CHECK();

		TArray<MIR::FAggregateAttribute, TInlineAllocator<16>> Attributes;
		TArray<FValueRef, TInlineAllocator<16>> Defaults;
		TArray<const FEnumDesc*> AttributeEnums;
		while (!Peek('}'))
		{
			// Opaque objects (e.g. Texture2D) have no value an aggregate could hold.
			const FStringView TypeName = LookaheadStr;
			const bool bIsTypeAhead = Peek(TK_bool) || Peek(TK_int) || Peek(TK_float) || Peek(TK_double) || Peek(TK_Identifier);
			const FUMSLType AttributeType = bIsTypeAhead ? ParseType() : FUMSLType{};
			EE_CHECK();
			const FEnumDesc* AttributeEnum = AttributeType.Enum;
			const MIR::FType Type = AttributeType.MIRType;
			if (!Type.IsPrimitive() && !Type.AsAggregate())
			{
				Errorf(TEXT("Expected an attribute of primitive, enum or struct type, got '%.*s'."), TypeName.Len(), TypeName.GetData());
				return {};
			}

			Expect(TK_Identifier);
			EE_CHECK();

			// The attributes of an aggregate are named by FNames, which don't tell cases apart: two attributes can't differ by
			// case only, though the code names them exactly (see FindAttributeIndex).
			const FName AttributeName{ LookaheadStr };
			const FString AttributeNameString{ LookaheadStr };
			const int32 AttributeLine = LookaheadLine;
			const int32 AttributeColumn = LookaheadColumn;
			if (AttributeName.IsNone())
			{
				// The FName of 'None' is the one of no name, which no lookup finds.
				Errorf(TEXT("An attribute can't be named '%.*s'."), LookaheadStr.Len(), LookaheadStr.GetData());
				return {};
			}
			if (Attributes.ContainsByPredicate([AttributeName](const MIR::FAggregateAttribute& Attribute) { return Attribute.Name == AttributeName; }))
			{
				Errorf(TEXT("Attribute '%.*s' already declared."), LookaheadStr.Len(), LookaheadStr.GetData());
				return {};
			}
			Scan();
			EE_CHECK();

			FValueRef Default;
			if (Accept('='))
			{
				EE_CHECK();

				const FExpr DefaultExpr = ParseExpression(AttributeType);
				EE_CHECK();
				const FErrorLocationScope Location(*this, AttributeLine, AttributeColumn);
				Default = Convert(DefaultExpr, AttributeType);
				EE_CHECK();
				if (!Default || CheckIsPoison(Default))
				{
					return {};
				}
				if (!Em.IsConstant(Default))
				{
					Errorf(TEXT("Default of attribute '%s' must be constant."), *AttributeNameString);
					return {};
				}
			}
			else if (AttributeEnum)
			{
				// An attribute of an enum without default is its first value.
				Default = AttributeEnum->EmitValue(Em, AttributeEnum->Values[0]);
			}

			if (!Accept(';') && !Accept(','))
			{
				Errorf(TEXT("Expected ';' after attribute '%s'."), *AttributeNameString);
				return {};
			}
			EE_CHECK();

			Attributes.Add({ .Name = AttributeName, .Type = Type });
			Defaults.Add(Default);
			AttributeEnums.Add(AttributeEnum);
		}

		if (Attributes.IsEmpty())
		{
			Errorf(TEXT("Struct '%.*s' must declare at least one attribute."), Name.Len(), Name.GetData());
			return {};
		}

		// The module may outlive the parser, so the aggregate and its defaults live in the module user data.
		MIR::FUserData& UserData = Em.ModuleUserData();
		TArrayView<MIR::FAggregateAttribute> DeclaredAttributes = UserData.NewArray<MIR::FAggregateAttribute>(Attributes.Num());
		for (int32 i = 0; i < Attributes.Num(); ++i)
		{
			DeclaredAttributes[i] = Attributes[i];
		}

		const FStructDefaults* DeclaredDefaults = nullptr;
		if (Defaults.ContainsByPredicate([](FValueRef Default) { return Default.IsValid(); }))
		{
			TArrayView<FValueRef> DefaultValues = UserData.NewArray<FValueRef>(Defaults.Num());
			for (int32 i = 0; i < Defaults.Num(); ++i)
			{
				DefaultValues[i] = Defaults[i];
			}
			DeclaredDefaults = UserData.New<FStructDefaults>(FStructDefaults{ DefaultValues });
		}
		const MIR::FAggregate* Aggregate = UserData.New<MIR::FAggregate>(MIR::FAggregate::Declare(FName(Name), DeclaredAttributes, DeclaredDefaults ? ConstructStructAttribute : nullptr, DeclaredDefaults));

		DeclareType<FStructTypeSymbol>(Name, Aggregate, MoveTemp(AttributeEnums));
		Consume('}');
		EE_CHECK();

		ExpectEndOfStmt();
		return {};
	}

	// Parses an enum declaration, which makes the enum a type of the code from the token following it on:
	//   enum EBlend { Opaque, Additive = 3, Modulate };
	//   enum EMode : int { Off, On };
	// A declared enum is of int type, like in C++ and HLSL: named float numbers are const floats. Its values are constants;
	// those without one are the previous plus one, from zero.
	int32 ParseEnumDecl()
	{
		Scan();
		EE_CHECK();

		Expect(TK_Identifier);
		EE_CHECK();

		const FStringView Name{ LookaheadStr };
		if (!CheckDeclaredNameIsFree(TEXT("Enum"), Name, ESymbolKind::Type))
		{
			return {};
		}
		Scan();
		EE_CHECK();

		FEnumDesc* const Enum = Owned.New<FEnumDesc>();
		Enum->Name = FString(Name);
		if (Accept(':'))
		{
			EE_CHECK();
			if (!Peek(TK_int) || LookaheadArity > 1)
			{
				Errorf(TEXT("Enums are of type int, e.g. 'enum %.*s : int { ... };'; name a float with a const, e.g. 'const float Scale = 0.5;'."), Name.Len(), Name.GetData());
				return {};
			}
			Scan();
			EE_CHECK();
		}

		Consume('{');
		EE_CHECK();

		double NextValue = 0.0;
		while (!Peek('}'))
		{
			Expect(TK_Identifier);
			EE_CHECK();

			const FStringView ValueName{ LookaheadStr };
			if (Enum->FindValue(ValueName))
			{
				Errorf(TEXT("Value '%.*s' already declared."), ValueName.Len(), ValueName.GetData());
				return {};
			}
			Scan();
			EE_CHECK();

			if (Accept('='))
			{
				EE_CHECK();
				const FExpr ValueExpr = ParseExpression();
				EE_CHECK();
				if (!CheckEnum(nullptr, ValueExpr.GetEnum()))
				{
					return {};
				}
				const FValueRef Value = Em.Cast(ValueExpr.GetValue(), Enum->GetType());
				EE_CHECK();
				if (CheckIsPoison(Value))
				{
					return {};
				}
				const TOptional<double> Constant = TryGetConstantScalar(Value);
				if (!Constant)
				{
					Errorf(TEXT("Value '%.*s' must be constant."), ValueName.Len(), ValueName.GetData());
					return {};
				}
				NextValue = *Constant;
			}
			Enum->Values.Add({ FString(ValueName), NextValue });
			NextValue += 1.0;

			if (!Accept(','))
			{
				break;
			}
			EE_CHECK();
		}

		if (Enum->Values.IsEmpty())
		{
			Errorf(TEXT("Enum '%.*s' must declare at least one value."), Name.Len(), Name.GetData());
			return {};
		}

		DeclareType<FEnumTypeSymbol>(Name, *Enum);
		Consume('}');
		EE_CHECK();

		ExpectEndOfStmt();
		return {};
	}

	// Parses an expression: primary, binary operators, then optional assignment.
	// Assignment is right-associative: a = b = 5 parses as a = (b = 5).
	// TypeHint is the type the context expects of the value, if it knows one, e.g. the type of the local the expression
	// initializes or of the parameter it is the argument of: a braced initializer constructs it, e.g. { .Roughness = 0.5 }.
	FExpr ParseExpression(const TOptional<FUMSLType>& TypeHint = {})
	{
		const TGuardValue<int32> Nesting(NestingDepth, NestingDepth + 1);
		if (!CheckNestingDepth())
		{
			return {};
		}

		FExpr Lhs = ParsePrimaryExpression(TypeHint);
		EE_CHECK();

		Lhs = ParseBinaryExpression(Lhs, 0);
		EE_CHECK();

		// Ternary conditional (cond ? true_expr : false_expr). Right-associative. Both values are of the same enum, if any.
		if (Accept('?'))
		{
			if (!RequireValue(Lhs))
			{
				return {};
			}
			if (Lhs.GetEnum())
			{
				ReportEnumOperandError(*Lhs.GetEnum());
				return {};
			}

			// Like the arms of an if statement, each arm is parsed from the state before it, and the variables they assign
			// differently are selected, e.g. by C > 0 ? I++ : 0.
			const int32 QuestionLine = LookaheadLine;
			const int32 QuestionColumn = LookaheadColumn;
			const int32 NumVariables = Variables.Num();
			const FState BeforeState = CaptureState(NumVariables);
			const FExpr TrueExpr = ParseExpression(TypeHint);
			EE_CHECK();
			const FState ThenState = CaptureState(NumVariables);
			RestoreState(BeforeState, NumVariables);

			Consume(':');
			EE_CHECK();

			const FExpr FalseExpr = ParseExpression(TypeHint);
			EE_CHECK();
			if (!CheckEnum(TrueExpr.GetEnum(), FalseExpr.GetEnum()))
			{
				return {};
			}
			if (IsScanning())
			{
				return {};
			}
			const FErrorLocationScope Location(*this, QuestionLine, QuestionColumn);
			const FValueRef Condition = ToCondition(Lhs.GetValue());
			EE_CHECK();
			MergeArms(Condition, ThenState, CaptureState(NumVariables), QuestionLine, QuestionColumn, TEXT("conditional expression"));
			EE_CHECK();
			return FExpr::OfValue(Em.Branch(Condition, TrueExpr.GetValue(), FalseExpr.GetValue()), TrueExpr.GetEnum());
		}

		// The errors of an assignment point at its operator.
		const int32 OperatorLine = LookaheadLine;
		const int32 OperatorColumn = LookaheadColumn;

		// Simple assignment (=). The value is of the enum of the target, if any, and its type is the hint.
		if (Accept('='))
		{
			EE_CHECK();

			const FExpr RhsExpr = ParseExpression(GetTypeHint(Lhs));
			EE_CHECK();
			if (Lhs.LValue.Variable && !CheckEnum(Lhs.GetEnum(), RhsExpr.GetEnum()))
			{
				return {};
			}
			const FErrorLocationScope Location(*this, OperatorLine, OperatorColumn);
			const FValueRef Value = PerformAssignment(Lhs, GetValueFor(RhsExpr, Lhs.GetType().MIRType));
			EE_CHECK();
			return FExpr::OfValue(Value, Lhs.GetEnum());
		}

		// Compound assignment (+=, -=, *=, etc.), which reads the target.
		if (const int32 BaseOp = CompoundOpToBaseOp(LookaheadId); BaseOp != -1) //-V547
		{
			Scan();
			EE_CHECK();

			const FExpr RhsExpr = ParseExpression();
			EE_CHECK();
			if (!RequireValue(Lhs))
			{
				return {};
			}
			if (Lhs.GetEnum() || RhsExpr.GetEnum())
			{
				ReportEnumOperandError(Lhs.GetEnum() ? *Lhs.GetEnum() : *RhsExpr.GetEnum());
				return {};
			}
			const FErrorLocationScope Location(*this, OperatorLine, OperatorColumn);
			const FValueRef NewValue = IsScanning() ? FValueRef{} : Em.Operator(TokenIdToBinaryOperator(BaseOp), Lhs.GetValue(), RhsExpr.GetValue());
			EE_CHECK();

			const FValueRef Value = PerformAssignment(Lhs, NewValue);
			EE_CHECK();
			return FExpr::OfValue(Value);
		}

		// The expression is read: it has a value, and is no longer assignable.
		if (!RequireValue(Lhs))
		{
			return {};
		}
		Lhs.LValue = {};
		return Lhs;
	}

	// Checks that Expr, an operand, has a value: it names no type nor namespace, and isn't a variable read before it is
	// assigned, e.g. an output or a material attribute without default. Reports an error otherwise. In scan mode, the
	// value of any other expression is unknown.
	bool RequireValue(const FExpr& Expr)
	{
		if (const FNamespaceSymbol* Namespace = Expr.GetSymbol<FNamespaceSymbol>())
		{
			const FString Name = GetQualifiedName(*Namespace);
			Errorf(TEXT("'%s' is a namespace, name one of its members, e.g. '%s::GameTime'."), *Name, *Name);
			return false;
		}
		if (const FTypeSymbol* Type = Expr.GetSymbol<FTypeSymbol>())
		{
			const FString Name = GetQualifiedName(*Type);
			if (const FEnumDesc* Enum = Type->Type.Enum)
			{
				Errorf(TEXT("'%s' is an enum, name one of its values, e.g. '%s', or convert a value to it, e.g. '%s(1)'."), *Name, *Enum->SpellValue(Enum->Values[0]), *Name);
			}
			else if (Type->Type.MIRType.AsAggregate())
			{
				Errorf(TEXT("'%s' is a type, construct a value of it, e.g. '%s{}'."), *Name, *Name);
			}
			else
			{
				Errorf(TEXT("'%s' is a type, not a value; declare a variable of it, or convert a texture of a collection to it, e.g. TextureCube(Decals[i])."), *Name);
			}
			return false;
		}
		if (IsScanning() || Expr.GetValue())
		{
			return true;
		}
		if (Expr.LValue.Variable)
		{
			const FString Spelling = Expr.Source.IsEmpty() ? Expr.LValue.Variable->GetDisplayName() : FString::Printf(TEXT("'%.*s'"), Expr.Source.Len(), Expr.Source.GetData());
			Errorf(TEXT("%s is read before it is assigned a value, e.g. an output or a material attribute without default."), *Spelling);
			return false;
		}
		Errorf(TEXT("The expression has no value."));
		return false;
	}

	// The type of the value of Expr, as a hint for a value assigned to it (see ParseExpression); none if it has no value
	// yet, e.g. an output never assigned.
	static TOptional<FUMSLType> GetTypeHint(const FExpr& Expr)
	{
		return GetTypeHint(Expr.GetType());
	}

	// The type a value of Type is expected to be, as a hint (see ParseExpression); none for any type.
	static TOptional<FUMSLType> GetTypeHint(const FUMSLType& Type)
	{
		return Type.IsAny() ? TOptional<FUMSLType>{} : TOptional<FUMSLType>{ Type };
	}

	// Assigns a value to the target described by the left-hand side expression, whose variable the scan collects, if it
	// does (see ParseInScanMode). In scan mode, that is all it does. Returns the value of the target after the assignment,
	// the value of an assignment expression, of the type of the target as in HLSL, e.g. 1 for 'I = 1.5' with an int I.
	FValueRef PerformAssignment(const FExpr& Lhs, FValueRef Rhs)
	{
		FVariableSymbol* const Variable = Lhs.LValue.Variable;
		if (Variable && AssignedVariables)
		{
			AssignedVariables->AddUnique(Variable);
		}
		if (IsScanning())
		{
			return {};
		}
		if (!Variable)
		{
			Errorf(TEXT("Left hand side is not assignable."));
			return {};
		}
		if (Variable->bConstant || Variable->bLoopIndex)
		{
			Errorf(TEXT("'%.*s' is %s, it can't be assigned."), Variable->Name.Len(), Variable->Name.GetData(), *DescribeSymbol(*Variable));
			return {};
		}
		FValueRef* const LhsValue = &Variable->Value;
		if (CheckIsPoison(*LhsValue) || CheckIsPoison(Rhs))
		{
			return {};
		}

		// The type of the place assigned: the one of the attribute, or of the variable, which it keeps, as in HLSL, so its
		// values can flow through branches and loops; any for an output, which takes the type of its value.
		MIR::FType PlaceType = Variable->Type.MIRType;
		if (!Lhs.LValue.AttributePath.IsEmpty())
		{
			PlaceType = (*LhsValue)->Type;
			for (int32 AttribIndex : Lhs.LValue.AttributePath)
			{
				PlaceType = PlaceType.AsAggregate()->Attributes[AttribIndex].Type;
			}
		}

		if (Lhs.LValue.Mask.NumComponents > 0)
		{
			// The components of a vector, e.g. M.BaseColor.xz = float2(1, 2): the value assigned is the vector, the attribute
			// or the variable itself, with these components replaced.
			FValueRef Target = *LhsValue;
			for (int32 AttribIndex : Lhs.LValue.AttributePath)
			{
				Target = Em.Subscript(Target, AttribIndex);
			}
			Rhs = AssignComponents(Target, Lhs.LValue.Mask, Rhs);
		}
		else if (!PlaceType.IsVoid())
		{
			// The value converts to the type of the place. An object, e.g. a texture, is opaque: the place takes one of its type.
			Rhs = IsObjectType(PlaceType) ? ConvertObject(Rhs, PlaceType) : ConvertImplicitly(Rhs, PlaceType);
		}
		EE_CHECK();
		if (!Rhs || CheckIsPoison(Rhs))
		{
			return {};
		}

		// Write the value into the attribute, e.g. M.BaseColor = ..., or the variable.
		if (!Lhs.LValue.AttributePath.IsEmpty())
		{
			AssignAggregateAttribute(*LhsValue, Lhs.LValue.AttributePath, Rhs);
		}
		else
		{
			*LhsValue = Rhs;
		}
		EE_CHECK();

		FValueRef Value = *LhsValue;
		for (int32 AttribIndex : Lhs.LValue.AttributePath)
		{
			Value = Em.Subscript(Value, AttribIndex);
		}
		return Lhs.LValue.Mask.NumComponents > 0 ? Em.Swizzle(Value, Lhs.LValue.Mask) : Value;
	}

	// Increments or decrements the target of the expression by one. Returns the new value.
	FValueRef PerformIncrement(const FExpr& Target, bool bIncrement)
	{
		if (!RequireValue(Target))
		{
			return {};
		}
		if (IsScanning())
		{
			PerformAssignment(Target, {});
			return {};
		}
		const FValueRef OldValue = Target.GetValue();
		const FValueRef NewValue = Em.Operator(bIncrement ? MIR::BO_Add : MIR::BO_Subtract, OldValue, Em.ConstantInt(1));
		EE_CHECK();

		return PerformAssignment(Target, NewValue);
	}

	// Returns Target, a vector, with its components Mask replaced by Rhs, which converts to them like a value assigned to a
	// vector of as many components does, e.g. a scalar to each of them. Each component is assigned once. Null after
	// reporting an error.
	FValueRef AssignComponents(FValueRef Target, const MIR::FSwizzleMask& Mask, FValueRef Rhs)
	{
		if (CheckIsPoison(Target) || CheckIsPoison(Rhs))
		{
			return {};
		}

		const MIR::FPrimitive TargetType = Target->Type.GetPrimitive();
		uint32 AssignedComponents = 0;
		for (int32 i = 0; i < Mask.NumComponents; ++i)
		{
			const int32 Component = static_cast<int32>(Mask.Components[i]);
			if (AssignedComponents & (1u << Component))
			{
				Errorf(TEXT("A swizzle assigns a component once, but this one assigns '%c' more than once."), TEXT("xyzw")[Component]);
				return {};
			}
			AssignedComponents |= 1u << Component;
		}

		Rhs = ConvertImplicitly(Rhs, MIR::FType::MakeVector(TargetType.ScalarKind, Mask.NumComponents));
		EE_CHECK();
		if (CheckIsPoison(Rhs))
		{
			return {};
		}

		// The components assigned are those of Rhs, the others stay those of Target.
		const int32 NumTargetComponents = TargetType.NumComponents();
		FValueRef Components[4]{};
		for (int32 i = 0; i < Mask.NumComponents; ++i)
		{
			Components[static_cast<int32>(Mask.Components[i])] = Em.Subscript(Rhs, i);
		}
		for (int32 i = 0; i < NumTargetComponents; ++i)
		{
			if (!Components[i])
			{
				Components[i] = Em.Subscript(Target, i);
			}
		}

		switch (NumTargetComponents)
		{
			case 1:  return Components[0];
			case 2:  return Em.Vector2(Components[0], Components[1]);
			case 3:  return Em.Vector3(Components[0], Components[1], Components[2]);
			default: return Em.Vector4(Components[0], Components[1], Components[2], Components[3]);
		}
	}

	// Replaces the aggregate attribute at Path in-place, rebuilding the aggregates enclosing it.
	void AssignAggregateAttribute(FValueRef& Target, TConstArrayView<int32> Path, FValueRef Rhs)
	{
		if (CheckIsPoison(Target))
		{
			return;
		}

		const int32 AttribIndex = Path[0];
		if (Path.Num() > 1)
		{
			FValueRef Attribute = Em.Subscript(Target, AttribIndex);
			AssignAggregateAttribute(Attribute, Path.RightChop(1), Rhs);
			Rhs = Attribute;
		}

		const MIR::FAggregate* AggDef = Target->Type.AsAggregate();
		FName AttribName = AggDef->Attributes[AttribIndex].Name;
		MIR::FAttributeAssignment Assignment{ AttribName, Rhs };
		Target = Em.Aggregate(AggDef, Target, TConstArrayView<MIR::FAttributeAssignment>{ &Assignment, 1 });
	}

	// Parses binary expressions using precedence climbing. Returns the constructed left-hand side expression.
	FExpr ParseBinaryExpression(FExpr Lhs, int32 MinPrecedence)
	{
		for (;;)
		{
			int32 Operator = LookaheadId;
			int32 Precedence = GetBinaryPrecedence(Operator);
			if (Precedence < MinPrecedence)
			{
				return Lhs;
			}

			if (!RequireValue(Lhs))
			{
				return {};
			}

			const int32 OperatorLine = LookaheadLine;
			const int32 OperatorColumn = LookaheadColumn;
			Scan();
			EE_CHECK();

			FExpr Rhs = ParsePrimaryExpression();
			EE_CHECK();

			// If next operator has higher precedence, recurse to bind it tighter.
			int32 NextPrecedence = GetBinaryPrecedence(LookaheadId);
			if (NextPrecedence > Precedence)
			{
				Rhs = ParseBinaryExpression(Rhs, Precedence + 1);
				EE_CHECK();
			}

			if (!RequireValue(Rhs))
			{
				return {};
			}

			// The values of an enum only compare with each other.
			if (Lhs.GetEnum() || Rhs.GetEnum())
			{
				if (Operator != CharToken("==") && Operator != CharToken("!="))
				{
					ReportEnumOperandError(Lhs.GetEnum() ? *Lhs.GetEnum() : *Rhs.GetEnum());
					return {};
				}
				if (!CheckEnum(Lhs.GetEnum(), Rhs.GetEnum()))
				{
					return {};
				}
			}

			// The errors of the operator point at it.
			const FErrorLocationScope Location(*this, OperatorLine, OperatorColumn);
			Lhs = IsScanning() ? FExpr{} : FExpr::OfValue(Em.Operator(TokenIdToBinaryOperator(Operator), Lhs.GetValue(), Rhs.GetValue()));
			EE_CHECK();
		}
	}

	// Parses what follows the name of the inputs or the outputs, scanned at Line and Column: an index, e.g. in[0] or
	// out[1], or nothing for the output of an expression with one. The index is a literal, as the output assigned is
	// known in scan mode too.
	FExpr ParsePins(const FPinsSymbol& Pins, int32 Line, int32 Column)
	{
		// The pins addressed are checked like the rest of the semantics: not in scan mode, e.g. in the arm a static if
		// discards.
		const TCHAR* const Name = Pins.bOutputs ? TEXT("out") : TEXT("in");
		if (Pins.bOutputs && !Peek('['))
		{
			if (OutputVariables.Num() != 1)
			{
				if (!IsScanning())
				{
					ErrorfAt(Line, Column, TEXT("'out' alone is only available with a single output, use out[N] to address one of the %d outputs."), OutputVariables.Num());
				}
				return {};
			}
			return ReadVariable(*OutputVariables[0], Line, Column);
		}

		Consume('[');
		EE_CHECK();
		if (!Peek(TK_IntLiteral))
		{
			Errorf(TEXT("Expected an integer literal index in '%s[...]'."), Name);
			return {};
		}
		const int64 Index = LookaheadInt;
		Scan();
		EE_CHECK();
		Consume(']');
		EE_CHECK();

		if (Pins.bOutputs)
		{
			if (Index < 0 || Index >= OutputVariables.Num())
			{
				if (!IsScanning())
				{
					ErrorfAt(Line, Column, TEXT("Output index %lld out of range (have %d outputs)."), Index, OutputVariables.Num());
				}
				return {};
			}
			return ReadVariable(*OutputVariables[static_cast<int32>(Index)], Line, Column);
		}

		if (IsScanning())
		{
			return {};
		}
		if (Index < 0 || Index >= InputValues.Num())
		{
			ErrorfAt(Line, Column, TEXT("Input index %lld out of range (have %d inputs)."), Index, InputValues.Num());
			return {};
		}
		TOptional<FValueRef>& Input = InputValues[static_cast<int32>(Index)];
		if (!Input)
		{
			Input = ReadInput(Em, static_cast<int32>(Index));
		}
		EE_CHECK();

		// See the values of the host in ParseSymbol.
		if (!*Input)
		{
			ErrorfAt(Line, Column, TEXT("Missing 'in[%lld]' input value."), Index);
			return {};
		}
		return FExpr::OfValue(*Input);
	}

	// Parses what follows the name of Symbol, which was scanned, at Line and Column: the call of a function, or the value of
	// a local, of an enum or of an identifier of the host; a type or a namespace names itself, for the suffix that follows
	// it. In scan mode, only a variable is known, as the place it is.
	FExpr ParseSymbol(const FSymbol& Symbol, int32 Line, int32 Column)
	{
		const FStringView Name = Symbol.Name;
		switch (Symbol.Kind)
		{
			case ESymbolKind::Function:
				return ParseCall(*Symbol.As<FFunctionSymbol>()->Function, Line, Column);

			case ESymbolKind::Type:
				return FExpr::OfSymbol(Symbol);

			case ESymbolKind::EnumValue:
			{
				if (IsScanning())
				{
					return {};
				}
				const FEnumValueSymbol& Value = *Symbol.As<FEnumValueSymbol>();
				return FExpr::OfValue(Value.Enum->EmitValue(Em, *Value.Value), Value.Enum);
			}

			case ESymbolKind::Namespace:
				return FExpr::OfSymbol(Symbol);

			case ESymbolKind::Pins:
				return ParsePins(*Symbol.As<FPinsSymbol>(), Line, Column);

			default:
				break;
		}

		if (Peek('('))
		{
			ErrorfAt(Line, Column, TEXT("'%.*s' is %s, not a function."), Name.Len(), Name.GetData(), *DescribeSymbol(Symbol));
			return {};
		}

		if (const FVariableSymbol* Variable = Symbol.As<FVariableSymbol>())
		{
			return ReadVariable(const_cast<FVariableSymbol&>(*Variable), Line, Column);
		}
		if (IsScanning())
		{
			return {};
		}

		// A value of the host, read once. An object is a value too, e.g. a material cache tag, whose methods the code calls,
		// e.g. Surface.Sample(UV). Its errors point at its name.
		const FHostSymbol& Host = *Symbol.As<FHostSymbol>();
		const FUMSLHostValue& Desc = Host.Desc;
		const FErrorLocationScope Location(*this, Line, Column);
		if (!Desc.Error.IsEmpty())
		{
			Errorf(TEXT("%s"), *Desc.Error);
			return {};
		}
		if (!Host.Value)
		{
			FValueRef Value = Desc.Read ? Desc.Read(Em) : FValueRef{};
			if (Value && !Desc.Type.IsAny())
			{
				Value = Em.Cast(Value, Desc.Type.MIRType);
			}
			Host.Value = Value;
		}
		EE_CHECK();

		// A value of the host that has none, e.g. an unconnected input, is an error in every profile.
		if (!*Host.Value)
		{
			Errorf(TEXT("Missing '%.*s' input value."), Name.Len(), Name.GetData());
			return {};
		}
		FExpr Expr = FExpr::OfValue(*Host.Value, Desc.Type.Enum);
		Expr.ChannelNames = Desc.Channels;
		return Expr;
	}

	// Parses the construction or conversion of a value of Type, whose name was parsed: an aggregate constructed with braces,
	// e.g. FLayer{ .Roughness = 0.5 }, the conversion of a scalar to an enum, e.g. EBlend(1), or of a texture of a collection
	// to another type of texture, e.g. TextureCube(Decals[i]).
	FExpr ParseTypeConstruction(const FTypeSymbol& Symbol)
	{
		const FUMSLType& Type = Symbol.Type;
		if (const MIR::FAggregate* Aggregate = Type.MIRType.AsAggregate())
		{
			return FExpr::OfValue(ParseAggregateConstructor(Aggregate));
		}
		if (Type.Enum)
		{
			return ParseEnumExpression(*Type.Enum);
		}
		if (!Peek('('))
		{
			Errorf(TEXT("Type '%s' cannot be constructed; it can only be used as a variable or input type, or to convert a texture of a collection, e.g. TextureCube(Decals[i])."), *GetQualifiedName(Symbol));
			return {};
		}
		Consume('(');
		EE_CHECK();
		const FValueRef Object = ParseExpression().GetValue();
		EE_CHECK();
		Consume(')');
		EE_CHECK();
		return FExpr::OfValue(ConvertObject(Object, Type.MIRType));
	}

	// Reads Variable, assignable, named at Line and Column. A function only reads and assigns its own locals. In scan mode,
	// the value is unknown.
	FExpr ReadVariable(FVariableSymbol& Variable, int32 Line, int32 Column)
	{
		if (IsScanning())
		{
			FExpr Expr;
			Expr.LValue.Variable = &Variable;
			return Expr;
		}
		if (CurrentFunction && !Variable.bFunctionsMayAccess)
		{
			ErrorfAt(Line, Column, TEXT("Functions can't read or assign %s; return a value instead."), *Variable.GetDisplayName());
			return {};
		}
		FExpr Expr = FExpr::OfValue(Variable.Value, Variable.Type.Enum);
		Expr.LValue.Variable = &Variable;
		return Expr;
	}

	// Parses an aggregate constructor of Aggregate with {} syntax, which names the attributes it initializes, e.g.
	// { .BaseColor = float3(1, 0, 0), .Roughness = 0.5 }; the others keep their defaults. In scan mode, the aggregate is
	// unknown, null: the initializers are only parsed.
	FValueRef ParseAggregateConstructor(const MIR::FAggregate* Aggregate)
	{
		if (IsScanning())
		{
			Aggregate = nullptr;
		}
		const int32 NumAttributes = Aggregate ? Aggregate->Attributes.Num() : 0;
		MIR::TTemporaryArray<MIR::FAttributeAssignment> Assignments{ NumAttributes };
		int32 NumAssignments = 0;

		const int32 BraceLine = LookaheadLine;
		const int32 BraceColumn = LookaheadColumn;
		Consume('{');
		EE_CHECK();

		// Parse comma-separated list of attribute initializers (trailing comma allowed).
		if (!Peek('}'))
		{
			do
			{
				if (!Accept('.'))
				{
					Errorf(TEXT("An attribute is initialized by its name, e.g. { .Roughness = 0.5 }."));
					return {};
				}
				EE_CHECK();

				Expect(TK_Identifier);
				EE_CHECK();

				// The attribute is one of the aggregate, assigned once.
				const int32 AttributeIndex = Aggregate ? FindAttributeIndex(*Aggregate, LookaheadStr) : INDEX_NONE;
				if (Aggregate && AttributeIndex == INDEX_NONE)
				{
					Errorf(TEXT("'%.*s' is not an attribute of this aggregate type."), LookaheadStr.Len(), LookaheadStr.GetData());
					return {};
				}
				const FName AttributeName = Aggregate ? Aggregate->Attributes[AttributeIndex].Name : FName();
				for (int32 i = 0; i < NumAssignments; ++i)
				{
					if (Assignments[i].Name == AttributeName)
					{
						Errorf(TEXT("Attribute '%.*s' is assigned more than once."), LookaheadStr.Len(), LookaheadStr.GetData());
						return {};
					}
				}

				const int32 AttributeLine = LookaheadLine;
				const int32 AttributeColumn = LookaheadColumn;
				Scan();
				EE_CHECK();

				Consume('=');
				EE_CHECK();

				if (!Aggregate)
				{
					ParseExpression();
					EE_CHECK();
					continue;
				}

				// Parse the attribute value, of the type of the attribute, which it converts to. The errors of the conversion
				// point at the name of the attribute.
				FUMSLType AttributeType{ Aggregate->Attributes[AttributeIndex].Type };
				AttributeType.Enum = GetAttributeEnum(Aggregate, AttributeIndex);
				const FExpr ValueExpr = ParseExpression(AttributeType);
				EE_CHECK();

				const FErrorLocationScope Location(*this, AttributeLine, AttributeColumn);
				const FValueRef Value = Convert(ValueExpr, AttributeType);
				EE_CHECK();
				if (!Value || CheckIsPoison(Value))
				{
					return {};
				}
				Assignments[NumAssignments++] = { AttributeName, Value };

			} while (Accept(',') && !Peek('}'));
		}

		Consume('}');
		EE_CHECK();
		if (!Aggregate)
		{
			return {};
		}

		// Create the aggregate with the collected assignments. Its errors point at its opening brace.
		const FErrorLocationScope Location(*this, BraceLine, BraceColumn);
		return Em.Aggregate(Aggregate, nullptr, { Assignments.GetData(), NumAssignments });
	}

	// Parses a primary expression: literals, parenthesized expressions, identifiers, inputs, or type constructors.
	// Then applies any suffix operations like swizzling (e.g., value.xyz).
	FExpr ParsePrimaryExpression(const TOptional<FUMSLType>& TypeHint = {})
	{
		const TGuardValue<int32> Nesting(NestingDepth, NestingDepth + 1);
		if (!CheckNestingDepth())
		{
			return {};
		}

		const TCHAR* const Begin = LookaheadStr.GetData();
		FExpr Expr{};
		switch (LookaheadId)
		{
			case '(':
			{
				Scan();
				EE_CHECK();

				Expr = ParseExpression(TypeHint);
				EE_CHECK();

				Consume(')');
				break;
			}

			// A string, a constant of the string type, which the ordinary checks of types reject where it is no value.
			case TK_StringLiteral:
			{
				const TOptional<FString> String = DecodeStringLiteral(LookaheadStr);
				if (!String)
				{
					return {};
				}
				Scan();
				EE_CHECK();
				if (!IsScanning())
				{
					Expr.SetValue(Em.ConstantString(*String));
				}
				break;
			}

			// A braced initializer constructs the struct the context expects (see ParseExpression), unknown in scan mode.
			case '{':
			{
				const MIR::FAggregate* Aggregate = TypeHint ? TypeHint->MIRType.AsAggregate() : nullptr;
				if (!Aggregate && !IsScanning())
				{
					Errorf(TEXT("Braces construct a value of the struct expected here, but no struct is expected; name its type, e.g. FLayer{ .Roughness = 0.5 }."));
					return {};
				}
				Expr.SetValue(ParseAggregateConstructor(Aggregate));
				break;
			}

			case '-':
			case '!':
			case '~':
			{
				MIR::EOperator Op = (LookaheadId == '-') ? MIR::UO_Negate
					: (LookaheadId == '!') ? MIR::UO_Not
					: MIR::UO_BitwiseNot;
				const int32 OperatorLine = LookaheadLine;
				const int32 OperatorColumn = LookaheadColumn;
				Scan();
				EE_CHECK();

				FExpr Operand = ParsePrimaryExpression();
				EE_CHECK();
				if (!RequireValue(Operand))
				{
					return {};
				}
				if (Operand.GetEnum())
				{
					ReportEnumOperandError(*Operand.GetEnum());
					return {};
				}

				// The errors of the operator point at it.
				const FErrorLocationScope Location(*this, OperatorLine, OperatorColumn);
				Expr = IsScanning() ? FExpr{} : FExpr::OfValue(Em.Operator(Op, Operand.GetValue()));
				if (Op == MIR::UO_Negate && Operand.FloatLiteral)
				{
					Expr.FloatLiteral = -*Operand.FloatLiteral;
				}
				break;
			}

			case CharToken("++"):
			case CharToken("--"):
			{
				const bool bIncrement = Peek(CharToken("++"));
				Scan();
				EE_CHECK();

				FExpr Target = ParsePrimaryExpression();
				EE_CHECK();
				if (!RequireValue(Target))
				{
					return {};
				}
				if (Target.GetEnum())
				{
					ReportEnumOperandError(*Target.GetEnum());
					return {};
				}

				Expr.SetValue(PerformIncrement(Target, bIncrement));
				break;
			}

			case TK_true:
			case TK_false:
			case TK_FloatLiteral:
			case TK_IntLiteral:
			{
				if (!IsScanning())
				{
					Expr.SetValue(Peek(TK_FloatLiteral) ? Em.ConstantFloat(static_cast<MIR::TFloat>(LookaheadFloat))
						: Peek(TK_IntLiteral) ? Em.ConstantInt(LookaheadInt)
						: Em.ConstantBool(Peek(TK_true)));
					const TCHAR Suffix = LookaheadStr[LookaheadStr.Len() - 1];
					if (Peek(TK_FloatLiteral) && Suffix != TEXT('f') && Suffix != TEXT('F'))
					{
						Expr.FloatLiteral = LookaheadFloat;
					}
				}
				Scan();
				break;
			}

			case TK_Identifier:
			{
				int32 NameLine = 0;
				int32 NameColumn = 0;
				const FSymbol* const Symbol = ParseQualifiedName(/*bReportErrors*/ true, NameLine, NameColumn);
				EE_CHECK();

				// A name unknown in scan mode (see ParseQualifiedName) is of an unknown value, which may be a function or
				// a type the code calls or constructs.
				if (!Symbol)
				{
					if (Peek('('))
					{
						ScanArguments();
					}
					else if (Peek('{'))
					{
						ParseAggregateConstructor(nullptr);
					}
					break;
				}
				Expr = ParseSymbol(*Symbol, NameLine, NameColumn);
				EE_CHECK();
				break;
			}

			case TK_bool:
			case TK_int:
			case TK_float:
			case TK_double:
			{
				const int32 TypeLine = LookaheadLine;
				const int32 TypeColumn = LookaheadColumn;
				const MIR::FType Type = ParseType().MIRType;
				EE_CHECK();

				Expr.SetValue(ParsePrimitiveConstructor(Type, TypeLine, TypeColumn));
				break;
			}

			default:
				SyntaxError();
		}

		EE_CHECK();

		Expr = ParsePrimaryExpressionSuffix(Expr, Begin);
		EE_CHECK();

		// A type names no value but in a construction or a conversion, e.g. FLayer{ .Roughness = 0.5 } or
		// TextureCube(Decals[i]).Sample(UV); a namespace names none.
		if (const FTypeSymbol* Type = Expr.GetSymbol<FTypeSymbol>(); Type && (Peek('(') || Peek('{')))
		{
			Expr = ParseTypeConstruction(*Type);
			EE_CHECK();
			Expr = ParsePrimaryExpressionSuffix(Expr, Begin);
			EE_CHECK();
		}
		if (Expr.IsSymbol())
		{
			RequireValue(Expr);
			return {};
		}

		// Postfix increment or decrement: evaluates to the value before it.
		if (Peek(CharToken("++")) || Peek(CharToken("--")))
		{
			if (!RequireValue(Expr))
			{
				return {};
			}
			if (Expr.GetEnum())
			{
				ReportEnumOperandError(*Expr.GetEnum());
				return {};
			}
			const bool bIncrement = Peek(CharToken("++"));
			Scan();
			EE_CHECK();

			// The target keeps its place, which the increment assigns through, e.g. only V.x in V.x++.
			const FValueRef OldValue = Expr.GetValue();
			PerformIncrement(Expr, bIncrement);
			EE_CHECK();
			return FExpr::OfValue(OldValue);
		}
		return Expr;
	}

	// Parses the call of Function, whose name, at CallLine and CallColumn, was scanned, and emits it; Object is the object
	// of a method or a property. Checks the number of the arguments, their enums and that the constant ones are, converts
	// each to the type of its parameter but for parameters of any type (see ConvertImplicitly), and replaces the omitted
	// ones by their defaults. A value is read without parentheses, or with empty ones. Returns the value of the call, of
	// the type the function returns, null if an error was reported. In scan mode, only the arguments are parsed.
	FExpr ParseCall(const FUMSLFunction& Function, int32 CallLine, int32 CallColumn, FValueRef Object = {})
	{
		if (IsScanning())
		{
			ScanArguments();
			return {};
		}
		const FUMSLFunctionSignature& Signature = *Function.Signature;
		const FStringView Name = Function.Name;
		struct FArgument
		{
			FExpr Expr;
			int32 Line = 0;
			int32 Column = 0;
		};
		TArray<FArgument, TInlineAllocator<6>> Arguments;
		if (Accept('('))
		{
			if (HasFailed())
			{
				return {};
			}
			if (!Peek(')'))
			{
				do
				{
					FArgument& Argument = Arguments.AddDefaulted_GetRef();
					Argument.Line = LookaheadLine;
					Argument.Column = LookaheadColumn;
					const int32 ParamIndex = GetFirstListedParam(Function) + Arguments.Num() - 1;
					Argument.Expr = ParseExpression(Signature.Params.IsValidIndex(ParamIndex) ? GetTypeHint(Signature.Params[ParamIndex].Type) : TOptional<FUMSLType>{});
					if (HasFailed())
					{
						return {};
					}
				} while (Accept(','));
			}
			Consume(')');
			if (HasFailed())
			{
				return {};
			}
		}
		else if (!IsReadWithoutParentheses(Function))
		{
			Errorf(TEXT("'%.*s' is a function, call it: %s."), Name.Len(), Name.GetData(), *SpellFunction(Function));
			return {};
		}

		const int32 FirstParam = GetFirstListedParam(Function);
		const int32 NumParams = Signature.Params.Num() - FirstParam;
		const int32 NumRequiredParams = GetNumRequiredParams(Function);
		if (Arguments.Num() < NumRequiredParams || Arguments.Num() > NumParams)
		{
			const FString Expected = NumRequiredParams == NumParams ? FString::FromInt(NumParams) : FString::Printf(TEXT("%d to %d"), NumRequiredParams, NumParams);
			Errorf(TEXT("'%.*s' takes %s argument(s), got %d: %s."), Name.Len(), Name.GetData(), *Expected, Arguments.Num(), *SpellFunction(Function));
			return {};
		}

		MIR::TTemporaryArray<FValueRef> Values(Signature.Params.Num());
		TArray<const FEnumDesc*, TInlineAllocator<6>> ArgumentEnums;
		ArgumentEnums.SetNumZeroed(Signature.Params.Num());
		if (FirstParam > 0)
		{
			Values[0] = Object;
		}
		for (int32 Index = 0; Index < NumParams; ++Index)
		{
			const FUMSLParam& Param = Signature.Params[FirstParam + Index];
			const FStringView ParamName = Param.Name;

			// Errors point at the argument, or past the call for a default.
			const int32 Line = Arguments.IsValidIndex(Index) ? Arguments[Index].Line : LookaheadLine;
			const int32 Column = Arguments.IsValidIndex(Index) ? Arguments[Index].Column : LookaheadColumn;
			FValueRef Value;
			if (Arguments.IsValidIndex(Index))
			{
				const FArgument& Argument = Arguments[Index];
				Value = Argument.Expr.GetValue();
				if (CheckIsPoison(Value))
				{
					return {};
				}

				// The argument is of the enum of the parameter, if any, or of any enum for a parameter keeping it.
				const FEnumDesc* ParamEnum = Param.bKeepsEnum ? Argument.Expr.GetEnum() : Param.Type.Enum;
				if (Argument.Expr.GetEnum() != ParamEnum)
				{
					const FString Problem = ParamEnum
						? FString::Printf(TEXT("is a value of the enum '%s', e.g. '%s'"), *ParamEnum->GetSpelling(), *ParamEnum->SpellValue(ParamEnum->Values[0]))
						: FString::Printf(TEXT("takes no value of an enum, got one of '%s'; convert it with %s(...)"), *Argument.Expr.GetEnum()->GetSpelling(), Argument.Expr.GetEnum()->GetTypeSpelling());
					ErrorfAt(Argument.Line, Argument.Column, TEXT("Argument '%.*s' of '%.*s' %s: %s."), ParamName.Len(), ParamName.GetData(), Name.Len(), Name.GetData(), *Problem, *SpellFunction(Function));
					return {};
				}
				ArgumentEnums[FirstParam + Index] = Argument.Expr.GetEnum();
			}
			else if (Param.IsOptional())
			{
				const FErrorLocationScope Location(*this, Line, Column);
				Value = Param.Default(Em, Values.Left(FirstParam + Index));
				if (HasFailed() || CheckIsPoison(Value))
				{
					return {};
				}
			}

			// The argument is converted to the type of the parameter, but for one of any type.
			if (Value && !Param.Type.IsAny())
			{
				const FErrorLocationScope Location(*this, Line, Column);
				FErrorContextScope ErrorContext(Em, [ParamName, &Function]()
				{
					return FString::Printf(TEXT("Argument '%.*s' of '%s': "), ParamName.Len(), ParamName.GetData(), *SpellFunction(Function));
				});
				const MIR::FType ParamType = Param.Type.MIRType;
				if (Arguments.IsValidIndex(Index))
				{
					Value = GetValueFor(Arguments[Index].Expr, ParamType);
				}
				Value = IsObjectType(ParamType) ? ConvertObject(Value, ParamType) : ConvertImplicitly(Value, ParamType);
				if (HasFailed() || CheckIsPoison(Value))
				{
					return {};
				}
			}

			// A constant argument, e.g. an index or a value of a builtin enum choosing the code to emit, is a constant or a
			// composite of constants, of any primitive or aggregate type. The function reads it from its value.
			if (Value && Param.bConstant && !Em.IsConstant(Value))
			{
				ErrorfAt(Line, Column, TEXT("Argument '%.*s' of '%.*s' must be constant: %s."), ParamName.Len(), ParamName.GetData(), Name.Len(), Name.GetData(), *SpellFunction(Function));
				return {};
			}
			Values[FirstParam + Index] = Value;
		}

		// The errors of the emission of the call point at its name. A function returning 'auto' returns a value of the enum
		// of its return expression, if any.
		const FErrorLocationScope Location(*this, CallLine, CallColumn);
		ExpandedReturnEnum = nullptr;
		const TGuardValue<TConstArrayView<const FEnumDesc*>> CallEnums(CallArgumentEnums, ArgumentEnums);
		const FValueRef Result = Function.Emit(Em, Values);
		return FExpr::OfValue(Result, Signature.ReturnType.IsAny() ? ExpandedReturnEnum : Signature.ReturnType.Enum);
	}

	// Parses the conversion of a scalar to Enum, whose name was scanned, e.g. EBlend(2). Its values are its members, e.g.
	// EBlend::Opaque (see ParseQualifiedName).
	FExpr ParseEnumExpression(const FEnumDesc& Enum)
	{
		if (Accept('('))
		{
			EE_CHECK();
			const FExpr Argument = ParseExpression();
			EE_CHECK();
			Consume(')');
			EE_CHECK();
			if (IsScanning())
			{
				return {};
			}
			if (CheckIsPoison(Argument.GetValue()))
			{
				return {};
			}
			if (Argument.GetEnum() && Argument.GetEnum() != &Enum)
			{
				Errorf(TEXT("A value of the enum '%s' doesn't convert to the enum '%s'; convert it with %s(...) first."), *Argument.GetEnum()->GetSpelling(), *Enum.GetSpelling(), Argument.GetEnum()->GetTypeSpelling());
				return {};
			}
			if (!Argument.GetValue()->Type.IsScalar())
			{
				Errorf(TEXT("Only a scalar converts to the enum '%s', got '%s'."), *Enum.GetSpelling(), *Argument.GetValue()->Type.GetSpelling());
				return {};
			}
			// A constant is one of the values of the enum, which the uses of the enum may rely on, e.g. a constant parameter
			// of a builtin indexing a table by it; a value only known at runtime can only be compared.
			const FValueRef Value = Em.Cast(Argument.GetValue(), Enum.GetType());
			EE_CHECK();
			if (const TOptional<double> Constant = TryGetConstantScalar(Value); Constant && !Enum.FindValueOf(*Constant))
			{
				Errorf(TEXT("%s is not a value of the enum '%s' (expected one of %s)."), *FString::SanitizeFloat(*Constant, 0), *Enum.GetSpelling(), *Enum.JoinValueNames());
				return {};
			}
			return FExpr::OfValue(Value, &Enum);
		}

		Errorf(TEXT("'%s' is an enum, name one of its values, e.g. '%s', or convert a value to it, e.g. '%s(1)'."), *Enum.GetSpelling(), *Enum.SpellValue(Enum.Values[0]), *Enum.GetSpelling());
		return {};
	}

	// Returns whether a value of the enum Actual (none if null) can be where one of the enum Expected (none if null) is
	// expected, i.e. whether they are the same. Reports an error otherwise.
	bool CheckEnum(const FEnumDesc* Expected, const FEnumDesc* Actual)
	{
		if (Expected == Actual)
		{
			return true;
		}
		if (!Expected)
		{
			Errorf(TEXT("Expected a value of no enum, got one of '%s'; convert it with %s(...)."), *Actual->GetSpelling(), Actual->GetTypeSpelling());
		}
		else if (!Actual)
		{
			Errorf(TEXT("Expected a value of the enum '%s', e.g. '%s', or a value converted to it, e.g. '%s(1)'."), *Expected->GetSpelling(), *Expected->SpellValue(Expected->Values[0]), *Expected->GetSpelling());
		}
		else
		{
			Errorf(TEXT("Expected a value of the enum '%s', got one of '%s'."), *Expected->GetSpelling(), *Actual->GetSpelling());
		}
		return false;
	}

	// The value of Expr converted to Type, e.g. the declared type of the local it initializes: of the enum of Type, if any,
	// and cast to it; an object is taken as is, but for a texture of a collection, which converts to the type of texture.
	// Any type takes any value. Null after reporting an error.
	FValueRef Convert(const FExpr& Expr, const FUMSLType& Type)
	{
		if (Type.IsAny())
		{
			return Expr.GetValue();
		}
		if (!CheckEnum(Type.Enum, Expr.GetEnum()))
		{
			return {};
		}
		if (IsObjectType(Type.MIRType))
		{
			return ConvertObject(Expr.GetValue(), Type.MIRType);
		}
		return ConvertImplicitly(GetValueFor(Expr, Type.MIRType), Type.MIRType);
	}

	// The value of Expr where a value of Type is expected: a float literal keeps its precision where a double is expected,
	// e.g. in double3(1234567.891, 0.0, 0.0) (see FExpr::FloatLiteral).
	FValueRef GetValueFor(const FExpr& Expr, MIR::FType Type)
	{
		const TOptional<MIR::FPrimitive> Primitive = Type.AsPrimitive();
		if (Expr.FloatLiteral && Primitive && Primitive->ScalarKind == MIR::EScalarKind::Double)
		{
			return Em.ConstantDouble(*Expr.FloatLiteral);
		}
		return Expr.GetValue();
	}

	// Converts Value to Type where the code spells no conversion, e.g. the value assigned to a local or an argument: like
	// in HLSL, a scalar converts to each component of a vector, and a vector to a smaller one or to a scalar, by its first
	// components. A vector doesn't grow, unlike with the cast MIR does, which pads with zeros: a constructor says what the
	// components added are, e.g. float3(UV, 0.0). Returns the error it reports otherwise.
	FValueRef ConvertImplicitly(FValueRef Value, MIR::FType Type)
	{
		if (Value.IsNullOrPoison())
		{
			return Value;
		}
		const TOptional<MIR::FPrimitive> From = Value->Type.AsPrimitive();
		const TOptional<MIR::FPrimitive> To = Type.AsPrimitive();
		if (From && To && !From->IsScalar() && From->NumComponents() < To->NumComponents())
		{
			return Em.Errorf(TEXT("A '%s' doesn't convert to a '%s', which has more components; construct one from it, e.g. %s(Value, 0.0)."),
				*SpellCodeType(Value->Type), *SpellCodeType(Type), *SpellCodeType(Type));
		}
		return Em.Cast(Value, Type);
	}

	// The string a string literal spells, Literal as the lexer scanned it, from its opening quote: \\, \", \n and \t are
	// escapes. Reports an error and returns none for a literal without its closing quote or with an unknown escape.
	TOptional<FString> DecodeStringLiteral(FStringView Literal)
	{
		FString String;
		for (int32 Index = 1; Index < Literal.Len(); ++Index)
		{
			// The lexer ends the literal at its first quote not escaped, its closing one.
			const TCHAR Char = Literal[Index];
			if (Char == TEXT('"'))
			{
				return String;
			}
			if (Char != TEXT('\\'))
			{
				String.AppendChar(Char);
				continue;
			}
			const TCHAR Escape = Index + 1 < Literal.Len() ? Literal[++Index] : TEXT('\0');
			switch (Escape)
			{
				case TEXT('\\'): String.AppendChar(TEXT('\\')); break;
				case TEXT('"'):  String.AppendChar(TEXT('"')); break;
				case TEXT('n'):  String.AppendChar(TEXT('\n')); break;
				case TEXT('t'):  String.AppendChar(TEXT('\t')); break;
				default:
					Errorf(TEXT("Unknown escape in the string literal: the escapes are \\\\, \\\", \\n and \\t."));
					return {};
			}
		}
		Errorf(TEXT("The string literal has no closing quote: a string ends on its line."));
		return {};
	}

	// Reports a value of Enum used other than in a comparison with another one, e.g. ESpace::Tangent + 1.
	void ReportEnumOperandError(const FEnumDesc& Enum)
	{
		Errorf(TEXT("The values of the enum '%s' only compare with each other, with == and !=; convert them with %s(...) to compute with them."), *Enum.GetSpelling(), Enum.GetTypeSpelling());
	}

	// Parses an expression whose value is of no enum, e.g. a condition, and returns its value. Reports an error otherwise.
	FValueRef ParseValueExpression()
	{
		const FExpr Expr = ParseExpression();
		EE_CHECK();
		if (Expr.GetEnum())
		{
			ReportEnumOperandError(*Expr.GetEnum());
			return {};
		}
		return Expr.GetValue();
	}

	// The enum of the attribute at AttributeIndex of Aggregate, null if none (see FStructTypeSymbol::AttributeEnums).
	const FEnumDesc* GetAttributeEnum(const MIR::FAggregate* Aggregate, int32 AttributeIndex) const
	{
		const FTypeSymbol* Type = FindTypeSymbol(MIR::FType::MakeAggregate(Aggregate));
		const FStructTypeSymbol* Struct = Type ? Type->AsType<FStructTypeSymbol>() : nullptr;
		return Struct ? Struct->GetAttributeEnum(AttributeIndex) : nullptr;
	}

	// The type of the code or of the language values of MIR type Type are of, null if none, e.g. for a primitive.
	const FTypeSymbol* FindTypeSymbol(MIR::FType Type) const
	{
		if (Type.IsPrimitive())
		{
			return nullptr;
		}
		for (const FScope* Scope : { ModuleScope, HostScope })
		{
			for (const TPair<FStringView, FSymbol*>& Pair : Scope->Symbols)
			{
				const FTypeSymbol* Symbol = Pair.Value->As<FTypeSymbol>();
				if (Symbol && Symbol->Matches(Type))
				{
					return Symbol;
				}
			}
		}
		return FUMSLBuiltins::Get().FindType(Type);
	}

	// Converts the object Value to Type, e.g. the type of the local it is assigned to: an object of the type is taken as
	// is, and a texture of a collection converts to another type of texture of collections. Null after reporting an error.
	FValueRef ConvertObject(FValueRef Value, MIR::FType Type)
	{
		if (Value.IsNullOrPoison() || Value->Type == Type)
		{
			return Value;
		}

		// A type may name a family of MIR types, e.g. the virtual textures.
		if (const FTypeSymbol* Symbol = FindTypeSymbol(Type); Symbol && Symbol->Matches(Value->Type))
		{
			return Value;
		}

		const MIR::FTextureFromCollection* Member = Value->As<MIR::FTextureFromCollection>();
		if (!Member)
		{
			if (MaterialTranslation::IsTextureFromVirtualCollection(Value))
			{
				Errorf(TEXT("The textures of a virtual texture collection are Texture2Ds, they can't be converted to '%s'."), *Type.GetSpelling());
				return {};
			}
			Errorf(TEXT("A value of type '%s' doesn't convert to '%s'; only a texture of a collection converts to another type of texture, e.g. TextureCube(Decals[i])."), *SpellCodeType(Value->Type), *SpellCodeType(Type));
			return {};
		}

		const bool bIsMemberType = Type == MIR::FType::MakeTexture2D() || Type == MIR::FType::MakeTextureCube() || Type == MIR::FType::MakeTexture2DArray()
			|| Type == MIR::FType::MakeTextureCubeArray() || Type == MIR::FType::MakeTexture3D();
		if (!bIsMemberType)
		{
			Errorf(TEXT("Texture collections hold no '%s', only Texture2D, TextureCube, Texture2DArray, TextureCubeArray and Texture3D."), *Type.GetSpelling());
			return {};
		}
		return Em.TextureFromCollection(Member->Collection, Member->Index, Type);
	}

	// Parses the index of an accessor, e.g. Decals[i], whose '[' was consumed, and returns the element of Expr it reads.
	FExpr ParseAccessor(FExpr Expr)
	{
		const int32 Line = LookaheadLine;
		const int32 Column = LookaheadColumn;
		const FValueRef Index = ParseValueExpression();
		EE_CHECK();

		Consume(']');
		EE_CHECK();
		if (IsScanning())
		{
			return {};
		}

		if (!RequireReceiverValue(Expr) || CheckIsPoison(Expr.GetValue()) || CheckIsPoison(Index))
		{
			return {};
		}

		// The type of the value tells what its elements are (see FObjectTypeDesc::ReadElement). The errors of the index point
		// at it.
		const MIR::FType Type = Expr.GetValue()->Type;
		const FTypeSymbol* const TypeSymbol = FindTypeSymbol(Type);
		const FObjectTypeSymbol* const Object = TypeSymbol ? TypeSymbol->AsType<FObjectTypeSymbol>() : nullptr;
		if (!Object || !Object->ReadElement)
		{
			Errorf(TEXT("A value of type '%s' can't be indexed."), *SpellCodeType(Type));
			return {};
		}
		const FErrorLocationScope Location(*this, Line, Column);
		return FExpr::OfValue(Object->ReadElement(Em, Expr.GetValue(), Index));
	}

	// Checks that Receiver, whose member or element the code reads or assigns, has a value. Reports an error otherwise: an
	// output has none until the code assigns it, nor does a material attribute without default.
	bool RequireReceiverValue(const FExpr& Receiver)
	{
		if (Receiver.GetValue())
		{
			return true;
		}
		const FVariableSymbol* const Variable = Receiver.LValue.Variable;
		if (Variable && Variable->Type.IsAny() && Receiver.LValue.AttributePath.IsEmpty())
		{
			Errorf(TEXT("%s has no value yet, so no members nor elements: an output is assigned as a whole, e.g. 'out = Attributes;' after assigning the attributes of a local."), *Variable->GetDisplayName());
			return false;
		}
		return RequireValue(Receiver);
	}

	// Parses and applies suffix operations: swizzles (.xyzw or .rgba), aggregate attribute access (.AttributeName),
	// methods, members and accessors ([Index]). Supports chaining for swizzles (e.g., val.xxy.rg) and member access
	// (e.g., attr.BaseColor). Begin is where the code of Expr begins, if known (see FExpr::Source).
	FExpr ParsePrimaryExpressionSuffix(FExpr Expr, const TCHAR* Begin = nullptr)
	{
		while (Peek('.') || Peek('[') || Peek(CharToken("::")))
		{
			Expr.FloatLiteral.Reset();
			if (Begin)
			{
				Expr.Source = FStringView(Begin, UE_PTRDIFF_TO_INT32(LookaheadStr.GetData() - Begin)).TrimEnd();
			}
			if (Peek(CharToken("::")))
			{
				Errorf(TEXT("'::' names a member of a namespace or a value of an enum, e.g. 'UE::GameTime' or 'UE::ESpace::World'."));
				return {};
			}

			if (const FNamespaceSymbol* Namespace = Expr.GetSymbol<FNamespaceSymbol>())
			{
				const FString Name = GetQualifiedName(*Namespace);
				Errorf(TEXT("The members of namespace '%s' are named with '::', e.g. '%s::GameTime'."), *Name, *Name);
				return {};
			}
			if (const FTypeSymbol* Type = Expr.GetSymbol<FTypeSymbol>(); Type && Peek('['))
			{
				Errorf(TEXT("Type '%s' has no elements."), *GetQualifiedName(*Type));
				return {};
			}
			if (!Expr.IsSymbol() && Expr.GetEnum())
			{
				Errorf(TEXT("The values of the enum '%s' have no members or elements."), *Expr.GetEnum()->GetSpelling());
				return {};
			}

			if (Accept('['))
			{
				EE_CHECK();
				Expr = ParseAccessor(Expr);
				EE_CHECK();
				continue;
			}

			Consume('.');
			EE_CHECK();

			Expect(TK_Identifier);
			EE_CHECK();

			Expr = ParseMemberAccess(MoveTemp(Expr));
			EE_CHECK();
		}
		if (Begin)
		{
			Expr.Source = FStringView(Begin, UE_PTRDIFF_TO_INT32(LookaheadStr.GetData() - Begin)).TrimEnd();
		}
		return Expr;
	}

	// Parses the member access Receiver.Member, whose '.' was consumed and whose member is the lookahead token. What the
	// member names depends on the receiver:
	//  - a value of the enum the receiver names, e.g. Tangent in UE::ESpace::Tangent;
	//  - an attribute of a struct, e.g. BaseColor in Attributes.BaseColor;
	//  - a method or a property of an object, e.g. Sample in Tex.Sample(UV), Count in Decals.Count or Sample in
	//    Gradient.Sample(Time) (see FObjectTypeDesc::Methods);
	//  - a parameter of a parameter collection, e.g. WindSpeed in Weather.WindSpeed;
	//  - components of a vector: a channel the host names, e.g. Roughness in Params.Roughness, or a swizzle, e.g. xy.
	// In scan mode, the receiver has no value: the member keeps its place, if assignable, but for a call of it.
	FExpr ParseMemberAccess(FExpr Receiver)
	{
		const FStringView Member = LookaheadStr;

		if (const FTypeSymbol* TypeSymbol = Receiver.GetSymbol<FTypeSymbol>())
		{
			const FEnumDesc* Enum = TypeSymbol->Type.Enum;
			if (Enum && Enum->FindValue(Member))
			{
				Errorf(TEXT("The values of an enum are named with '::', e.g. '%s'."), *Enum->SpellValue(*Enum->FindValue(Member)));
				return {};
			}
			Errorf(TEXT("Type '%s' has no members."), *GetQualifiedName(*TypeSymbol));
			return {};
		}

		if (IsScanning())
		{
			Scan();
			EE_CHECK();
			if (!Peek('('))
			{
				return Receiver;
			}
			ScanArguments();
			return {};
		}

		if (!RequireReceiverValue(Receiver) || CheckIsPoison(Receiver.GetValue()))
		{
			return {};
		}

		const MIR::FType Type = Receiver.GetValue()->Type;

		if (const MIR::FAggregate* Aggregate = Type.AsAggregate())
		{
			const int32 AttrIndex = FindAttributeIndex(*Aggregate, Member);
			if (AttrIndex == INDEX_NONE)
			{
				ReportNoMember(Receiver, Type, Member, JoinAttributeNames(*Aggregate));
				return {};
			}
			Receiver.SetValue(Em.Subscript(Receiver.GetValue(), AttrIndex));
			Receiver.LValue.AttributePath.Add(AttrIndex);
			Receiver.ChannelNames = {};
			Receiver.SetEnum(GetAttributeEnum(Aggregate, AttrIndex));
			Scan();
			EE_CHECK();
			return Receiver;
		}

		// The type of the value tells what its members are: its methods and properties, or the members it reads by name (see
		// FObjectTypeDesc).
		const FTypeSymbol* const TypeSymbol = FindTypeSymbol(Type);
		const FObjectTypeSymbol* const Object = TypeSymbol ? TypeSymbol->AsType<FObjectTypeSymbol>() : nullptr;
		if (Object && !Object->Methods.IsEmpty())
		{
			return ParseMemberCall(Object->Methods, Receiver);
		}
		if (Object && Object->ReadMember)
		{
			const FValueRef Value = Object->ReadMember(Em, Receiver.GetValue(), Member);
			EE_CHECK();
			Scan();
			EE_CHECK();
			return FExpr::OfValue(Value);
		}

		// A component named by the channel names of the value, read like a swizzle of it.
		const int32 Channel = Receiver.ChannelNames.IndexOfByPredicate([Member](const FString& Name) { return Member.Equals(Name, ESearchCase::CaseSensitive); });
		if (Channel != INDEX_NONE)
		{
			MIR::FSwizzleMask Mask;
			Mask.Append(static_cast<MIR::EVectorComponent>(Channel));
			ApplyComponents(Receiver, Mask);
			Scan();
			EE_CHECK();
			return Receiver;
		}

		if (!Type.IsPrimitive())
		{
			ReportNoMember(Receiver, Type, Member, {});
			return {};
		}
		return ParseComponents(MoveTemp(Receiver), Type);
	}

	// Parses the components of Receiver, of Type, its member named by the lookahead token, a swizzle, e.g. xy or rgb.
	FExpr ParseComponents(FExpr Receiver, MIR::FType Type)
	{
		const FStringView Member = LookaheadStr;
		const int32 NumComponents = Type.GetPrimitive().NumComponents();
		if (!IsSwizzle(Member))
		{
			// The components of the value, as they are spelled, e.g. 'xyz' or 'rgb' for a float3.
			const int32 NumSpelled = FMath::Min(NumComponents, 4);
			ReportNoMember(Receiver, Type, Member, FString::Printf(TEXT("its components, e.g. '%.*s' or '%.*s'"), NumSpelled, TEXT("xyzw"), NumSpelled, TEXT("rgba")));
			return {};
		}
		if (Member.Len() > 4)
		{
			Errorf(TEXT("A swizzle reads 4 components at most: '%.*s'."), Member.Len(), Member.GetData());
			return {};
		}
		const MIR::FSwizzleMask Mask = ParseSwizzleMask(Member);

		for (int32 Index = 0; Index < Mask.NumComponents; ++Index)
		{
			if (static_cast<int32>(Mask.Components[Index]) >= NumComponents)
			{
				Errorf(TEXT("%s has no component '%c'."), *SpellReceiver(Receiver, Type), Member[Index]);
				return {};
			}
		}
		ApplyComponents(Receiver, Mask);
		Scan();
		EE_CHECK();
		return Receiver;
	}

	// Reads the components Mask of Expr, e.g. V.xy. Its place, if assignable, becomes those components, composed with
	// those it already is, e.g. V.x for V.xy.x. The components read are no longer those its channel names name.
	void ApplyComponents(FExpr& Expr, const MIR::FSwizzleMask& Mask)
	{
		if (Expr.LValue.Variable)
		{
			const MIR::FSwizzleMask& Place = Expr.LValue.Mask;
			MIR::FSwizzleMask Composed;
			for (int32 Index = 0; Index < Mask.NumComponents; ++Index)
			{
				Composed.Append(Place.NumComponents > 0 ? Place.Components[static_cast<int32>(Mask.Components[Index])] : Mask.Components[Index]);
			}
			Expr.LValue.Mask = Composed;
		}
		Expr.SetValue(Em.Swizzle(Expr.GetValue(), Mask));
		Expr.ChannelNames = {};
	}

	// The receiver of a member access, of Type, as errors name it, e.g. 'Scale' (of type float3).
	FString SpellReceiver(const FExpr& Receiver, MIR::FType Type) const
	{
		const FString TypeSpelling = SpellCodeType(Type);
		return Receiver.Source.IsEmpty()
			? FString::Printf(TEXT("A value of type %s"), *TypeSpelling)
			: FString::Printf(TEXT("'%.*s' (of type %s)"), Receiver.Source.Len(), Receiver.Source.GetData(), *TypeSpelling);
	}

	// How the code names Type: by the name it declares it with, e.g. FMaterialAttributes for an aggregate the host declares
	// (see FUMSLCompiler::DeclareAggregate), or as the language spells it, e.g. float3 or UE::FNoiseOptions.
	FString SpellCodeType(MIR::FType Type) const
	{
		const FTypeSymbol* Symbol = FindTypeSymbol(Type);
		return Symbol ? GetQualifiedName(*Symbol) : FUMSLType(Type).GetSpelling();
	}

	// Reports that Receiver, of Type, has no member Member; Expected lists the members it has, if any.
	void ReportNoMember(const FExpr& Receiver, MIR::FType Type, FStringView Member, const FString& Expected)
	{
		Errorf(TEXT("%s has no member '%.*s'%s."), *SpellReceiver(Receiver, Type), Member.Len(), Member.GetData(),
			Expected.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (expected %s)"), *Expected));
	}

	// Parses the call of the member of an object among Members, whose name is the lookahead token, e.g. Sample in
	// Tex.Sample(UV): a method or a property of Object (see FObjectTypeDesc::Methods).
	// A sample keeps the names the host gives the channels of the object (see FUMSLFunction::bSamplesChannels).
	FExpr ParseMemberCall(TConstArrayView<FUMSLFunction> Members, const FExpr& Object)
	{
		const FStringView Member = LookaheadStr;
		const int32 Line = LookaheadLine;
		const int32 Column = LookaheadColumn;
		Scan();
		EE_CHECK();

		const FUMSLFunction* Function = FindFunction(Members, Member);
		if (!Function)
		{
			ErrorfAt(Line, Column, TEXT("%s has no member '%.*s' (expected %s)."), *SpellReceiver(Object, Object.GetValue()->Type), Member.Len(), Member.GetData(), *JoinFunctionNames(Members));
			return {};
		}
		FExpr Result = ParseCall(*Function, Line, Column, Object.GetValue());
		if (Function->bSamplesChannels)
		{
			Result.ChannelNames = Object.ChannelNames;
		}
		return Result;
	}

	// The component Char names in a swizzle, e.g. Y for y or g; none if it names none.
	static TOptional<MIR::EVectorComponent> ParseSwizzleComponent(TCHAR Char)
	{
		switch (FChar::ToLower(Char))
		{
			case 'x': case 'r': return MIR::EVectorComponent::X;
			case 'y': case 'g': return MIR::EVectorComponent::Y;
			case 'z': case 'b': return MIR::EVectorComponent::Z;
			case 'w': case 'a': return MIR::EVectorComponent::W;
			default: return {};
		}
	}

	// Whether Name spells a swizzle, e.g. xy or rgb, of any length.
	static bool IsSwizzle(FStringView Name)
	{
		if (Name.IsEmpty())
		{
			return false;
		}
		for (const TCHAR Char : Name)
		{
			if (!ParseSwizzleComponent(Char))
			{
				return false;
			}
		}
		return true;
	}

	// The swizzle Name spells, of 4 components at most (see IsSwizzle).
	static MIR::FSwizzleMask ParseSwizzleMask(FStringView Name)
	{
		check(IsSwizzle(Name) && Name.Len() <= 4);
		MIR::FSwizzleMask Mask;
		for (const TCHAR Char : Name)
		{
			Mask.Append(*ParseSwizzleComponent(Char));
		}
		return Mask;
	}

	// Parses a type constructor call like float3(1, 2, 3), of Type, named at Line and Column. Expects '(' as lookahead
	// token. A single argument is converted to the type: a scalar to each component, and a vector by its first components,
	// padded with zeros if it has fewer. Several arguments are the components of the value, one after the other, e.g.
	// float4(Color, 1.0): as many as the type has.
	FValueRef ParsePrimitiveConstructor(MIR::FType Type, int32 Line, int32 Column)
	{
		check(Type.IsPrimitive());

		Consume('(');
		EE_CHECK();

		const int32 NumComponents = Type.GetPrimitive().NumComponents();
		FValueRef Args[4] = {};
		int32 NumArgs = 0;
		do
		{
			if (NumArgs == NumComponents)
			{
				Errorf(TEXT("Too many arguments for constructor (expected %d or less)."), NumComponents);
				return {};
			}
			const FExpr Arg = ParseExpression();
			EE_CHECK();
			Args[NumArgs++] = GetValueFor(Arg, Type);
		} while (Accept(','));

		Consume(')');
		EE_CHECK();
		if (IsScanning())
		{
			return {};
		}

		// The errors of the construction point at the type.
		const FErrorLocationScope Location(*this, Line, Column);
		if (NumArgs == 1)
		{
			return Em.Cast(Args[0], Type);
		}

		const FValueRef Value = Em.Vector(Args[0], Args[1], Args[2], Args[3]);
		EE_CHECK();
		if (!Value || CheckIsPoison(Value))
		{
			return {};
		}
		if (Value->Type.GetNumComponents() != NumComponents)
		{
			Errorf(TEXT("'%s' is constructed from %d components, got %d."), *SpellCodeType(Type), NumComponents, Value->Type.GetNumComponents());
			return {};
		}
		return Em.Cast(Value, Type);
	}

	// Parses a type specifier and returns the type, any for 'auto': a primitive type, or the name of a type, possibly
	// qualified, e.g. Texture2D or UE::ESpace. In scan mode, a name may be of an unknown type, any.
	FUMSLType ParseType()
	{
		if (Peek(TK_Identifier))
		{
			const TCHAR* const Begin = LookaheadStr.GetData();
			int32 NameLine = 0;
			int32 NameColumn = 0;
			const FSymbol* const Symbol = ParseQualifiedName(/*bReportErrors*/ true, NameLine, NameColumn);
			EE_CHECK();
			const FTypeSymbol* const Type = Symbol ? Symbol->As<FTypeSymbol>() : nullptr;
			if (!Type && IsScanning())
			{
				return {};
			}
			if (!Type)
			{
				const FStringView Name = FStringView(Begin, UE_PTRDIFF_TO_INT32(LookaheadStr.GetData() - Begin)).TrimEnd();
				ErrorfAt(NameLine, NameColumn, TEXT("'%.*s' is not a type."), Name.Len(), Name.GetData());
				return {};
			}
			return Type->Type;
		}

		// A scalar type has no arity, e.g. float.
		const int32 NumComponents = FMath::Max(LookaheadArity, 1);
		FUMSLType Type;
		switch (LookaheadId)
		{
			case TK_auto:  Type = MIR::FType::MakeVoid(); break;
			case TK_bool:  Type = MIR::FType::MakeBoolVector(NumComponents); break;
			case TK_int:   Type = MIR::FType::MakeIntVector(NumComponents); break;
			case TK_float: Type = MIR::FType::MakeFloatVector(NumComponents); break;
			// Large World Coordinates: not IEEE doubles, but a float tile and a float offset.
			case TK_double: Type = MIR::FType::MakeVector(MIR::EScalarKind::Double, NumComponents); break;
			default:
				SyntaxError();
				return {};
		}
		Scan();
		return Type;
	}

	// Whether the statement at the lookahead token declares a local or a function, e.g. float3 V or UE::ESpace S, rather
	// than computing an expression, e.g. float3(V).x. In scan mode, an unknown name may be a type. Nothing is consumed.
	bool IsDeclarationAhead()
	{
		const FLexerState State = SaveLexer();
		const bool bIsPrimitiveType = Peek(TK_auto) || Peek(TK_bool) || Peek(TK_int) || Peek(TK_float) || Peek(TK_double);
		if (bIsPrimitiveType)
		{
			Scan();
		}
		int32 NameLine = 0;
		int32 NameColumn = 0;
		const FSymbol* const Symbol = bIsPrimitiveType ? nullptr : ParseQualifiedName(/*bReportErrors*/ false, NameLine, NameColumn);
		const bool bIsType = bIsPrimitiveType || (Symbol ? Symbol->As<FTypeSymbol>() != nullptr : IsScanning());
		const bool bIsDeclaration = bIsType && Peek(TK_Identifier);
		RestoreLexer(State);
		return bIsDeclaration;
	}

	// Returns whether a variable or a parameter of Type, named at Line and Column, is constant if it is a string: a string
	// is only read while the code is translated, so it is always spelled 'const string'. Reports an error otherwise.
	bool CheckStringIsConstant(const FUMSLType& Type, bool bConstant, int32 Line, int32 Column)
	{
		if (!Type.MIRType.IsString() || bConstant)
		{
			return true;
		}
		ErrorfAt(Line, Column, TEXT("A string is constant: write 'const string'."));
		return false;
	}

	// Validates that the current token is a semicolon or end of source.
	void ExpectEndOfStmt()
	{
		if (!Peek(';') && !Peek(TK_EndOfSource) && !(ScopeDepth > 0 && Peek('}')))
		{
			Errorf(TEXT("Expected ';'."));
		}
	}

	// Validates the lookahead token and consumes it, reporting an error if it doesn't match.
	void Consume(int32 TokenId)
	{
		Expect(TokenId);
		Scan();
	}

	// Returns true if the lookahead token matches and consumes it; otherwise returns false.
	bool Accept(int32 TokenId)
	{
		if (Peek(TokenId))
		{
			Scan();
			return true;
		}
		return false;
	}

	// Reports an error if the lookahead token does not match the expected token ID.
	void Expect(int32 TokenId)
	{
		if (!Peek(TokenId))
		{
			Errorf(TEXT("Unexpected token '%.*s'. Expected %s instead."), LookaheadStr.Len(), LookaheadStr.GetData(), TokenIdToString(TokenId));
		}
	}

	// Returns true if the lookahead token matches the given token ID.
	bool Peek(int32 TokenId)
	{
		return LookaheadId == TokenId;
	}

	// Reports a syntax error for an unexpected token.
	void SyntaxError()
	{
		Errorf(TEXT("Unexpected token '%.*s'."), LookaheadStr.Len(), LookaheadStr.GetData());
	}

	// The scopes, innermost last: the scope of the host, holding the values and the types it declares, the scope of the
	// module within it, holding the types and functions the code declares, the scope of the top level within that, then
	// those of the blocks, and those of the functions being expanded, within the module.
	TArray<FScope*> ScopeStack;

	// The scopes popped, which the scopes pushed next reuse.
	TArray<FScope*> FreeScopes;

	FScope* HostScope = nullptr;
	FScope* ModuleScope = nullptr;
	FScope* CurrentScope = nullptr;

	// The locals in scope in the function being expanded, or at the top level, in declaration order.
	TArray<FVariableSymbol*, TInlineAllocator<32>> Variables;

	// Number of blocks the parser is in.
	int32 ScopeDepth = 0;

	//----------------------------------- Local functions ------------------------------------
	//
	// The code declares functions at the top level, like in HLSL:
	//   float3 Tint(float3 Color, float Amount = 0.5) { return lerp(Color, Color * float3(1, 0.5, 0.2), Amount); }
	// They are FUMSLFunctions like the builtins, so their calls are checked and their arguments converted the same way. MIR
	// has no calls, so each call expands the body again: it is parsed and emitted with the parameters bound to the arguments
	// (see ExpandFunction). The body is scanned at the declaration (see EMode::Scan): its syntax errors are reported there,
	// and the others at the calls, as what it means depends on their arguments, like a template. A body sees
	// its parameters and locals, the types, enums and functions declared before it, the builtins and the host identifiers,
	// but not the locals of its caller nor the outputs. Functions can't be recursive, and their 'return' is the last
	// statement of their body. Parameters are of any type, an object too, e.g. a texture; 'const' ones take constants, e.g.
	// for a 'static if', and 'auto' ones take any type, the one of each argument, and its enum if any. An 'auto' function
	// returns the type of the value it returns, and its enum.

	// A function the code declares.
	struct FLocalFunction
	{
		FUMSLFunctionSignature Signature;
		FUMSLFunction Function;

		// The lexer at the '{' starting the body.
		FLexerState Body;

		// Whether the body is being expanded, to report recursion.
		bool bIsExpanding = false;
	};

	// The function whose body is being expanded, null at the top level.
	FLocalFunction* CurrentFunction = nullptr;

	// The value the body being expanded returns, none until its 'return', null in scan mode, and its enum, if any.
	TOptional<FValueRef> ReturnValue;
	const FEnumDesc* ReturnEnum = nullptr;

	// The enum of the value the function expanded last returned, if any: the one of its return type, or of its return
	// expression for an 'auto' return type (see ParseCall).
	const FEnumDesc* ExpandedReturnEnum = nullptr;

	// The enums of the arguments of the call being emitted, null for those of none, which the parameters keeping one take
	// (see FUMSLParam::bKeepsEnum).
	TConstArrayView<const FEnumDesc*> CallArgumentEnums;

	// Parses the declaration of the function Name returning ReturnType, whose name was scanned, and scans its body.
	int32 ParseFunctionDecl(const FUMSLType& ReturnType, FStringView Name)
	{
		if (ScopeDepth > 0 || CurrentFunction)
		{
			Errorf(TEXT("Functions can only be declared at the top level, outside of blocks and functions."));
			return {};
		}
		if (!CheckDeclaredNameIsFree(TEXT("Function"), Name, ESymbolKind::Function))
		{
			return {};
		}

		FLocalFunction* const Function = Owned.New<FLocalFunction>();
		Function->Signature.ReturnType = ReturnType;
		Consume('(');
		EE_CHECK();
		if (!Peek(')'))
		{
			do
			{
				if (!ParseFunctionParam(Name, Function->Signature.Params))
				{
					return {};
				}
			} while (Accept(','));
		}
		Consume(')');
		EE_CHECK();

		if (!Peek('{'))
		{
			Errorf(TEXT("Expected the body of function '%.*s', between braces."), Name.Len(), Name.GetData());
			return {};
		}
		Function->Body = SaveLexer();

		FLocalFunction* const Declared = Function;
		Declared->Function = { .Name = Name, .Signature = &Declared->Signature, .Emit = MakeUMSLValueProvider([this, Declared](FMaterialEmitter&, FUMSLArguments Arguments)
		{
			return CallFunction(*Declared, Arguments);
		}) };
		ModuleScope->Add(*Owned.New<FFunctionSymbol>(Declared->Function, EFunctionOrigin::Code));

		// The body is scanned once, here, and emitted by each call.
		ParseInScanMode(nullptr, [this, Declared] { ExpandFunction(*Declared, {}); });
		return {};
	}

	// Parses a parameter of the function FunctionName into Params: [const] Type Name [= Default]. Returns false if an error
	// was reported.
	bool ParseFunctionParam(FStringView FunctionName, TArray<FUMSLParam>& Params)
	{
		const bool bConstant = Accept(TK_const);
		if (HasFailed())
		{
			return false;
		}
		if (!Peek(TK_auto) && !Peek(TK_bool) && !Peek(TK_int) && !Peek(TK_float) && !Peek(TK_double) && !Peek(TK_Identifier))
		{
			Errorf(TEXT("Expected the type of a parameter of function '%.*s', got '%.*s'."), FunctionName.Len(), FunctionName.GetData(), LookaheadStr.Len(), LookaheadStr.GetData());
			return false;
		}
		const FUMSLType Type = ParseType();
		if (HasFailed())
		{
			return false;
		}

		Expect(TK_Identifier);
		if (HasFailed())
		{
			return false;
		}
		const FStringView Name = LookaheadStr;
		const int32 NameLine = LookaheadLine;
		const int32 NameColumn = LookaheadColumn;
		if (!CheckStringIsConstant(Type, bConstant, NameLine, NameColumn))
		{
			return false;
		}
		if (Params.ContainsByPredicate([Name](const FUMSLParam& Param) { return Name.Equals(Param.Name, ESearchCase::CaseSensitive); }))
		{
			Errorf(TEXT("Parameter '%.*s' already declared."), Name.Len(), Name.GetData());
			return false;
		}
		if (Name.Equals(FunctionName, ESearchCase::CaseSensitive))
		{
			Errorf(TEXT("Parameter '%.*s' shadows a function."), Name.Len(), Name.GetData());
			return false;
		}

		// The body doesn't see the locals of the top level, so a parameter may share their names.
		if (!CheckDeclaredNameIsFree(TEXT("Parameter"), Name, ESymbolKind::Variable, ModuleScope))
		{
			return false;
		}
		Scan();
		if (HasFailed())
		{
			return false;
		}

		FUMSLParam Param = FUMSLParam::Of(Name, Type);
		Param.bConstant = bConstant;
		Param.bKeepsEnum = Type.IsAny();
		if (Accept('='))
		{
			// The default is emitted once, here, and spelled as the code writes it.
			const TCHAR* const DefaultStart = LookaheadStr.GetData();
			const FExpr DefaultExpr = ParseExpression(GetTypeHint(Type));
			if (HasFailed())
			{
				return false;
			}
			// The errors of the default point at the parameter.
			const FErrorLocationScope Location(*this, NameLine, NameColumn);
			const FValueRef Default = Convert(DefaultExpr, Type);
			if (HasFailed() || !Default || CheckIsPoison(Default))
			{
				return false;
			}
			if (!Em.IsConstant(Default))
			{
				Errorf(TEXT("The default of parameter '%.*s' of function '%.*s' must be constant."), Name.Len(), Name.GetData(), FunctionName.Len(), FunctionName.GetData());
				return false;
			}
			FString Spelling{ FStringView(DefaultStart, static_cast<int32>(LookaheadStr.GetData() - DefaultStart)) };
			Spelling.TrimEndInline();
			MIR::FValue* const DefaultValue = Default.Value;
			Param = Param.DefaultsWith([DefaultValue](FMaterialEmitter&, FUMSLArguments) { return FValueRef{ DefaultValue }; }, MoveTemp(Spelling));
		}
		else if (!Params.IsEmpty() && Params.Last().IsOptional())
		{
			Errorf(TEXT("Parameter '%.*s' of function '%.*s' must have a default, as the parameters before it do."), Name.Len(), Name.GetData(), FunctionName.Len(), FunctionName.GetData());
			return false;
		}
		Params.Add(MoveTemp(Param));
		return true;
	}

	// Emits the call of Function with Arguments, located where ParseCall says its errors are: expands its body, then goes
	// back to the code after the call. The errors of the body are located in it, and tell the call they come from.
	FValueRef CallFunction(FLocalFunction& Function, FUMSLArguments Arguments)
	{
		const FStringView Name = Function.Function.Name;
		if (Function.bIsExpanding)
		{
			return Em.Errorf(TEXT("Function '%.*s' calls itself, but functions can't be recursive."), Name.Len(), Name.GetData());
		}
		if (++NumFunctionExpansions > MaxFunctionExpansions)
		{
			return Em.Errorf(TEXT("The code expands more than %d calls of functions: each call emits the body of the function again, and the calls in it."), MaxFunctionExpansions);
		}

		const FLocation CallLocation = ErrorLocation.Get(FLocation{ LookaheadLine, LookaheadColumn });
		CallStack.Add({ CallLocation, Name });
		const TGuardValue<TOptional<FLocation>> BodyLocation(ErrorLocation, TOptional<FLocation>{});
		const FLexerState CallLexer = SaveLexer();
		const FValueRef Value = ExpandFunction(Function, Arguments);
		RestoreLexer(CallLexer);
		CallStack.Pop();
		return Value;
	}

	// Emits the body of Function with its parameters bound to Arguments, in a scope of its own: the state of the caller
	// (its scope, locals, loops and path) is set aside meanwhile. The body is in a scope of the module, so it doesn't see
	// the locals of its caller. Returns the value of its 'return', null on error. The lexer is left after the body. In scan
	// mode, the body is only scanned, and the parameters have no value, nor any arguments.
	FValueRef ExpandFunction(FLocalFunction& Function, FUMSLArguments Arguments)
	{
		const FUMSLFunction& Declared = Function.Function;
		check(!Function.bIsExpanding);

		FScope* const CallerScope = CurrentScope;
		const int32 CallerNumScopes = ScopeStack.Num();
		TArray<FVariableSymbol*, TInlineAllocator<32>> CallerVariables = MoveTemp(Variables);
		TArray<FLoopContext> CallerLoopStack = MoveTemp(LoopStack);
		const int32 CallerScopeDepth = ScopeDepth;
		const FValueRef CallerPathCondition = PathCondition;
		const bool bCallerPathExited = bPathExited;
		FLocalFunction* const CallerFunction = CurrentFunction;
		const TOptional<FValueRef> CallerReturnValue = ReturnValue;
		const FEnumDesc* const CallerReturnEnum = ReturnEnum;
		Variables.Reset();
		LoopStack.Reset();
		CurrentScope = PushScope(ModuleScope);
		ScopeDepth = 0;
		PathCondition = {};
		bPathExited = false;
		CurrentFunction = &Function;
		ReturnValue.Reset();
		ReturnEnum = nullptr;
		Function.bIsExpanding = true;

		for (int32 Index = 0; Index < Declared.Signature->Params.Num(); ++Index)
		{
			const FUMSLParam& Param = Declared.Signature->Params[Index];
			// An 'auto' parameter is of the type and of the enum of its argument, like an 'auto' local of those of its
			// initializer. A constant one can't be assigned, like a constant local.
			const FValueRef Argument = IsScanning() ? FValueRef{} : Arguments[Index];
			FUMSLType Type = Param.Type.IsAny() && Argument ? FUMSLType(Argument->Type) : Param.Type;
			if (Param.bKeepsEnum && !IsScanning() && CallArgumentEnums.IsValidIndex(Index))
			{
				Type.Enum = CallArgumentEnums[Index];
			}
			if (Param.bConstant)
			{
				DeclareConstant(Param.Name, Type, Argument);
			}
			else
			{
				DeclareLocal(Param.Name, Type, Argument);
			}
		}
		RestoreLexer(Function.Body);
		ParseScopedBlock();
		const FValueRef Result = ReturnValue.Get(FValueRef{});
		if (!HasFailed() && !ReturnValue)
		{
			Errorf(TEXT("Function '%.*s' must end with a return statement."), Declared.Name.Len(), Declared.Name.GetData());
		}

		Function.bIsExpanding = false;
		ExpandedReturnEnum = ReturnEnum;
		ReturnEnum = CallerReturnEnum;
		ReturnValue = CallerReturnValue;
		CurrentFunction = CallerFunction;
		bPathExited = bCallerPathExited;
		PathCondition = CallerPathCondition;
		ScopeDepth = CallerScopeDepth;
		LoopStack = MoveTemp(CallerLoopStack);
		Variables = MoveTemp(CallerVariables);
		PopScopes(CallerNumScopes);
		CurrentScope = CallerScope;
		return HasFailed() ? FValueRef{} : Result;
	}

	// Parses a return statement of the body of the function being expanded, its last statement: return Value;
	int32 ParseReturn()
	{
		const int32 Line = LookaheadLine;
		const int32 Column = LookaheadColumn;
		Scan();
		EE_CHECK();
		if (!CurrentFunction)
		{
			ErrorfAt(Line, Column, TEXT("'return' is only allowed in the body of a function."));
			return {};
		}
		if (ScopeDepth != 1)
		{
			ErrorfAt(Line, Column, TEXT("'return' must be the last statement of the body of a function, outside of blocks, 'if' and 'for'."));
			return {};
		}

		const FUMSLType& ReturnType = CurrentFunction->Signature.ReturnType;
		const FExpr Expr = ParseExpression(GetTypeHint(ReturnType));
		EE_CHECK();

		// The errors of the value returned point at the 'return'.
		FValueRef Value;
		if (!IsScanning())
		{
			const FErrorLocationScope Location(*this, Line, Column);
			Value = Convert(Expr, ReturnType);
			EE_CHECK();
			if (!Value || CheckIsPoison(Value))
			{
				return {};
			}
		}
		Accept(';');
		if (!Peek('}'))
		{
			ErrorfAt(Line, Column, TEXT("'return' must be the last statement of the body of a function, outside of blocks, 'if' and 'for'."));
			return {};
		}
		ReturnValue = Value;
		ReturnEnum = IsScanning() || !ReturnType.IsAny() ? ReturnType.Enum : Expr.GetEnum();
		return {};
	}
};

// Whether the operator TokenId assigns its operand.
static bool IsAssignmentToken(int32 TokenId)
{
	return TokenId == '=' || CompoundOpToBaseOp(TokenId) != -1 || TokenId == CharToken("++") || TokenId == CharToken("--");
}

// What Code uses, from its tokens (see GetUMSLCodeUsage).
static FUMSLCodeUsage ScanCodeUsage(FStringView Code)
{
	FUMSLCodeUsage Usage;
	const FUMSLBuiltins& Builtins = FUMSLBuiltins::Get();

	// The members the accesses being read name, e.g. Layer and BaseColor in M.Layer.BaseColor, which an assignment assigns.
	TArray<FStringView, TInlineAllocator<8>> Members;
	auto AssignMembers = [&Usage, &Members]()
	{
		const TConstArrayView<FMaterialAggregateAttribute> Attributes = MaterialAttributesAggregate::Get()->Attributes;
		for (const FStringView Member : Members)
		{
			if (const int32 Index = FindAttributeIndex(Attributes, Member); Index != INDEX_NONE)
			{
				Usage.AssignedMaterialAttributes.AddUnique(Index);
			}
		}
	};

	FTokenLexer Lexer{ Code };
	Lexer.Setup();
	int32 PreviousTokenId = TK_EndOfSource;
	bool bPrefixIncrement = false;
	while (!Lexer.IsAtEnd())
	{
		const int32 TokenId = Lexer.LookaheadId;
		const FStringView Token = Lexer.LookaheadStr;
		Lexer.Scan();

		if (TokenId == TK_Identifier && PreviousTokenId == '.')
		{
			// A member: a method if called, counted by its name whatever its object is, or one an assignment may assign.
			if (Lexer.LookaheadId == '(')
			{
				Usage.Builtins |= Builtins.GetMethodUsage(Token);
			}
			else
			{
				Members.Add(Token);
			}
		}
		else if (TokenId == TK_Identifier)
		{
			// A name, qualified or not, e.g. UE::SceneColor: a builtin if the symbols of the language resolve it to one. A
			// local can't shadow them.
			Members.Reset();
			const FSymbol* Symbol = Builtins.GetScope().Find(Token);
			while (Symbol && Symbol->Members && Lexer.LookaheadId == CharToken("::"))
			{
				Lexer.Scan();
				Symbol = Lexer.LookaheadId == TK_Identifier ? Symbol->Members->Find(Lexer.LookaheadStr) : nullptr;
				Lexer.Scan();
			}
			if (const FFunctionSymbol* Function = Symbol ? Symbol->As<FFunctionSymbol>() : nullptr)
			{
				Usage.Builtins |= GetUsage(*Function->Function);
			}
		}
		else if (TokenId != '.')
		{
			// The accesses before the token end. An assignment assigns the members they name, and so does an increment
			// before them, e.g. ++M.Count.
			if (bPrefixIncrement || IsAssignmentToken(TokenId))
			{
				AssignMembers();
			}
			Members.Reset();
			const bool bIsAfterOperand = PreviousTokenId == TK_Identifier || PreviousTokenId == ')' || PreviousTokenId == ']';
			bPrefixIncrement = (TokenId == CharToken("++") || TokenId == CharToken("--")) && !bIsAfterOperand;
		}
		PreviousTokenId = TokenId;
	}
	if (bPrefixIncrement)
	{
		AssignMembers();
	}
	return Usage;
}

#undef EE_CHECK

} // namespace UE::UMSL::Private

FUMSLCodeUsage GetUMSLCodeUsage(FStringView Code)
{
	return UE::UMSL::Private::ScanCodeUsage(Code);
}

FString FUMSLType::GetSpelling() const
{
	return UE::UMSL::Private::SpellType(*this);
}

FUMSLParam FUMSLParam::Optional() const
{
	return DefaultsWith([](FMaterialEmitter& Em, FUMSLArguments Arguments) { return MIR::FValueRef{}; });
}

FUMSLParam FUMSLParam::DefaultsTo(double Number) const
{
	// The default of an enum parameter is spelled by the name of its value, e.g. UE::ESamplerSource::FromAsset.
	const FUMSLEnumValue* EnumValue = Type.Enum ? Type.Enum->Values.FindByPredicate([Number](const FUMSLEnumValue& Value) { return Value.Value == Number; }) : nullptr;
	FString Spelling = EnumValue ? Type.Enum->SpellValue(*EnumValue)
		: Type.MIRType.IsInteger() ? FString::Printf(TEXT("%lld"), static_cast<int64>(Number))
		: FString::SanitizeFloat(Number);
	return DefaultsWith([Number](FMaterialEmitter& Em, FUMSLArguments Arguments) { return Em.ConstantFloat(static_cast<MIR::TFloat>(Number)); }, MoveTemp(Spelling));
}

FUMSLParam FUMSLParam::DefaultsToValue(FStringView Value) const
{
	using namespace UE::UMSL::Private;
	const FUMSLFunction* const* Function = FUMSLBuiltins::ResolveDefault(Value);
	FUMSLParam Param = DefaultsWith([Function](FMaterialEmitter& Em, FUMSLArguments) { return EmitWithDefaults(Em, **Function); }, FString(Value));
	Param.DefaultFunction = Function;
	return Param;
}

struct FUMSLCompiler::FImpl : UE::UMSL::Private::FParser
{
	using FParser::FParser;
};

FUMSLCompiler::FUMSLCompiler(FMaterialEmitter& Em, FStringView Code)
	: Impl{ MakeUnique<FImpl>(Em, Code) }
{
}

FUMSLCompiler::~FUMSLCompiler() = default;

void FUMSLCompiler::DeclareValue(FUMSLHostValue Value)
{
	using namespace UE::UMSL::Private;
	if (Impl->HostScope->Find(Value.Name))
	{
		return;
	}
	Impl->HostScope->Add(*Impl->Owned.New<FHostSymbol>(MoveTemp(Value)));
}

void FUMSLCompiler::DeclareInputs(int32 Num, TFunction<MIR::FValueRef(FMaterialEmitter& Em, int32 Index)> ReadIndexed)
{
	check(Num >= 0 && (Num == 0 || ReadIndexed));
	Impl->InputValues.Init({}, Num);
	Impl->ReadInput = MoveTemp(ReadIndexed);
}

void FUMSLCompiler::DeclareOutputs(int32 Num)
{
	Impl->NumOutputs = FMath::Max(1, Num);
}

void FUMSLCompiler::DeclareAggregate(const MIR::FAggregate* Aggregate)
{
	check(Aggregate);
	const FStringView Name = Impl->Owned.NewString(GetAggregateTypeName(Aggregate->Name));
	UE::UMSL::Private::DeclareType(*Impl->HostScope, *Impl->Owned.New<UE::UMSL::Private::FStructTypeSymbol>(Name, Aggregate));
}

FUMSLType FUMSLCompiler::DeclareEnum(const FString& Name, TConstArrayView<TPair<FString, double>> Values)
{
	checkf(!Values.IsEmpty(), TEXT("Enum '%s' has no value."), *Name);
	FUMSLEnum* const Enum = Impl->Owned.New<FUMSLEnum>();
	Enum->Name = Name;
	Enum->ScalarKind = MIR::EScalarKind::Float;
	for (const TPair<FString, double>& Value : Values)
	{
		Enum->Values.Add({ Value.Key, Value.Value });
	}
	const FUMSLType Type = FUMSLType::OfEnum(*Enum);
	UE::UMSL::Private::DeclareType(*Impl->HostScope, *Impl->Owned.New<UE::UMSL::Private::FEnumTypeSymbol>(Enum->Name, *Enum));
	return Type;
}

FString FUMSLCompiler::GetAggregateTypeName(FName AggregateName)
{
	return TEXT("F") + AggregateName.ToString();
}

bool FUMSLCompiler::Run()
{
	return Impl->Run();
}

MIR::FValueRef FUMSLCompiler::GetError() const
{
	return Impl->LastError;
}

TConstArrayView<MIR::FValueRef> FUMSLCompiler::GetOutputs() const
{
	return Impl->OutputValues;
}

MIR::FValueRef FUMSLCompiler::GetLastValue() const
{
	return Impl->LastValue;
}

void FUMSLCompiler::ReportError(const FString& Message)
{
	Impl->ReportHostError(Message);
}

bool FUMSLCompiler::IsReservedName(FStringView Name)
{
	using namespace UE::UMSL::Private;

	// Keywords, and the vector types, e.g. float3.
	int32 Arity = 0;
	if (ClassifyKeyword(Name, Arity) != TK_Identifier)
	{
		return true;
	}

	return FUMSLBuiltins::Get().FindQualifiedSymbol(Name) != nullptr;
}

bool FUMSLCompiler::IsIdentifier(FStringView Name)
{
	using namespace UE::UMSL::Private;

	// The lexer tells: the whole of Name is a single token, an identifier or a keyword, which is spelled like one.
	FTokenLexer Lexer{ Name };
	Lexer.Setup();
	int32 Arity = 0;
	const bool bIsWord = Lexer.LookaheadId == TK_Identifier || ClassifyKeyword(Name, Arity) != TK_Identifier;
	return !Lexer.bFailed && bIsWord && !Name.IsEmpty() && Lexer.LookaheadStr.Len() == Name.Len();
}

bool FUMSLCompiler::IsSwizzle(FStringView Name)
{
	return UE::UMSL::Private::FParser::IsSwizzle(Name);
}

bool FUMSLCompiler::TryGetErrorLocation(FStringView Message, int32& OutLine, int32& OutColumn)
{
	// A location is spelled "at <line>:<column>: " (see FormatErrorLocation). The last one is where the error is: the ones
	// before it are the calls of the functions it comes from.
	auto ReadNumber = [Message](int32& Index, int32& OutNumber)
	{
		const int32 Start = Index;
		int64 Number = 0;
		for (; Index < Message.Len() && FChar::IsDigit(Message[Index]); ++Index)
		{
			Number = FMath::Min<int64>(Number * 10 + (Message[Index] - TEXT('0')), MAX_int32);
		}
		OutNumber = static_cast<int32>(Number);
		return Index > Start;
	};
	auto ReadColon = [Message](int32& Index)
	{
		return Index < Message.Len() && Message[Index++] == TEXT(':');
	};

	const FStringView Prefix = TEXTVIEW("at ");
	bool bFound = false;
	for (int32 At = 0; At + Prefix.Len() < Message.Len(); ++At)
	{
		const bool bStartsWord = At == 0 || !FChar::IsAlnum(Message[At - 1]);
		if (!bStartsWord || !Message.Mid(At, Prefix.Len()).Equals(Prefix, ESearchCase::CaseSensitive))
		{
			continue;
		}
		int32 Index = At + Prefix.Len();
		int32 Line = 0;
		int32 Column = 0;
		if (ReadNumber(Index, Line) && ReadColon(Index) && ReadNumber(Index, Column) && ReadColon(Index))
		{
			OutLine = Line;
			OutColumn = Column;
			bFound = true;
		}
	}
	return bFound;
}

#endif // WITH_EDITOR
