// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/UMSLCompilerPrivate.h"

#if WITH_EDITOR
#include "Materials/MaterialAggregate.h"

namespace UE::UMSL::Private
{

// Calls Visit on the symbols of Scope and, recursively, on the members of the namespaces in it.
template <typename TVisitor>
static void VisitSymbols(const FScope& Scope, TVisitor&& Visit)
{
	for (const TPair<FStringView, FSymbol*>& Pair : Scope.Symbols)
	{
		Visit(*Pair.Value);
		if (const FNamespaceSymbol* Namespace = Pair.Value->As<FNamespaceSymbol>())
		{
			VisitSymbols(Namespace->MemberScope, Visit);
		}
	}
}

// Spells the type of a material attribute as UMSL code declares it, e.g. "float3".
static FString GetAttributeTypeSpelling(const FMaterialAggregateAttribute& Attribute)
{
	static_assert((int32)EMaterialAggregateAttributeType::Bool1 == 0 && (int32)EMaterialAggregateAttributeType::UInt1 == 4 && (int32)EMaterialAggregateAttributeType::Float4 == 11);

	const int32 TypeIndex = (int32)Attribute.Type;
	if (TypeIndex <= (int32)EMaterialAggregateAttributeType::Float4)
	{
		static const TCHAR* const ScalarTypeNames[] = { TEXT("bool"), TEXT("int"), TEXT("float") };
		const int32 NumComponents = TypeIndex % 4 + 1;
		return NumComponents > 1 ? FString::Printf(TEXT("%s%d"), ScalarTypeNames[TypeIndex / 4], NumComponents) : FString(ScalarTypeNames[TypeIndex / 4]);
	}
	return Attribute.Aggregate ? Attribute.Aggregate->GetName() : StaticEnum<EMaterialAggregateAttributeType>()->GetNameStringByValue(TypeIndex);
}

// Lists every name the language defines (see FUMSLCompiler::GetVocabulary).
static FUMSLVocabulary MakeVocabulary()
{
	// The vector types, spelled like the scalar types of Keywords followed by their number of components.
	static const TCHAR* const VectorTypes[] =
	{
		TEXT("bool1"), TEXT("bool2"), TEXT("bool3"), TEXT("bool4"),
		TEXT("int1"), TEXT("int2"), TEXT("int3"), TEXT("int4"),
		TEXT("float1"), TEXT("float2"), TEXT("float3"), TEXT("float4"),
		TEXT("double1"), TEXT("double2"), TEXT("double3"), TEXT("double4"),
	};

	FUMSLVocabulary Vocabulary;
	for (const FKeyword& Keyword : Keywords)
	{
		Vocabulary.Keywords.Add(Keyword.Spelling);
	}
	for (const TCHAR* VectorType : VectorTypes)
	{
		Vocabulary.Keywords.Add(VectorType);
	}

	// The pins read like keywords, though they are names of the language (see FPinsSymbol).
	Vocabulary.Keywords.Append({ TEXT("in"), TEXT("out") });

	// The names of the symbols live in the builtins, which never change once built.
	VisitSymbols(FUMSLBuiltins::Get().GetScope(), [&Vocabulary](const FSymbol& Symbol)
	{
		if (const FTypeSymbol* Type = Symbol.As<FTypeSymbol>())
		{
			if (Type->AsType<FObjectTypeSymbol>() && IsObjectType(Type->Type.MIRType))
			{
				Vocabulary.ObjectTypes.Add(Symbol.Name);
			}
			return;
		}
		const bool bIsNew = !Vocabulary.BuiltinNames.ContainsByPredicate([&Symbol](FStringView Name) { return Name.Equals(Symbol.Name, ESearchCase::CaseSensitive); });
		if (Symbol.As<FFunctionSymbol>() && bIsNew)
		{
			Vocabulary.BuiltinNames.Add(Symbol.Name);
		}
	});

	for (TArray<FStringView>* Names : { &Vocabulary.Keywords, &Vocabulary.ObjectTypes, &Vocabulary.BuiltinNames })
	{
		Names->Sort([](FStringView A, FStringView B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
	}
	return Vocabulary;
}

} // namespace UE::UMSL::Private

const FUMSLVocabulary& FUMSLCompiler::GetVocabulary()
{
	static const FUMSLVocabulary Vocabulary = UE::UMSL::Private::MakeVocabulary();
	return Vocabulary;
}

namespace UE::UMSL::Private
{

static bool IsNameChar(TCHAR Char)
{
	return FChar::IsAlnum(Char) || Char == TEXT('_');
}

// The spelling of the type a function returns, empty when it depends on the arguments.
static FString GetReturnTypeName(const FUMSLFunction& Function)
{
	const FUMSLFunctionSignature& Signature = *Function.Signature;
	if (!Signature.ReturnTypeName.IsEmpty())
	{
		return FString(Signature.ReturnTypeName);
	}
	return Signature.ReturnType.IsAny() ? FString() : SpellType(Signature.ReturnType);
}

// The completion of Symbol, a symbol of the language.
static FUMSLCompletion MakeCompletion(const FSymbol& Symbol)
{
	FUMSLCompletion Completion{ .Name = FString(Symbol.Name) };
	const FString QualifiedName = GetQualifiedName(Symbol);
	if (const FFunctionSymbol* Function = Symbol.As<FFunctionSymbol>())
	{
		Completion.Declaration = SpellFunction(*Function->Function, QualifiedName);
		Completion.TypeName = GetReturnTypeName(*Function->Function);
	}
	else if (const FTypeSymbol* Type = Symbol.As<FTypeSymbol>())
	{
		const FUMSLEnum* Enum = Type->Type.Enum;
		Completion.Declaration = Enum
			? FString::Printf(TEXT("enum %s { %s }"), *QualifiedName, *Enum->JoinValueNames())
			: FString::Printf(TEXT("struct %s"), *QualifiedName);
	}
	else if (const FEnumValueSymbol* Value = Symbol.As<FEnumValueSymbol>())
	{
		Completion.Declaration = QualifiedName;
	}
	else if (Symbol.As<FNamespaceSymbol>())
	{
		Completion.Declaration = FString::Printf(TEXT("namespace %s"), *QualifiedName);
	}
	return Completion;
}

// The token of "::", as CharToken("::") packs it.
static constexpr int32 ScopeToken = (int32(':') << 8) | int32(':');

// A token of the code, and where it starts.
struct FCodeToken
{
	int32 Id;
	FStringView Str;
	int32 Start;
};

// What the code declares before the cursor, as far as its tokens tell: its structs and enums, with their attributes or
// values, and its functions and variables in scope at the cursor, the nearest declaration of a name hiding the others.
// A variable declared auto keeps its initializer, which gives its type.
struct FCodeOutline
{
	struct FType
	{
		FUMSLCompletion Completion;
		bool bEnum = false;

		// The attributes of a struct, or the values of an enum.
		TArray<FUMSLCompletion> Members;
	};

	TArray<FType> Types;

	// The functions, of the type they return, and the variables.
	TArray<FUMSLCompletion> Names;

	// The initializers of the variables declared auto, by name.
	TMap<FString, FString> AutoInitializers;

	const FType* FindType(FStringView Name) const
	{
		return Types.FindByPredicate([Name](const FType& Type) { return Name.Equals(Type.Completion.Name, ESearchCase::CaseSensitive); });
	}

	const FUMSLCompletion* FindName(FStringView Name) const
	{
		return Names.FindByPredicate([Name](const FUMSLCompletion& Completion) { return Name.Equals(Completion.Name, ESearchCase::CaseSensitive); });
	}
};

// The line of Code that holds Offset, without its indentation.
static FString GetLine(FStringView Code, int32 Offset)
{
	int32 Start = Offset;
	while (Start > 0 && Code[Start - 1] != TEXT('\n'))
	{
		--Start;
	}
	int32 End = Offset;
	while (End < Code.Len() && Code[End] != TEXT('\n') && Code[End] != TEXT('\r'))
	{
		++End;
	}
	return FString(Code.Mid(Start, End - Start).TrimStartAndEnd());
}

// Reads the type spelled at Tokens[Index], e.g. "float3", "auto" or "UE::FSceneTexture", after an optional const, and
// moves Index past it. Returns false if there is none.
static bool ReadTypeName(TConstArrayView<FCodeToken> Tokens, int32& Index, FString& OutTypeName)
{
	int32 Next = Index;
	if (Next < Tokens.Num() && Tokens[Next].Id == TK_const)
	{
		++Next;
	}
	if (Next >= Tokens.Num())
	{
		return false;
	}
	const int32 Id = Tokens[Next].Id;
	if (Id == TK_bool || Id == TK_int || Id == TK_float || Id == TK_double || Id == TK_auto)
	{
		OutTypeName = FString(Tokens[Next].Str);
		Index = Next + 1;
		return true;
	}
	if (Id != TK_Identifier)
	{
		return false;
	}
	OutTypeName = FString(Tokens[Next].Str);
	++Next;
	while (Next + 1 < Tokens.Num() && Tokens[Next].Id == ScopeToken && Tokens[Next + 1].Id == TK_Identifier)
	{
		OutTypeName.Appendf(TEXT("::%.*s"), Tokens[Next + 1].Str.Len(), Tokens[Next + 1].Str.GetData());
		Next += 2;
	}
	Index = Next;
	return true;
}

static FCodeOutline ScanOutline(FStringView Code, int32 Offset)
{
	TArray<FCodeToken> Tokens;
	{
		FTokenLexer Lexer{ Code };
		Lexer.Setup();
		while (!Lexer.IsAtEnd())
		{
			const int32 Start = UE_PTRDIFF_TO_INT32(Lexer.LookaheadStr.GetData() - Code.GetData());
			if (Start >= Offset)
			{
				break;
			}
			Tokens.Add({ Lexer.LookaheadId, Lexer.LookaheadStr, Start });
			Lexer.Scan();
		}
	}

	FCodeOutline Outline;
	auto MakeDeclared = [Code](FStringView Name, int32 Start, FString TypeName)
	{
		FUMSLCompletion Completion{ .Name = FString(Name), .TypeName = MoveTemp(TypeName) };
		Completion.Declaration = GetLine(Code, Start);
		return Completion;
	};
	// The functions and variables, in the order the code declares them. A declaration in parentheses, e.g. a parameter
	// or the index of a loop, belongs to the block after them. A block that closes ends its declarations.
	struct FDeclaration
	{
		FUMSLCompletion Completion;
		FString AutoInitializer;
		int32 Depth = 0;
		bool bInScope = true;
	};
	TArray<FDeclaration> Declarations;
	int32 BlockDepth = 0;
	int32 ParenthesisDepth = 0;

	for (int32 Index = 0; Index < Tokens.Num(); ++Index)
	{
		const FCodeToken& Token = Tokens[Index];
		ParenthesisDepth = FMath::Max(0, ParenthesisDepth + (Token.Id == '(' ? 1 : Token.Id == ')' ? -1 : 0));
		if (Token.Id == '{')
		{
			++BlockDepth;
		}
		else if (Token.Id == '}')
		{
			BlockDepth = FMath::Max(0, BlockDepth - 1);
			for (FDeclaration& Declaration : Declarations)
			{
				Declaration.bInScope &= Declaration.Depth <= BlockDepth;
			}
		}

		// "struct Name { Type Attribute; ... }" and "enum Name [: Type] { Value [= Constant], ... }".
		if ((Token.Id == TK_struct || Token.Id == TK_enum) && Index + 1 < Tokens.Num() && Tokens[Index + 1].Id == TK_Identifier)
		{
			FCodeOutline::FType& Type = Outline.Types.AddDefaulted_GetRef();
			Type.bEnum = Token.Id == TK_enum;
			Type.Completion = MakeDeclared(Tokens[Index + 1].Str, Tokens[Index + 1].Start, FString());
			int32 Body = Index + 2;
			while (Body < Tokens.Num() && Tokens[Body].Id != '{' && Tokens[Body].Id != ';')
			{
				++Body;
			}
			int32 Member = Body + 1;
			int32 Depth = 1;
			for (; Member < Tokens.Num() && Depth > 0; ++Member)
			{
				const int32 Id = Tokens[Member].Id;
				Depth += Id == '{' ? 1 : Id == '}' ? -1 : 0;
				if (Depth != 1)
				{
					continue;
				}
				const bool bStartsMember = Tokens[Member - 1].Id == '{' || Tokens[Member - 1].Id == ',' || Tokens[Member - 1].Id == ';';
				if (Type.bEnum && Id == TK_Identifier && bStartsMember)
				{
					FUMSLCompletion Value = MakeDeclared(Tokens[Member].Str, Tokens[Member].Start, FString());
					Value.Declaration = FString::Printf(TEXT("%s::%.*s"), *Type.Completion.Name, Tokens[Member].Str.Len(), Tokens[Member].Str.GetData());
					Type.Members.Add(MoveTemp(Value));
				}
				int32 Next = Member;
				FString AttributeType;
				if (!Type.bEnum && bStartsMember && ReadTypeName(Tokens, Next, AttributeType) && Next < Tokens.Num() && Tokens[Next].Id == TK_Identifier)
				{
					Type.Members.Add(MakeDeclared(Tokens[Next].Str, Tokens[Next].Start, MoveTemp(AttributeType)));
					Member = Next;
				}
			}
			Index = Member - 1;
			continue;
		}

		// "Type Name" followed by '(' declares a function, and followed by '=', ';', ',', ')' or ':' a variable, e.g. a
		// local, a parameter or the index of a loop.
		int32 Next = Index;
		FString TypeName;
		const bool bStartsDeclaration = Index == 0 || Tokens[Index - 1].Id != '.';
		if (!bStartsDeclaration || !ReadTypeName(Tokens, Next, TypeName) || Next >= Tokens.Num() || Tokens[Next].Id != TK_Identifier)
		{
			continue;
		}
		const FCodeToken& Name = Tokens[Next];
		const int32 After = Next + 1 < Tokens.Num() ? Tokens[Next + 1].Id : TK_EndOfSource;
		const bool bIsFunction = After == '(';
		const bool bIsVariable = After == '=' || After == ';' || After == ',' || After == ')' || After == ':' || After == TK_EndOfSource;
		if (!bIsFunction && !bIsVariable)
		{
			continue;
		}
		FDeclaration& Declaration = Declarations.AddDefaulted_GetRef();
		Declaration.Depth = BlockDepth + (ParenthesisDepth > 0 ? 1 : 0);
		if (TypeName == TEXT("auto") && After == '=')
		{
			// The initializer, up to the end of the statement.
			int32 End = Next + 2;
			while (End < Tokens.Num() && Tokens[End].Id != ';')
			{
				++End;
			}
			const int32 InitializerStart = Next + 2 < Tokens.Num() ? Tokens[Next + 2].Start : Code.Len();
			const int32 InitializerEnd = End < Tokens.Num() ? Tokens[End].Start : Offset;
			Declaration.AutoInitializer = FString(Code.Mid(InitializerStart, InitializerEnd - InitializerStart));
			TypeName.Reset();
		}
		Declaration.Completion = MakeDeclared(Name.Str, Name.Start, MoveTemp(TypeName));
		Index = Next;
	}

	// The nearest declaration in scope of each name.
	for (int32 Index = Declarations.Num() - 1; Index >= 0; --Index)
	{
		FDeclaration& Declaration = Declarations[Index];
		if (!Declaration.bInScope || Outline.FindName(Declaration.Completion.Name))
		{
			continue;
		}
		if (!Declaration.AutoInitializer.IsEmpty())
		{
			Outline.AutoInitializers.Add(Declaration.Completion.Name, MoveTemp(Declaration.AutoInitializer));
		}
		Outline.Names.Add(MoveTemp(Declaration.Completion));
	}
	return Outline;
}

// What a path of the code names, e.g. UE::ESpace, Albedo or Ground.BaseColor: a namespace or a type, or a value of a type.
struct FPathTarget
{
	// The builtin namespace or type the path names.
	const FSymbol* Symbol = nullptr;

	// The type the code declares that the path names.
	const FCodeOutline::FType* CodeType = nullptr;

	// The type of the value the path names, spelled like the code spells it; empty when the path names no value, or one
	// of an unknown type.
	FString ValueTypeName;

	// The type only the host knows that the path names.
	const FUMSLCompletionType* HostType = nullptr;

	// What the host knows of the value the path names (see FUMSLCompletion::Members and SampleTypeName).
	TConstArrayView<FUMSLCompletion> Members;
	FString SampleTypeName;
};

// Finds what completes names in Code before Offset: the outline of the code, the names the host declares, and the
// builtins. Resolves paths and lists the members of what they name.
class FCompletionResolver
{
public:
	FCompletionResolver(FStringView InCode, int32 Offset, const FUMSLCompletionHost& InHost)
		: Outline(ScanOutline(InCode, Offset))
		, Host(InHost)
		, Builtins(FUMSLBuiltins::Get())
	{
	}

	// What the path Path names, e.g. "UE::ESpace" or "Ground.Normal".
	FPathTarget Resolve(FStringView Path, int32 Depth = 0) const
	{
		FPathTarget Target;
		if (Depth > 8)
		{
			return Target;
		}

		int32 Position = 0;
		bool bFirst = true;
		bool bIsValue = false;
		while (Position < Path.Len())
		{
			// The separator, then the name and any call or index after it. Anything else, e.g. an operator, isn't a path.
			bool bDot = false;
			if (!bFirst)
			{
				bDot = Path[Position] == TEXT('.');
				const bool bScope = Path.Mid(Position).StartsWith(TEXT("::"));
				if (!bDot && !bScope)
				{
					return {};
				}
				Position += bDot ? 1 : 2;
			}
			const int32 NameStart = Position;
			while (Position < Path.Len() && IsNameChar(Path[Position]))
			{
				++Position;
			}
			const FStringView Name = Path.Mid(NameStart, Position - NameStart);
			bool bCalled = false;
			bool bIndexed = false;
			while (Position < Path.Len() && (Path[Position] == TEXT('(') || Path[Position] == TEXT('[')))
			{
				const TCHAR Open = Path[Position];
				const TCHAR Close = Open == TEXT('(') ? TEXT(')') : TEXT(']');
				(Open == TEXT('(') ? bCalled : bIndexed) = true;
				int32 Nesting = 0;
				do
				{
					Nesting += Path[Position] == Open ? 1 : Path[Position] == Close ? -1 : 0;
					++Position;
				}
				while (Position < Path.Len() && Nesting > 0);
			}

			if (bFirst)
			{
				// A name followed by "::" names a type or a namespace, even if a value has the same name.
				Target = ResolveFirst(Name, Depth, Path.Mid(Position).StartsWith(TEXT("::")));
			}
			else if (bDot)
			{
				Target = ResolveMember(Target, Name);
			}
			else
			{
				Target = ResolveStatic(Target, Name);
			}
			if (bIndexed)
			{
				// Only the textures of a collection are indexed.
				Target = FPathTarget{ .ValueTypeName = Target.ValueTypeName == TEXT("TextureCollection") ? FString(TEXT("Texture2D")) : FString() };
			}
			bFirst = false;
		}
		return Target;
	}

	// The members of Target, after a '.' if bDot, else after "::".
	void AddMembers(const FPathTarget& Target, bool bDot, TFunctionRef<void(FUMSLCompletion&&)> Add) const
	{
		if (!bDot)
		{
			if (Target.Symbol && Target.Symbol->Members)
			{
				for (const TPair<FStringView, FSymbol*>& Pair : Target.Symbol->Members->Symbols)
				{
					Add(MakeCompletion(*Pair.Value));
				}
			}
			if (Target.CodeType && Target.CodeType->bEnum)
			{
				for (const FUMSLCompletion& Value : Target.CodeType->Members)
				{
					Add(FUMSLCompletion(Value));
				}
			}
			if (Target.HostType && Target.HostType->bEnum)
			{
				for (const FUMSLCompletion& Value : Target.HostType->Members)
				{
					Add(FUMSLCompletion(Value));
				}
			}
			return;
		}

		for (const FUMSLCompletion& Member : Target.Members)
		{
			Add(FUMSLCompletion(Member));
		}
		if (const FUMSLCompletionType* HostType = FindHostType(Target.ValueTypeName); HostType && !HostType->bEnum)
		{
			for (const FUMSLCompletion& Attribute : HostType->Members)
			{
				Add(FUMSLCompletion(Attribute));
			}
		}

		const FCodeOutline::FType* CodeType = nullptr;
		const FTypeSymbol* Type = nullptr;
		FindType(Target.ValueTypeName, CodeType, Type);
		if (CodeType && !CodeType->bEnum)
		{
			for (const FUMSLCompletion& Attribute : CodeType->Members)
			{
				Add(FUMSLCompletion(Attribute));
			}
		}
		if (const FObjectTypeSymbol* Object = Type ? Type->AsType<FObjectTypeSymbol>() : nullptr)
		{
			for (const FUMSLFunction& Method : Object->Methods)
			{
				Add({ .Name = FString(Method.Name), .Declaration = SpellFunction(Method), .TypeName = GetReturnTypeName(Method) });
			}
		}
		if (const FStructTypeSymbol* Struct = Type ? Type->AsType<FStructTypeSymbol>() : nullptr)
		{
			for (const MIR::FAggregateAttribute& Attribute : Struct->GetAggregate().Attributes)
			{
				const FString TypeName = SpellType(FUMSLType{ Attribute.Type });
				Add({ .Name = Attribute.Name.ToString(), .Declaration = FString::Printf(TEXT("%s %s"), *TypeName, *Attribute.Name.ToString()), .TypeName = TypeName });
			}
		}
		if (const UMaterialAggregate* Aggregate = FindHostAggregate(Target.ValueTypeName))
		{
			for (const FMaterialAggregateAttribute& Attribute : Aggregate->Attributes)
			{
				// An attribute of another aggregate is spelled by its name, which the code spells with an F.
				const FString TypeName = Attribute.Aggregate ? FUMSLCompiler::GetAggregateTypeName(Attribute.Aggregate->GetFName()) : GetAttributeTypeSpelling(Attribute);
				Add({ .Name = Attribute.Name.ToString(), .Declaration = FString::Printf(TEXT("%s %s"), *TypeName, *Attribute.Name.ToString()), .TypeName = TypeName });
			}
		}
	}

	// The names an unqualified name completes to.
	void AddNames(TFunctionRef<void(FUMSLCompletion&&)> Add) const
	{
		for (const FUMSLCompletion& HostValue : Host.Values)
		{
			Add(FUMSLCompletion(HostValue));
		}
		for (const FUMSLCompletionType& HostType : Host.Types)
		{
			Add(FUMSLCompletion(HostType.Completion));
		}
		for (const FUMSLCompletion& Name : Outline.Names)
		{
			Add(FUMSLCompletion(Name));
		}
		for (const FCodeOutline::FType& Type : Outline.Types)
		{
			Add(FUMSLCompletion(Type.Completion));
		}
		for (const UMaterialAggregate* Aggregate : Host.Aggregates)
		{
			const FString TypeName = FUMSLCompiler::GetAggregateTypeName(Aggregate->GetFName());
			Add({ .Name = TypeName, .Declaration = FString::Printf(TEXT("struct %s"), *TypeName) });
		}
		for (FStringView Keyword : FUMSLCompiler::GetVocabulary().Keywords)
		{
			Add({ .Name = FString(Keyword), .Declaration = TEXT("keyword") });
		}
		for (const TPair<FStringView, FSymbol*>& Pair : Builtins.GetScope().Symbols)
		{
			Add(MakeCompletion(*Pair.Value));
		}
	}

private:
	// The value or type the first name of a path names: a name the host or the code declares, or a builtin. A type or a
	// namespace if bScope.
	FPathTarget ResolveFirst(FStringView Name, int32 Depth, bool bScope) const
	{
		if (bScope)
		{
			if (const FUMSLCompletionType* HostType = FindHostType(Name))
			{
				return { .HostType = HostType };
			}
			if (const FCodeOutline::FType* CodeType = Outline.FindType(Name))
			{
				return { .CodeType = CodeType };
			}
			return FromSymbol(Builtins.GetScope().Find(Name));
		}

		const FUMSLCompletion* HostValue = Host.Values.FindByPredicate([Name](const FUMSLCompletion& Value) { return Name.Equals(Value.Name, ESearchCase::CaseSensitive); });
		if (HostValue)
		{
			return { .ValueTypeName = HostValue->TypeName, .Members = HostValue->Members, .SampleTypeName = HostValue->SampleTypeName };
		}
		if (const FUMSLCompletionType* HostType = FindHostType(Name))
		{
			return { .HostType = HostType };
		}
		if (const FUMSLCompletion* Declared = Outline.FindName(Name))
		{
			const FString* Initializer = Outline.AutoInitializers.Find(FString(Name));
			return { .ValueTypeName = Initializer ? Resolve(Initializer->TrimStartAndEnd(), Depth + 1).ValueTypeName : Declared->TypeName };
		}
		if (const FCodeOutline::FType* CodeType = Outline.FindType(Name))
		{
			return { .CodeType = CodeType };
		}
		return FromSymbol(Builtins.GetScope().Find(Name));
	}

	// What "Name" names in the namespace or type Target names.
	FPathTarget ResolveStatic(const FPathTarget& Target, FStringView Name) const
	{
		if (Target.CodeType && Target.CodeType->bEnum)
		{
			return { .ValueTypeName = Target.CodeType->Completion.Name };
		}
		if (Target.HostType && Target.HostType->bEnum)
		{
			return { .ValueTypeName = Target.HostType->Completion.Name };
		}
		return FromSymbol(Target.Symbol && Target.Symbol->Members ? Target.Symbol->Members->Find(Name) : nullptr);
	}

	// What ".Name" names on a value of Target. The Sample methods of a value the host declares may return a type only
	// the host knows.
	FPathTarget ResolveMember(const FPathTarget& Target, FStringView Name) const
	{
		FPathTarget Member;
		AddMembers(Target, true, [&Member, Name](FUMSLCompletion&& Completion)
		{
			if (Member.ValueTypeName.IsEmpty() && Name.Equals(Completion.Name, ESearchCase::CaseSensitive))
			{
				Member.ValueTypeName = MoveTemp(Completion.TypeName);
			}
		});
		if (!Target.SampleTypeName.IsEmpty() && Name.StartsWith(TEXT("Sample"), ESearchCase::CaseSensitive))
		{
			Member.ValueTypeName = Target.SampleTypeName;
		}
		return Member;
	}

	static FPathTarget FromSymbol(const FSymbol* Symbol)
	{
		if (!Symbol)
		{
			return {};
		}
		if (const FFunctionSymbol* Function = Symbol->As<FFunctionSymbol>())
		{
			return { .ValueTypeName = GetReturnTypeName(*Function->Function) };
		}
		if (const FEnumValueSymbol* Value = Symbol->As<FEnumValueSymbol>())
		{
			return { .ValueTypeName = GetQualifiedName(*Symbol->Outer->Owner) };
		}
		return { .Symbol = Symbol };
	}

	// The type spelled TypeName: one the code declares, or a builtin.
	void FindType(const FString& TypeName, const FCodeOutline::FType*& OutCodeType, const FTypeSymbol*& OutType) const
	{
		OutCodeType = TypeName.IsEmpty() ? nullptr : Outline.FindType(TypeName);
		const FSymbol* Symbol = TypeName.IsEmpty() || OutCodeType ? nullptr : Builtins.FindQualifiedSymbol(TypeName);
		OutType = Symbol ? Symbol->As<FTypeSymbol>() : nullptr;
	}

	FCodeOutline Outline;
	// The type only the host knows named TypeName, if any.
	const FUMSLCompletionType* FindHostType(FStringView TypeName) const
	{
		return Host.Types.FindByPredicate([TypeName](const FUMSLCompletionType& Type) { return TypeName.Equals(Type.Completion.Name, ESearchCase::CaseSensitive); });
	}

	// The aggregate the host declares that the code spells TypeName, e.g. FMaterialAttributes, if any.
	const UMaterialAggregate* FindHostAggregate(const FString& TypeName) const
	{
		for (const UMaterialAggregate* Aggregate : Host.Aggregates)
		{
			if (TypeName.Equals(FUMSLCompiler::GetAggregateTypeName(Aggregate->GetFName()), ESearchCase::CaseSensitive))
			{
				return Aggregate;
			}
		}
		return nullptr;
	}

	const FUMSLCompletionHost& Host;
	const FUMSLBuiltins& Builtins;
};

} // namespace UE::UMSL::Private

TArray<FUMSLCompletion> FUMSLCompiler::GetCompletions(FStringView Code, int32 Offset, const FUMSLCompletionHost& Host, int32& OutPrefixStart)
{
	using namespace UE::UMSL::Private;

	Offset = FMath::Clamp(Offset, 0, Code.Len());
	int32 PrefixStart = Offset;
	while (PrefixStart > 0 && IsNameChar(Code[PrefixStart - 1]))
	{
		--PrefixStart;
	}
	OutPrefixStart = PrefixStart;
	const FStringView Prefix = Code.Mid(PrefixStart, Offset - PrefixStart);

	// A name completes the prefix if it starts with it, in any case, and is longer. Every name starts with an empty prefix,
	// which FString::StartsWith denies.
	TArray<FUMSLCompletion> Completions;
	auto Add = [&Completions, Prefix](FUMSLCompletion&& Completion)
	{
		const bool bStartsWithPrefix = Prefix.IsEmpty() || Completion.Name.StartsWith(Prefix, ESearchCase::IgnoreCase);
		const bool bCompletes = Completion.Name.Len() > Prefix.Len() && bStartsWithPrefix;
		const bool bListed = Completions.ContainsByPredicate([&Completion](const FUMSLCompletion& Listed) { return Listed.Name.Equals(Completion.Name, ESearchCase::CaseSensitive); });
		if (bCompletes && !bListed)
		{
			Completions.Add(MoveTemp(Completion));
		}
	};

	// The path before a '.' or "::", e.g. "UE::ESpace" or "Ground.Normal", read back to its start: names separated by '.'
	// or "::", each maybe followed by a call or an index.
	const bool bDot = PrefixStart >= 1 && Code[PrefixStart - 1] == TEXT('.');
	const bool bScope = PrefixStart >= 2 && Code[PrefixStart - 1] == TEXT(':') && Code[PrefixStart - 2] == TEXT(':');
	const FCompletionResolver Resolver(Code, PrefixStart, Host);
	if (!bDot && !bScope)
	{
		Resolver.AddNames(Add);
	}
	else
	{
		const int32 PathEnd = PrefixStart - (bDot ? 1 : 2);
		int32 PathStart = PathEnd;
		for (;;)
		{
			// Calls and indices, then a name.
			while (PathStart > 0 && (Code[PathStart - 1] == TEXT(')') || Code[PathStart - 1] == TEXT(']')))
			{
				const TCHAR Close = Code[PathStart - 1];
				const TCHAR Open = Close == TEXT(')') ? TEXT('(') : TEXT('[');
				int32 Nesting = 0;
				do
				{
					--PathStart;
					Nesting += Code[PathStart] == Close ? 1 : Code[PathStart] == Open ? -1 : 0;
				}
				while (PathStart > 0 && Nesting > 0);
			}
			const int32 NameEnd = PathStart;
			while (PathStart > 0 && IsNameChar(Code[PathStart - 1]))
			{
				--PathStart;
			}
			if (PathStart == NameEnd)
			{
				break;
			}
			if (PathStart >= 1 && Code[PathStart - 1] == TEXT('.'))
			{
				--PathStart;
			}
			else if (PathStart >= 2 && Code[PathStart - 1] == TEXT(':') && Code[PathStart - 2] == TEXT(':'))
			{
				PathStart -= 2;
			}
			else
			{
				break;
			}
		}
		if (PathStart < PathEnd && IsNameChar(Code[PathStart]))
		{
			Resolver.AddMembers(Resolver.Resolve(Code.Mid(PathStart, PathEnd - PathStart)), bDot, Add);
		}
	}

	Completions.Sort([](const FUMSLCompletion& A, const FUMSLCompletion& B) { return A.Name.Compare(B.Name, ESearchCase::IgnoreCase) < 0; });
	return Completions;
}

#endif // WITH_EDITOR
