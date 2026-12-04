// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/TypeQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8StringBuilder.h"

#include <cmath>
#include <limits>

// 1 - initial version
static constexpr uint32 GTypeQueryVersion = 1;

static void RegisterTypeQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&BuiltInTypeQuery, "BuiltInTypeQuery")
		.SetVersion(GTypeQueryVersion);

	Session.RegisterQuery(&IntTypeQuery, "IntTypeQuery")
		.SetVersion(GTypeQueryVersion);

	Session.RegisterQuery(&FloatTypeQuery, "FloatTypeQuery")
		.SetVersion(GTypeQueryVersion);

	Session.RegisterQuery(&ArrayTypeQuery, "ArrayTypeQuery")
		.SetVersion(GTypeQueryVersion);

	Session.RegisterQuery(&MapTypeQuery, "MapTypeQuery")
		.SetVersion(GTypeQueryVersion);

	Session.RegisterQuery(&TypeTypeQuery, "TypeTypeQuery")
		.SetVersion(GTypeQueryVersion);

	Session.RegisterQuery(&OptionTypeQuery, "OptionTypeQuery")
		.SetVersion(GTypeQueryVersion);

	Session.RegisterQuery(&TupleTypeQuery, "TupleTypeQuery")
		.SetVersion(GTypeQueryVersion);
}
static const FQueryRegistrar GTypeQueriesRegistrar(&RegisterTypeQueries);

// As CGlobalType::AsCodeRecursive of the legacy compiler. Null if the kind alone does not say the type.
static const char* GetBuiltInTypeName(ETypeKind Kind)
{
	// Not a switch: it would have to name every kind
	if (Kind == ETypeKind::False) { return "false"; }
	if (Kind == ETypeKind::True) { return "true"; }
	if (Kind == ETypeKind::Void) { return "void"; }
	if (Kind == ETypeKind::Any) { return "any"; }
	if (Kind == ETypeKind::Comparable) { return "comparable"; }
	if (Kind == ETypeKind::Logic) { return "logic"; }
	if (Kind == ETypeKind::Rational) { return "rational"; }
	if (Kind == ETypeKind::Char8) { return "char"; }
	if (Kind == ETypeKind::Char32) { return "char32"; }
	if (Kind == ETypeKind::Path) { return "path"; }
	if (Kind == ETypeKind::Range) { return "$range"; }
	if (Kind == ETypeKind::Persistable) { return "persistable"; }
	return nullptr;
}

void BuiltInTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, ETypeKind Kind)
{
	check(GetBuiltInTypeName(Kind) != nullptr);

	FType Type;
	Type.Kind = Kind;
	OutHandle.Finalize(MoveTemp(Type));
}

void IntTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, FIntBound Min, FIntBound Max)
{
	check(Min.bFinite || Min.Value == 0);
	check(Max.bFinite || Max.Value == 0);

	FType Type;
	Type.Kind = ETypeKind::Int;
	Type.IntMin = Min;
	Type.IntMax = Max;
	OutHandle.Finalize(MoveTemp(Type));
}

void FloatTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, double Min, double Max)
{
	// TODO: key by the ranking of the bounds, so that bounds that rank the same are one type (CMath::FloatRanking, GetOrCreateConstrainedFloatType)
	FType Type;
	Type.Kind = ETypeKind::Float;
	Type.FloatMin = Min;
	Type.FloatMax = Max;
	OutHandle.Finalize(MoveTemp(Type));
}

void ArrayTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, TLazyQueryHandle<FType> Element)
{
	FType Type;
	Type.Kind = ETypeKind::Array;
	Type.Parts.Add(Element);

	OutHandle.Finalize(MoveTemp(Type));
}

void MapTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, TLazyQueryHandle<FType> Key, TLazyQueryHandle<FType> Value)
{
	FType Type;
	Type.Kind = ETypeKind::Map;
	Type.Parts.Add(Key);
	Type.Parts.Add(Value);

	OutHandle.Finalize(MoveTemp(Type));
}

void TypeTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, TLazyQueryHandle<FType> Negative, TLazyQueryHandle<FType> Positive)
{
	FType Type;
	Type.Kind = ETypeKind::TypeType;
	Type.Parts.Add(Negative);
	Type.Parts.Add(Positive);

	OutHandle.Finalize(MoveTemp(Type));
}

void OptionTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, TLazyQueryHandle<FType> Value)
{
	FType Type;
	Type.Kind = ETypeKind::Option;
	Type.Parts.Add(Value);

	OutHandle.Finalize(MoveTemp(Type));
}

void TupleTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, FTypeList Elements)
{
	FType Type;
	Type.Kind = ETypeKind::Tuple;
	Type.Parts = MoveTemp(Elements.Types);

	OutHandle.Finalize(MoveTemp(Type));
}

FType MakeIntType()
{
	FType Type;
	Type.Kind = ETypeKind::Int;
	return Type;
}

FType MakeFloatType()
{
	FType Type;
	Type.Kind = ETypeKind::Float;
	Type.FloatMin = -std::numeric_limits<double>::infinity();
	Type.FloatMax = std::numeric_limits<double>::quiet_NaN();
	return Type;
}

