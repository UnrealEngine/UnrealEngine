// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMConstrainedFloat.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/VVMFloatPrinting.h"
#include "VerseVM/VVMValue.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VConstrainedFloat);
TGlobalTrivialEmergentTypePtr<&VConstrainedFloat::StaticCppClassInfo> VConstrainedFloat::GlobalTrivialEmergentType;

template <typename TVisitor>
inline void VConstrainedFloat::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.VisitConstrainedFloat([this, &Visitor] {
		Visitor.Visit(Min, TEXT("Min"));
		Visitor.Visit(Max, TEXT("Max"));
	});
}

bool VConstrainedFloat::SubsumesImpl(FAllocationContext Context, VValue Value)
{
	if (!Value.IsFloat())
	{
		return false;
	}

	VFloat Float = Value.AsFloat();
	return GetMin() <= Float && (GetMax().IsNaN() || GetMax() >= Float);
}

void VConstrainedFloat::AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	const bool bUnconstrainedMin = GetMin() == -VFloat::Infinity();
	// If there is a lower bound, then NaN is already excluded, and we can treat NaN and +Infinity as equivalently unconstrained upper bounds.
	const bool bUnconstrainedMax = GetMax().IsNaN()
								|| (GetMax().IsInfinite() && !bUnconstrainedMin);
	if (bUnconstrainedMin && bUnconstrainedMax)
	{
		Builder << UTF8TEXT("float");
	}
	else if (bUnconstrainedMin)
	{
		Builder << UTF8TEXT("type{:float<=");
		AppendDecimalToString(Builder, GetMax());
		Builder << UTF8TEXT('}');
	}
	else if (bUnconstrainedMax)
	{
		Builder << UTF8TEXT("type{:float>=");
		AppendDecimalToString(Builder, GetMin());
		Builder << UTF8TEXT('}');
	}
	else if (GetMin() == GetMax())
	{
		Builder << UTF8TEXT("type{");
		AppendDecimalToString(Builder, GetMin());
		Builder << UTF8TEXT('}');
	}
	else
	{
		Builder << UTF8TEXT("type{:float>=");
		AppendDecimalToString(Builder, GetMin());
		Builder << UTF8TEXT("<=");
		AppendDecimalToString(Builder, GetMax());
		Builder << UTF8TEXT('}');
	}
}

} // namespace Verse

#endif