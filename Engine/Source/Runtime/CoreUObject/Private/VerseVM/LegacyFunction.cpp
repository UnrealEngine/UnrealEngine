// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseVM/LegacyFunction.h"

#include "Misc/StringBuilder.h"
#include "UObject/Class.h"
#include "UObject/ObjectInstancingGraph.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMObjectPrinting.h"
#include "VerseVM/VVMValuePrinting.h"
#include "VerseVM/VVMVerseFunction.h"

namespace Verse
{
void FLegacyFunction::InstanceSubobjects(FLegacyFunction const* DefaultFunction, TNotNull<UObject*> Owner, FObjectInstancingGraph* InstanceGraph)
{
	if (SelfObject)
	{
		UObject* DefaultObject = DefaultFunction ? DefaultFunction->SelfObject.Get() : nullptr;
		UObject* InstancedObject = InstanceGraph->InstancePropertyValue(
			DefaultObject,
			SelfObject,
			Owner,
			EInstancePropertyValueFlags::CausesInstancing | EInstancePropertyValueFlags::AllowSelfReference);
		SelfObject = InstancedObject;
	}
}

bool FLegacyFunction::CanBeCalledFromPredicts() const
{
	if (!ensureAlways(IsValid()))
	{
		return false;
	}
	UVerseClass* Class = Cast<UVerseClass>(SelfObject->GetClass());
	if (!ensureAlways(Class))
	{
		return false;
	}
	return Class->CanMemberFunctionBeCalledFromPredicts(CoercedOriginalFunctionName());
}

FName FLegacyFunction::CoercedOriginalFunctionName() const
{
	UVerseClass* Class = CastChecked<UVerseClass>(SelfObject->GetClass());

	FName CandidateName = GetFunctionName();
	while (true)
	{
		UVerseFunction* Coercion = Cast<UVerseFunction>(Class->FindFunctionByName(CandidateName));
		if (!Coercion || Coercion->CoercedOriginalName.IsNone())
		{
			return CandidateName;
		}
		CandidateName = Coercion->CoercedOriginalName;
	}
}

void FLegacyFunction::AppendDiagnosticString(FUtf8StringBuilderBase& Builder, uint32 RecursionDepth) const
{
	if (UObject* Object = GetUObject())
	{
		// Assume that if the object is a CDO, that this is a global function.
		if (!Object->HasAnyFlags(RF_ClassDefaultObject))
		{
			TSet<const void*> VisitedObjects;
			AppendToString(Builder, Object, EValueStringFormat::Diagnostic, VisitedObjects, RecursionDepth + 1);
			Builder << UTF8TEXT(".");
		}
	}
	const FName MangledFunctionName = GetFunctionName();
	const FUtf8String DemangledFunctionName = Verse::Names::Private::DecodeName(MangledFunctionName.ToUtf8String());
	Builder << DemangledFunctionName;
}

} // namespace Verse
