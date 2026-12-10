// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "MIR/MIREmitter.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"

class FMaterialEmitter;
class UMaterialAggregate;

// An enum of UMSL code, e.g. ESpace with ESpace::Tangent: a scalar type whose values are named (see UMSLCompiler.cpp).
struct FUMSLEnum;

// A type of UMSL code: a MIR type, and the enum of the values of an enum type. Every MIR type is one. An enum is a scalar
// MIR type whose values are named, and two enums of the same scalar type are different types. Void stands for any type,
// e.g. the one of an 'auto' local. A string, e.g. "Blurred", is a constant of the MIR string type, read while the code is
// compiled.
struct FUMSLType
{
	MIR::FType MIRType = MIR::FType::MakeVoid();
	const FUMSLEnum* Enum = nullptr;

	FUMSLType() = default;

	// Implicit, as every MIR type is a UMSL type.
	FUMSLType(MIR::FType InMIRType) : MIRType(InMIRType) {}

	// The type of the values of InEnum.
	static FUMSLType OfEnum(const FUMSLEnum& InEnum);

	// The type of the strings.
	static FUMSLType String() { return FUMSLType{ MIR::FType::MakeString() }; }

	// Whether it stands for any type.
	bool IsAny() const { return MIRType.IsVoid(); }

	// How the code spells it, e.g. "float3", "ESpace", "Texture2D" or "string", or "auto" for any type.
	UMSL_API FString GetSpelling() const;

	bool operator==(const FUMSLType& Other) const { return MIRType == Other.MIRType && Enum == Other.Enum; }
};

// A value the host of the code declares, which the code reads by name, e.g. an input or a parameter of a UMSL
// expression (see FUMSLCompiler::DeclareValue). An object, e.g. a material cache tag, is a value of its object type, whose
// methods the code calls, e.g. Surface.Sample(UV).
struct FUMSLHostValue
{
	FString Name;

	// The noun, with its article, errors name it by, e.g. "an input".
	FString KindNoun;

	// The type the code reads it as: an enum of the code its value converts to (see FUMSLCompiler::DeclareEnum), or any for
	// the type of its value.
	FUMSLType Type;

	// Emits its value, null if it has none (e.g. an unconnected input), the first time the code reads it. The compiler
	// keeps it for the next reads.
	TFunction<MIR::FValueRef(FMaterialEmitter& Em)> Read;

	// The names of its components the code reads like a swizzle, e.g. Color.Hue for Color.r, of the samples of a texture;
	// empty for none. A value has four components at most.
	TArray<FString, TFixedAllocator<4>> Channels;

	// Why the code can't read it, reported where it does; empty if it can.
	FString Error;
};

// The names UMSL code can use, for the code editor.
struct FUMSLVocabulary
{
	// The keywords and the names of the primitive types, e.g. "for" or "float3".
	TArray<FStringView> Keywords;

	// The names of the object types, without their namespace, e.g. "Texture2D" or "FSceneTexture".
	TArray<FStringView> ObjectTypes;

	// The names of the functions, values and external declarations, without their namespace or duplicates, e.g. "pow",
	// "Fresnel" or "GameTime".
	TArray<FStringView> BuiltinNames;
};

// A name that completes the one the user is typing in the code editor (see FUMSLCompiler::GetCompletions).
struct FUMSLCompletion
{
	FString Name;

	// How the name is declared, e.g. "float3 UE::BlackBody(float temperature)" or "enum UE::ESpace { Tangent, ... }",
	// or the line of the code that first uses it.
	FString Declaration;

	// The type of the value it names, spelled like the code spells it, e.g. "float3" or "UE::FSceneTexture", which lists
	// its members after a '.'. Empty for a name that isn't a value, or a value of an unknown type.
	FString TypeName;

	// The members of a value the host declares, listed after a '.' with those of its type, e.g. the parameters of a
	// parameter collection, or the channel names of a vector.
	TArray<FUMSLCompletion> Members;

	// The type the Sample methods of a value the host declares return, e.g. the attributes of a material cache tag, or
	// the channel names of a texture. Empty if they return the type their method declares.
	FString SampleTypeName;
};

// A type only the host of the code knows, for completions, e.g. the enum of an enumeration parameter, or what a sample of
// a material cache tag returns.
struct FUMSLCompletionType
{
	// Its name and declaration.
	FUMSLCompletion Completion;

	// Whether it is an enum, whose values follow "::", rather than a struct, whose attributes follow '.'.
	bool bEnum = false;

	// Its values or attributes.
	TArray<FUMSLCompletion> Members;
};

// What the host of the code declares, for completions (see FUMSLCompiler::GetCompletions).
struct FUMSLCompletionHost
{
	// The values the code reads by name, e.g. the inputs and parameters of an expression.
	TArray<FUMSLCompletion> Values;

	// The types the values may be of.
	TArray<FUMSLCompletionType> Types;

