// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/TypeQueries.h"

#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/UTF8StringBuilder.h"

#include <cmath>
#include <limits>

// 1 - initial version
// 2 - ArrayTypeQuery outputs an FArrayType
// 3 - each query but GlobalTypeQuery outputs the struct of its kind
static constexpr uint32 GTypeQueryVersion = 3;

static void RegisterTypeQueries(IQuerySession& Session)
{
	Session.RegisterQuery(&GlobalTypeQuery, "GlobalTypeQuery")
		.AddVersion(GTypeQueryVersion);

	Session.RegisterQuery(&IntTypeQuery, "IntTypeQuery")
		.AddVersion(GTypeQueryVersion);

	Session.RegisterQuery(&FloatTypeQuery, "FloatTypeQuery")
		.AddVersion(GTypeQueryVersion);

	Session.RegisterQuery(&ArrayTypeQuery, "ArrayTypeQuery")
		.AddVersion(GTypeQueryVersion);

	Session.RegisterQuery(&MapTypeQuery, "MapTypeQuery")
		.AddVersion(GTypeQueryVersion);

	Session.RegisterQuery(&TypeTypeQuery, "TypeTypeQuery")
		.AddVersion(GTypeQueryVersion);

	Session.RegisterQuery(&OptionTypeQuery, "OptionTypeQuery")
		.AddVersion(GTypeQueryVersion);

	Session.RegisterQuery(&TupleTypeQuery, "TupleTypeQuery")
		.AddVersion(GTypeQueryVersion);
}
static const FQueryRegistrar GTypeQueriesRegistrar(&RegisterTypeQueries);

// As CGlobalType::AsCodeRecursive of the legacy compiler. Null if the kind alone does not say the type.
static const char* GetGlobalTypeName(ETypeKind Kind)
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

void GlobalTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, ETypeKind Kind)
{
	check(GetGlobalTypeName(Kind) != nullptr);

	FType Type;
	Type.Kind = Kind;
	OutHandle.Finalize(MoveTemp(Type));
}

void IntTypeQuery(IQueryContext& Context, TOutputHandle<FIntType> OutHandle, FIntBound Min, FIntBound Max)
{
	check(Min.bFinite || Min.Value == 0);
	check(Max.bFinite || Max.Value == 0);

	FIntType Type;
	Type.Min = Min;
	Type.Max = Max;
	OutHandle.Finalize(MoveTemp(Type));
}

void FloatTypeQuery(IQueryContext& Context, TOutputHandle<FFloatType> OutHandle, double Min, double Max)
{
	// TODO: key by the ranking of the bounds, so that bounds that rank the same are one type (CMath::FloatRanking, GetOrCreateConstrainedFloatType)
	FFloatType Type;
	Type.Min = Min;
	Type.Max = Max;
	OutHandle.Finalize(MoveTemp(Type));
}

void ArrayTypeQuery(IQueryContext& Context, TOutputHandle<FArrayType> OutHandle, TLazyQueryHandle<FType> InnerType)
{
	FArrayType Type;
	Type.InnerType = InnerType;

	OutHandle.Finalize(MoveTemp(Type));
}

void MapTypeQuery(IQueryContext& Context, TOutputHandle<FMapType> OutHandle, TLazyQueryHandle<FType> KeyType, TLazyQueryHandle<FType> ValueType)
{
	FMapType Type;
	Type.KeyType = KeyType;
	Type.ValueType = ValueType;

	OutHandle.Finalize(MoveTemp(Type));
}

void TypeTypeQuery(IQueryContext& Context, TOutputHandle<FTypeType> OutHandle, TLazyQueryHandle<FType> NegativeType, TLazyQueryHandle<FType> PositiveType)
{
	FTypeType Type;
	Type.NegativeType = NegativeType;
	Type.PositiveType = PositiveType;

	OutHandle.Finalize(MoveTemp(Type));
}

void OptionTypeQuery(IQueryContext& Context, TOutputHandle<FOptionType> OutHandle, TLazyQueryHandle<FType> ValueType)
{
	FOptionType Type;
	Type.ValueType = ValueType;

	OutHandle.Finalize(MoveTemp(Type));
}

void TupleTypeQuery(IQueryContext& Context, TOutputHandle<FTupleType> OutHandle, FTypeList Elements)
{
	FTupleType Type;
	Type.Elements = MoveTemp(Elements.Types);

	OutHandle.Finalize(MoveTemp(Type));
}

// As CIntType::AsCodeRecursive of the legacy compiler
static uLang::CUTF8String IntAsCode(const FIntType& Type)
{
	const FIntBound& Min = Type.Min;
	const FIntBound& Max = Type.Max;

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
static uLang::CUTF8String FloatAsCode(const FFloatType& Type)
{
	const double Min = Type.Min;
	const double Max = Type.Max;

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
		return IntAsCode(*Type.As<FIntType>());
	case ETypeKind::Float:
		return FloatAsCode(*Type.As<FFloatType>());
	case ETypeKind::Array:
		// As CArrayType::AsCodeRecursive.
		return uLang::CUTF8String("[]%s", AsCode(*Type.As<FArrayType>()->InnerType.Get()).AsCString());
	case ETypeKind::Map:
	{
		// As CMapType::AsCodeRecursive.
		const FMapType& Map = *Type.As<FMapType>();
		return uLang::CUTF8String("[%s]%s", AsCode(*Map.KeyType.Get()).AsCString(), AsCode(*Map.ValueType.Get()).AsCString());
	}
	case ETypeKind::TypeType:
	{
		// As CTypeType::AsCodeRecursive
		// TODO: subtype(x), supertype(x), type(x, y) and the type of a type literal
		const FTypeType& TypeType = *Type.As<FTypeType>();
		check(TypeType.NegativeType.Get()->Kind == ETypeKind::False && TypeType.PositiveType.Get()->Kind == ETypeKind::Any);

		return "type";
	}
	case ETypeKind::Option:
		// As COptionType::AsCodeRecursive
		return uLang::CUTF8String("?%s", AsCode(*Type.As<FOptionType>()->ValueType.Get()).AsCString());
	case ETypeKind::Tuple:
	{
		// As CTupleType::AsCodeRecursive
		const FTupleType& Tuple = *Type.As<FTupleType>();

		uLang::CUTF8StringBuilder Code;
		Code.Append("tuple(");
		for (int32 ElementIndex = 0; ElementIndex < Tuple.Elements.Num(); ++ElementIndex)
		{
			if (ElementIndex > 0)
			{
				Code.Append(",");
			}
			Code.Append(AsCode(*Tuple.Elements[ElementIndex].Get()));
		}
		Code.Append(")");

		return Code.MoveToString();
	}
	default:
	{
		// TODO: the other kinds that have parts or are a definition (their AsCodeRecursive)
		const char* Name = GetGlobalTypeName(Type.Kind);
		check(Name != nullptr);

		return Name;
	}
	}
}
PRAGMA_RESTORE_SWITCH_UNHANDLED_ENUM_CASE_WARNINGS
