// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMValuePrinting.h"
#include "Containers/UnrealString.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMIntInline.h"
#include "VerseVM/Inline/VVMUniqueStringInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMClass.h"
#include "VerseVM/VVMEmergentType.h"
#include "VerseVM/VVMFloatPrinting.h"
#include "VerseVM/VVMFunction.h"
#include "VerseVM/VVMInt.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMObjectPrinting.h"
#include "VerseVM/VVMPlaceholder.h"
#include "VerseVM/VVMProcedure.h"
#include "VerseVM/VVMRational.h"
#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMTextPrinting.h"
#include "VerseVM/VVMVar.h"
#include <inttypes.h>

namespace Verse
{
struct FPrintReferencesVisitor : FAbstractVisitor
{
	FPrintReferencesVisitor(FUtf8StringBuilderBase& InBuilder, FAllocationContext InContext, uint32 InRecursionDepth)
		: Builder(InBuilder)
		, Context(InContext)
		, RecursionDepth(InRecursionDepth)
	{
	}

	void ToString(VCell* InCell)
	{
		check(NestingInfo.Num() == 0);
		PushNesting(ENestingType::Object);
		InCell->VisitReferences(*this);
		PopNesting(ENestingType::Object);
		check(NestingInfo.Num() == 0);
	}

	virtual void BeginArray(const TCHAR* ElementName, uint64& NumElements) override
	{
		BeginElement(ElementName);
		PushNesting(ENestingType::Array);
		Builder.Append(TEXT("("));
	}

	virtual void EndArray() override
	{
		PopNesting(ENestingType::Array);
		Builder.Append(TEXT(")"));
	}

	virtual void BeginSet(const TCHAR* ElementName, uint64& NumElements) override
	{
		BeginElement(ElementName);
		PushNesting(ENestingType::Set);
		Builder.Append(TEXT("("));
	}

	virtual void EndSet() override
	{
		PopNesting(ENestingType::Set);
		Builder.Append(TEXT(")"));
	}

	virtual void BeginMap(const TCHAR* ElementName, uint64& NumElements) override
	{
		BeginElement(ElementName);
		PushNesting(ENestingType::Map);
		Builder.Append(TEXT("("));
	}

	virtual void EndMap() override
	{
		PopNesting(ENestingType::Map);
		Builder.Append(TEXT(")"));
	}

	virtual void VisitObject(const TCHAR* ElementName, FUtf8StringView, TFunctionRef<void()> VisitBody) override
	{
		BeginElement(ElementName);
		PushNesting(ENestingType::Object);
		Builder.Append(TEXT("("));
		VisitBody();
		PopNesting(ENestingType::Object);
		Builder.Append(TEXT(")"));
	}

	virtual void VisitNonNull(VCell*& InCell, const TCHAR* ElementName) override
	{
		BeginElement(ElementName);
		InCell->AppendToString(Builder, Context, EValueStringFormat::CellsWithReferences, RecursionDepth + 1);
	}

	virtual void VisitEmergentType(const VEmergentType* InEmergentType) override
	{
		// Any emergent type formatting has already been done
	}

	virtual void VisitNonNull(UObject*& InObject, const TCHAR* ElementName) override
	{
		BeginElement(ElementName);
		AppendToString(Builder, InObject, EValueStringFormat::CellsWithReferences, RecursionDepth + 1);
	}

	virtual void Visit(VCell*& InCell, const TCHAR* ElementName) override
	{
		if (InCell != nullptr)
		{
			VisitNonNull(InCell, ElementName);
			return;
		}
		BeginElement(ElementName);
		Builder.Append(TEXT("nullptr"));
	}

	virtual void Visit(UObject*& InObject, const TCHAR* ElementName) override
	{
		if (InObject != nullptr)
		{
			VisitNonNull(InObject, ElementName);
			return;
		}
		BeginElement(ElementName);
		Builder.Append(TEXT("nullptr"));
	}

	virtual void Visit(VValue& Value, const TCHAR* ElementName) override
	{
		BeginElement(ElementName);
		Value.AppendToString(Builder, Context, EValueStringFormat::CellsWithReferences, RecursionDepth + 1);
	}

	virtual void Visit(VRestValue& Value, const TCHAR* ElementName) override
	{
		BeginElement(ElementName);
		Value.AppendToString(Builder, Context, EValueStringFormat::CellsWithReferences, RecursionDepth + 1);
	}