	// The aggregates the host declares (see FUMSLCompiler::DeclareAggregate), e.g. the material attributes.
	TArray<const UMaterialAggregate*> Aggregates;
};

// Compiler of UMSL (Unreal Material Shading Language) code to MIR: a recursive descent parser emitting MIR as it parses.
// The host of the code declares what it provides before Run(): its values, inputs and outputs, and its types.
class FUMSLCompiler
{
public:
	UMSL_API FUMSLCompiler(FMaterialEmitter& Em, FStringView Code);
	UMSL_API ~FUMSLCompiler();

	// Declares the value of the host Value, which the code reads by name, unless one of its name was declared before.
	// Locals may not shadow it. Call before Run().
	UMSL_API void DeclareValue(FUMSLHostValue Value);

	// Declares the Num inputs the code reads as in[Index], whose value ReadIndexed emits, null if it has none, the first time
	// the code reads it. None by default. Call before Run().
	UMSL_API void DeclareInputs(int32 Num, TFunction<MIR::FValueRef(FMaterialEmitter& Em, int32 Index)> ReadIndexed);

	// Declares the Num outputs the code assigns, at least one: out[i], or out alone when there is a single one, the
	// default. Call before Run().
	UMSL_API void DeclareOutputs(int32 Num);

	// Makes Aggregate a type of the code, named by GetAggregateTypeName (e.g. FMaterialAttributes): locals can be
	// declared of it and constructed with braces, and its attributes accessed with dots. Call before Run().
	UMSL_API void DeclareAggregate(const MIR::FAggregate* Aggregate);

	// Makes the enum Name of float Values a type of the code, e.g. EWeather with EWeather::Rain, and returns it: the code
	// compares with its values the host values read as it (see FUMSLHostValue::Type). Values isn't empty, like the values
	// of an enum the code declares. Call before Run().
	UMSL_API FUMSLType DeclareEnum(const FString& Name, TConstArrayView<TPair<FString, double>> Values);

	// The type name the code uses for an aggregate: its name with an F prefix, e.g. FMaterialAttributes.
	UMSL_API static FString GetAggregateTypeName(FName AggregateName);

	// Parses the code and emits its MIR. Every output is then assigned: the first one takes the value of the last
	// statement, if an expression, when the code doesn't assign it, and another one left unassigned is an error. Returns
	// false if an error was reported.
	UMSL_API bool Run();

	// The first error reported, as a poison value to flow to the outputs. Null if none.
	UMSL_API MIR::FValueRef GetError() const;

	// Values of the 'out' slots after Run() succeeded.
	UMSL_API TConstArrayView<MIR::FValueRef> GetOutputs() const;

	// Value of the last statement parsed, if it was an expression.
	UMSL_API MIR::FValueRef GetLastValue() const;

	// Reports an error located at the current token.
	template <typename... TArgs>
	void Errorf(UE::Core::TCheckedFormatString<FString::FmtCharType, TArgs...> Format, TArgs... Args)
	{
		ReportError(FString::Printf(Format, Args...));
	}

	// Whether Name is reserved by the language: a keyword, a type name, a builtin or an external declaration.
	UMSL_API static bool IsReservedName(FStringView Name);

	// Whether Name is spelled like an identifier: letters, digits and underscores, not starting with a digit, and nothing
	// else, e.g. no space. A keyword is spelled like one too: see IsReservedName for the names the code can't declare.
	UMSL_API static bool IsIdentifier(FStringView Name);

	// Whether Name spells a swizzle, e.g. xy or rgb: the code reads a member of a vector so named as its components.
	UMSL_API static bool IsSwizzle(FStringView Name);

	// Finds where the error Message, as the compiler reports it, is located in the code, e.g. line 3 and column 17 of
	// "at 3:17: Unknown identifier 'Colour'."; Message may be within a longer text, e.g. prefixed by who reports it. An error
	// in a function is located in its body, after the calls it comes from. Returns false if Message isn't located.
	UMSL_API static bool TryGetErrorLocation(FStringView Message, int32& OutLine, int32& OutColumn);

	// Returns every name the language defines, sorted, generated once from the tables the compiler resolves names with.
	UMSL_API static const FUMSLVocabulary& GetVocabulary();

	// Returns the names that complete the name being typed before Offset in Code, for the code editor, sorted.
	// After a '.' or "::", they are the members of what the path before it names, e.g. "UE::ESpace::", "Albedo.",
	// "Layer.Top." or "Landscape.SampleWorld().": a namespace or a type after "::", a value of a type after '.'. Otherwise
	// they are the names in scope: the ones the host declares, the ones the code declares before Offset, the keywords and
	// the builtins. OutPrefixStart is where the typed name starts.
	UMSL_API static TArray<FUMSLCompletion> GetCompletions(FStringView Code, int32 Offset, const FUMSLCompletionHost& Host, int32& OutPrefixStart);

private:
	UMSL_API void ReportError(const FString& Message);

	struct FImpl;
	TUniquePtr<FImpl> Impl;
};

#endif // WITH_EDITOR
