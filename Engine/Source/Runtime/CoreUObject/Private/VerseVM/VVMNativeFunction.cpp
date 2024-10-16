// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "VerseVM/VVMNativeFunction.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMPackage.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VNativeFunction);
TGlobalTrivialEmergentTypePtr<&VNativeFunction::StaticCppClassInfo> VNativeFunction::GlobalTrivialEmergentType;

template <typename TVisitor>
void VNativeFunction::VisitReferencesImpl(TVisitor& Visitor)
{
	if constexpr (TVisitor::bIsAbstractVisitor)
	{
		Visitor.VisitObject(TEXT(""), "native", [] {});
	}
	else
	{
		Visitor.Visit(Name, TEXT("Name"));
		Visitor.Visit(Self, TEXT("Self"));
	}
}

void VNativeFunction::AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	if (IsCellFormat(Format))
	{
		Builder.Append(TEXT("Name="));
		Name->AppendToString(Builder, Context, Format, RecursionDepth + 1);
		if (Self)
		{
			Builder.Append(TEXT(", Self="));
			// NOTE: (yiliang.siew) `Self` should always be a class object instance, which should be a `VValueObject` or a `UObject`.
			// If no `Self` is present, it should be a `VFalse`.
			VValue SelfValue = Self.Get();
			SelfValue.AppendToString(Builder, Context, Format, RecursionDepth + 1);
		}
	}
	else
	{
		VValue SelfValue = Self.Get();
		if (!SelfValue.IsUninitialized() && !(SelfValue.IsLogic() && !SelfValue.AsBool()))
		{
			SelfValue.AppendToString(Builder, Context, Format, RecursionDepth + 1);
			Builder << UTF8TEXT('.');
		}
		Builder << Name->AsStringView();
	}
}

void VNativeFunction::SetThunk(Verse::VPackage* Package, FUtf8StringView VerseScopePath, FUtf8StringView DecoratedName, FThunkFn NativeThunkPtr)
{
	// Function names are decorated twice: Once with the scope path they are defined in,
	// and once with the scope path of their base definition (usually these two are the same)
	Verse::VNativeFunction* Function = Package->LookupDefinition<Verse::VNativeFunction>(VNativeFunction::DecoratedName(VerseScopePath, DecoratedName).ToView());
	if (!ensure(Function))
	{
		return;
	}

	Function->Thunk = NativeThunkPtr;
}

bool VNativeFunction::HasSelf() const
{
	return !!Self;
}

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