	void Visit(bool& bValue, const TCHAR* ElementName) override
	{
		BeginElement(ElementName);
		Builder.Append(bValue ? TEXT("true") : TEXT("false"));
	}

	void Visit(uint8& Value, const TCHAR* ElementName) override
	{
		BeginElement(ElementName);
		Builder.Append(FString::Printf(TEXT("%d"), Value));
	}

	void Visit(uint32& Value, const TCHAR* ElementName) override
	{
		BeginElement(ElementName);
		Builder.Append(FString::Printf(TEXT("%d"), Value));
	}

	void Visit(int32& Value, const TCHAR* ElementName) override
	{
		BeginElement(ElementName);
		Builder.Append(FString::Printf(TEXT("%d"), Value));
	}

	virtual void Visit(FString& Value, const TCHAR* ElementName) override
	{
		BeginElement(ElementName);
		Builder.Append(TEXT("\""));
		Builder.Append(Value);
		Builder.Append(TEXT("\""));
	}

private:
	enum class ENestingType : uint8
	{
		Object,
		Array,
		Set,
		Map,
	};

	struct FNestingInfo
	{
		ENestingType Type;
		uint32 Index;
	};

	void PushNesting(ENestingType InType)
	{
		NestingInfo.Add(FNestingInfo{InType, 0});
	}

	void PopNesting(ENestingType InExpectedType)
	{
		CheckNesting(InExpectedType);
		NestingInfo.Pop();
	}

	void CheckNesting(ENestingType InExpectedType)
	{
		check(NestingInfo.Num() > 0 && NestingInfo.Last().Type == InExpectedType);
	}

	void BeginElement(const TCHAR* ElementName)
	{
		check(NestingInfo.Num() > 0);
		if (NestingInfo.Last().Index++ != 0)
		{
			Builder.Append(TEXT(", "));
		}
		if (NestingInfo.Last().Type == ENestingType::Object)
		{
			Builder.Append(ElementName);
			Builder.Append(TEXT("="));
		}
	}