PRAGMA_DISABLE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS
TQueryHandle<FType> InternType(IQueryContext& Context, const FType& Type)
{
	switch (Type.Kind)
	{
	case ETypeKind::Int:
		return Context.Execute(IntTypeQuery, Type.IntMin, Type.IntMax);
	case ETypeKind::Float:
		return Context.Execute(FloatTypeQuery, Type.FloatMin, Type.FloatMax);
	case ETypeKind::Array:
		return Context.Execute(ArrayTypeQuery, Type.Parts[0]);
	case ETypeKind::Map:
		return Context.Execute(MapTypeQuery, Type.Parts[0], Type.Parts[1]);
	case ETypeKind::TypeType:
		return Context.Execute(TypeTypeQuery, Type.Parts[0], Type.Parts[1]);
	case ETypeKind::Option:
		return Context.Execute(OptionTypeQuery, Type.Parts[0]);
	case ETypeKind::Tuple:
		return Context.Execute(TupleTypeQuery, FTypeList{Type.Parts});
	default:
		// TODO: the other kinds that have parts or are a definition (CSemanticProgram::GetOrCreateOptionType and the like)
		return Context.Execute(BuiltInTypeQuery, Type.Kind);
	}
}
PRAGMA_RESTORE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS

// As CIntType::AsCodeRecursive of the legacy compiler
static uLang::CUTF8String IntAsCode(const FType& Type)
{
	const FIntBound& Min = Type.IntMin;
	const FIntBound& Max = Type.IntMax;

	if (!Min.bFinite && !Max.bFinite)
	{
		return "int";
	}
	if (Min.bFinite && Max.bFinite && Min.Value > Max.Value)
	{
		return "false";
	}
	if (Min.bFinite && Max.bFinite && Min.Value == Max.Value)
	{
		return uLang::CUTF8String("type{%lld}", static_cast<long long>(Min.Value));
	}

	uLang::CUTF8StringBuilder Code;
	Code.Append("type{_X:int where ");
	if (Min.bFinite)
	{
		Code.AppendFormat("%lld <= _X", static_cast<long long>(Min.Value));
	}
	if (Max.bFinite)
	{
		Code.Append(Min.bFinite ? ", " : "");
		Code.AppendFormat("_X <= %lld", static_cast<long long>(Max.Value));
	}
	Code.Append("}");
	return Code.MoveToString();
}

// As CFloatType::AsCodeRecursive of the legacy compiler
static uLang::CUTF8String FloatAsCode(const FType& Type)
{
	const double Min = Type.FloatMin;
	const double Max = Type.FloatMax;

	if (Min == -std::numeric_limits<double>::infinity() && std::isnan(Max))
	{
		return "float";
	}

	uLang::CUTF8StringBuilder Code;
	const auto AppendFloat = [&Code](double Value)
	{
		if (Value == std::numeric_limits<double>::infinity())
		{
			Code.Append("Inf");
		}
		else if (Value == -std::numeric_limits<double>::infinity())
		{
			Code.Append("-Inf");
		}
		else if (std::isnan(Value))
		{
			Code.Append("NaN");
		}
		else
		{
			int Exponent = 0;
			(void)std::frexp(Value, &Exponent);
			Code.AppendFormat(std::abs(Exponent) > 5 ? "%e" : "%f", Value);
		}
	};

	if (Min == Max || std::isnan(Max))
	{
		Code.Append("type{");
		AppendFloat(Min);
		Code.Append("}");
		return Code.MoveToString();
	}

	Code.Append("type{_X:float where ");
	AppendFloat(Min);
	Code.Append(" <= _X, _X <= ");
	AppendFloat(Max);
	Code.Append("}");
	return Code.MoveToString();
}

PRAGMA_DISABLE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS
uLang::CUTF8String AsCode(const FType& Type)
{
	switch (Type.Kind)
	{
	case ETypeKind::Int:
		return IntAsCode(Type);
	case ETypeKind::Float:
		return FloatAsCode(Type);
	case ETypeKind::Array:
		// As CArrayType::AsCodeRecursive.
		return uLang::CUTF8String("[]%s", AsCode(*Type.Parts[0].Get()).AsCString());
	case ETypeKind::Map:
		// As CMapType::AsCodeRecursive.
		return uLang::CUTF8String("[%s]%s", AsCode(*Type.Parts[0].Get()).AsCString(), AsCode(*Type.Parts[1].Get()).AsCString());
	case ETypeKind::TypeType:
		// As CTypeType::AsCodeRecursive
		// TODO: subtype(x), supertype(x), type(x, y) and the type of a type literal
		check(Type.Parts[0].Get()->Kind == ETypeKind::False && Type.Parts[1].Get()->Kind == ETypeKind::Any);

		return "type";
	case ETypeKind::Option:
		// As COptionType::AsCodeRecursive
		return uLang::CUTF8String("?%s", AsCode(*Type.Parts[0].Get()).AsCString());
	case ETypeKind::Tuple:
	{
		// As CTupleType::AsCodeRecursive
		uLang::CUTF8StringBuilder Code;
		Code.Append("tuple(");
		for (int32 ElementIndex = 0; ElementIndex < Type.Parts.Num(); ++ElementIndex)
		{
			if (ElementIndex > 0)
			{
				Code.Append(",");
			}
			Code.Append(AsCode(*Type.Parts[ElementIndex].Get()));
		}
		Code.Append(")");

		return Code.MoveToString();
	}
	default:
	{
		// TODO: the other kinds that have parts or are a definition (their AsCodeRecursive)
		const char* Name = GetBuiltInTypeName(Type.Kind);
		check(Name != nullptr);

		return Name;
	}
	}
}
PRAGMA_RESTORE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS
