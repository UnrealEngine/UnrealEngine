// Copyright Epic Games, Inc. All Rights Reserved.

#if !WITH_VERSE_BPVM || defined(__INTELLISENSE__)

#include "VerseVM/VVMNativeConstructorWrapper.h"
#include "VerseVM/Inline/VVMMapInline.h"
#include "VerseVM/Inline/VVMNativeConstructorWrapperInline.h"
#include "VerseVM/Inline/VVMShapeInline.h"
#include "VerseVM/VVMNativeStruct.h"
#include "VerseVM/VVMValuePrinting.h"
#include "VerseVM/VVMVerseClass.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VNativeConstructorWrapper);
TGlobalTrivialEmergentTypePtr<&VNativeConstructorWrapper::StaticCppClassInfo> VNativeConstructorWrapper::GlobalTrivialEmergentType;

template <typename TVisitor>
void VNativeConstructorWrapper::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(NativeObject, TEXT("NativeObject"));
	Visitor.Visit(FieldsInitialized, TEXT("FieldsInitialized"));
}

void VNativeConstructorWrapper::AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	if (IsCellFormat(Format))
	{
		Builder << UTF8TEXT("Wrapped object(Value: %s");
		WrappedObject().AppendToString(Builder, Context, Format, RecursionDepth + 1);
		Builder << UTF8TEXT(")");
	}
}

VNativeConstructorWrapper& VNativeConstructorWrapper::New(FAllocationContext Context, VNativeStruct& ObjectToWrap)
{
	return *new (Context.AllocateFastCell(sizeof(VNativeConstructorWrapper))) VNativeConstructorWrapper(Context, ObjectToWrap);
}

VNativeConstructorWrapper& VNativeConstructorWrapper::New(FAllocationContext Context, UObject& ObjectToWrap)
{
	return *new (Context.AllocateFastCell(sizeof(VNativeConstructorWrapper))) VNativeConstructorWrapper(Context, ObjectToWrap);
}

uint32 VNativeConstructorWrapper::GetNumProperties(VShape& Shape)
{
	// This is assuming that the fields are already de-duplicated in the shape.
	uint32 NumProperties = 0;
	for (auto Iterator = Shape.CreateFieldsIterator(); Iterator; ++Iterator)
	{
		const VShape::VEntry& Entry = Iterator->Value;
		if (Entry.IsProperty())
		{
			++NumProperties;
		}
	}
	return NumProperties;
}

VNativeConstructorWrapper::VNativeConstructorWrapper(FAllocationContext Context, VNativeStruct& NativeStruct)
	: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
{
	NativeObject.Set(Context, NativeStruct);
	V_DIE_UNLESS_MSG(NativeStruct.GetEmergentType() && NativeStruct.GetEmergentType()->Shape, "Encountered a wrapped native struct in Verse that did not have an emergent type! This indicates either a problem in GC or the codegen.");
	VShape* Shape = NativeStruct.GetEmergentType()->Shape.Get();
	V_DIE_UNLESS(Shape);
	FieldsInitialized.Set(Context, &VMapBase::New<VMutableMap>(Context, GetNumProperties(*Shape)));
}

VNativeConstructorWrapper::VNativeConstructorWrapper(FAllocationContext Context, UObject& UEObject)
	: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
{
	NativeObject.Set(Context, &UEObject);
	uint32 NumProperties = 0;
	if (UVerseClass* VerseClass = Cast<UVerseClass>(UEObject.GetClass()); VerseClass)
	{
		V_DIE_UNLESS(VerseClass->Shape);
		VShape* Shape = VerseClass->Shape.Get();
		V_DIE_UNLESS(Shape);
		NumProperties = GetNumProperties(*Shape);
	}
	else
	{
		V_DIE("Unsupported type of `UObject` was wrapped!");
	}

	FieldsInitialized.Set(Context, &VMapBase::New<VMutableMap>(Context, NumProperties));
}

bool VNativeConstructorWrapper::IsConstantField(const VUniqueString& FieldName) const
{
	if (VNativeStruct* NativeStruct = NativeObject.Get().DynamicCast<VNativeStruct>(); NativeStruct)
	{
		V_DIE_UNLESS_MSG(NativeStruct->GetEmergentType() && NativeStruct->GetEmergentType()->Shape, "Encountered a wrapped native object in Verse that did not have an emergent type! This indicates either a problem in GC or the codegen.");
		const VShape::VEntry* Entry = NativeStruct->GetEmergentType()->Shape->GetField(FieldName);
		if (Entry == nullptr)
		{
			// TODO: (yiliang.siew) We shouldn't be able to hit this today, but in the future when we allow adding fields dynamically
			// to objects, this should just return `false`.
			VERSE_UNREACHABLE();
		}
		return Entry->Type == EFieldType::Constant;
	}
	else if (UObject* UEObject = NativeObject.Get().ExtractUObject(); UEObject)
	{
		if (UVerseClass* VerseClass = Cast<UVerseClass>(UEObject->GetClass()); VerseClass)
		{
			V_DIE_UNLESS(VerseClass->Shape);
			const VShape::VEntry* Entry = VerseClass->Shape->GetField(FieldName);
			if (Entry == nullptr)
			{
				// TODO: (yiliang.siew) Ditto with not being able to hit this today.
				VERSE_UNREACHABLE();
			}
			return Entry->Type == EFieldType::Constant;
		}
	}
	else
	{
		V_DIE("Unsupported type of object being wrapped!");
	}
	VERSE_UNREACHABLE();
}

} // namespace Verse
#endif
