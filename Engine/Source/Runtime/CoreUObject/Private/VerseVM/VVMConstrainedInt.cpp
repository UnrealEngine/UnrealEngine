// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMConstrainedInt.h"
#include "VerseVM/VVMRational.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VConstrainedInt);
TGlobalTrivialEmergentTypePtr<&VConstrainedInt::StaticCppClassInfo> VConstrainedInt::GlobalTrivialEmergentType;

template <typename TVisitor>
inline void VConstrainedInt::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.VisitConstrainedInt([this, &Visitor] {
		Visitor.Visit(Min, TEXT("Min"));
		Visitor.Visit(Max, TEXT("Max"));
	});
}

bool VConstrainedInt::SubsumesImpl(FAllocationContext Context, VValue Value)
{
	auto SubsumesInt = [&](VInt Int) -> bool {
		return (GetMin().IsUninitialized() || VInt::Lte(Context, GetMin(), Int))
			&& (GetMax().IsUninitialized() || VInt::Gte(Context, GetMax(), Int));
	};
	if (Value.IsInt())
	{
		return SubsumesInt(Value.AsInt());
	}
	else if (VRational* Rational = Value.DynamicCast<VRational>())
	{
		Rational->Reduce(Context);
		Rational->NormalizeSigns(Context);

		if (Rational->Denominator.Get() == VInt(1))
		{
			return SubsumesInt(Rational->Numerator.Get());
		}
	}
	return false;
}

void VConstrainedInt::AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	if (GetMin().IsUninitialized() && GetMax().IsUninitialized())
	{
		Builder << UTF8TEXT("int");
	}
	else if (GetMax().IsUninitialized() && GetMin().IsZero())
	{
		Builder << UTF8TEXT("nat");
	}
	else if (GetMin() == GetMax())
	{
		Builder << UTF8TEXT("type{");
		GetMin().AppendDecimalToString(Builder, Context);
		Builder << UTF8TEXT('}');
	}
	else
	{
		Builder << UTF8TEXT("type{");

		if (GetMin().IsUninitialized())
		{
			Builder << UTF8TEXT(":int<=");
			GetMax().AppendToString(Builder, Context, Format, RecursionDepth + 1);
		}
		else if (GetMax().IsUninitialized())
		{
			Builder << UTF8TEXT(":int>=");
			GetMin().AppendToString(Builder, Context, Format, RecursionDepth + 1);
		}
		else if (GetMin() == GetMax())
		{
			GetMin().AppendToString(Builder, Context, Format, RecursionDepth + 1);
		}
		else
		{
			GetMin().AppendToString(Builder, Context, Format, RecursionDepth + 1);
			Builder << UTF8TEXT("..");
			GetMax().AppendToString(Builder, Context, Format, RecursionDepth + 1);
		}

		Builder << UTF8TEXT('}');
	}
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