	FUtf8StringBuilderBase& Builder;
	FAllocationContext Context;
	TArray<FNestingInfo> NestingInfo;
	uint32 RecursionDepth;
};

void VInt::AppendDecimalToString(FUtf8StringBuilderBase& Builder, FAllocationContext Context) const
{
	if (IsInt64())
	{
		const int64 Int64 = AsInt64();
		Builder << Int64;
	}
	else
	{
		StaticCast<VHeapInt>().AppendDecimalToString(Builder, Context);
	}
}

void VInt::AppendHexToString(FUtf8StringBuilderBase& Builder) const
{
	if (IsInt64())
	{
		const int64 Int64 = AsInt64();
		if (Int64 < 0)
		{
			Builder.Appendf(UTF8TEXT("-0x%x"), -Int64);
		}
		else
		{
			Builder.Appendf(UTF8TEXT("0x%x"), Int64);
		}
	}
	else
	{
		StaticCast<VHeapInt>().AppendHexToString(Builder);
	}
}

void VValue::AppendToString(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth) const
{
	// Don't deeply recurse into data structures to guard against reference cycles.
	if (RecursionDepth > 10)
	{
		Builder << UTF8TEXT("...");
		return;
	}

	if (IsInt())
	{
		if (IsCellFormat(Format) && *this == VValue::EffectDoneMarker())
		{
			AsInt().AppendHexToString(Builder);
		}
		else
		{
			AsInt().AppendDecimalToString(Builder, Context);
		}
	}
	else if (IsFloat())
	{
		AppendDecimalToString(Builder, AsFloat());
	}
	else if (IsCell())
	{
		AsCell().AppendToString(Builder, Context, Format, RecursionDepth);
	}
	else if (IsUObject())
	{
		::Verse::AppendToString(Builder, AsUObject(), Format, RecursionDepth);
	}
	else if (IsRoot())
	{
		Builder.Appendf(UTF8TEXT("Root(%u)"), GetSplitDepth());
	}
	else if (IsChar())
	{
		AppendVerseToString(Builder, AsChar());
	}
	else if (IsChar32())
	{
		AppendVerseToString(Builder, AsChar32());
	}
	else if (IsPlaceholder())
	{
		VPlaceholder& Placeholder = AsPlaceholder();
		VValue Pointee = Placeholder.Follow();
		if (Format == EValueStringFormat::Verse || Format == EValueStringFormat::Diagnostic)
		{
			if (Pointee.IsPlaceholder())
			{
				Builder << UTF8TEXT('_');
			}
			else
			{
				Pointee.AppendToString(Builder, Context, Format, RecursionDepth + 1);
			}
		}
		else
		{
			Builder.Appendf(UTF8TEXT("Placeholder(0x%" PRIxPTR "->"), &Placeholder);
			if (Pointee.IsPlaceholder())
			{
				Builder.Appendf(UTF8TEXT("0x%" PRIxPTR), &Pointee.AsPlaceholder());
			}
			else
			{
				Pointee.AppendToString(Builder, Context, Format, RecursionDepth + 1);
			}
			Builder.Append(TEXT(")"));
		}
	}
	else if (IsUninitialized())
	{
		Builder.Append(UTF8TEXT("Uninitialized"));
	}
	else
	{
		V_DIE("Unhandled Verse value encoding: 0x%" PRIxPTR, GetEncodedBits());
	}
}

void VRestValue::AppendToString(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth) const
{
	Value.Get().AppendToString(Builder, Context, Format, RecursionDepth);
}

void VCell::AppendToString(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	// Don't deeply recurse into data structures to guard against reference cycles.
	if (RecursionDepth > 10)
	{
		Builder << UTF8TEXT("...");
		return;
	}

	// Logical values are handled via two globally unique cells.
	// For concision, the cell formats omit the C++ class name to match the other formats as a special case.
	if (this == &GlobalFalse())
	{
		Builder << UTF8TEXT("false");
		return;
	}
	else if (this == &GlobalTrue())
	{
		Builder << UTF8TEXT("true");
		return;
	}

	VEmergentType* EmergentType = GetEmergentType();

	if (IsCellFormat(Format))
	{
		FString DebugName = EmergentType->CppClassInfo->DebugName();
		FStringView DebugNameWithoutV = DebugName;
		if (DebugName[0] == TEXT('V'))
		{
			DebugNameWithoutV = DebugNameWithoutV.Mid(1);
		}
		Builder << DebugNameWithoutV;
		if (Format == EValueStringFormat::CellsWithAddresses)
		{
			Builder << UTF8TEXT('@');
			Builder.Appendf(UTF8TEXT("0x%p"), this);
		}
		Builder << UTF8TEXT('(');
	}

	if (Format == EValueStringFormat::CellsWithReferences)
	{
		FPrintReferencesVisitor Visitor(Builder, Context, RecursionDepth);
		Visitor.ToString(this);
	}
	else if (EmergentType->CppClassInfo->AppendToString)
	{
		EmergentType->CppClassInfo->AppendToString(this, Builder, Context, Format, RecursionDepth);
	}
	else if (!IsCellFormat(Format))
	{
		Builder << EmergentType->CppClassInfo->DebugName();
		Builder << UTF8TEXT("{}");
	}

	if (IsCellFormat(Format))
	{
		Builder << UTF8TEXT(')');
	}
}

void AppendToString(VCell* Cell, FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	Cell->AppendToString(Builder, Context, Format, RecursionDepth);
}

void AppendToString(VValue Value, FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	Value.AppendToString(Builder, Context, Format, RecursionDepth);
}

FUtf8String VValue::ToString(FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth) const
{
	TUtf8StringBuilder<64> Builder;
	AppendToString(Builder, Context, Format, RecursionDepth);
	return FUtf8String(Builder);
}

FUtf8String VRestValue::ToString(FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth) const
{
	return Value.Get().ToString(Context, Format, RecursionDepth);
}

FUtf8String VCell::ToString(FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	TUtf8StringBuilder<64> Builder;
	AppendToString(Builder, Context, Format, RecursionDepth);
	return FUtf8String(Builder);
}

FUtf8String ToString(VCell* Cell, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	TUtf8StringBuilder<64> Builder;
	Cell->AppendToString(Builder, Context, Format, RecursionDepth);
	return FUtf8String(Builder);
}

FUtf8String ToString(VValue Value, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	TUtf8StringBuilder<64> Builder;
	Value.AppendToString(Builder, Context, Format, RecursionDepth);
	return FUtf8String(Builder);
}
} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
