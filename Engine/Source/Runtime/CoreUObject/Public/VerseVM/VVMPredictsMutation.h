// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM.h"
#include "Containers/AnsiString.h"
#include "Templates/Function.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMShape.h"
#include "VerseVM/VVMValue.h"

class FProperty;
class UObject;

namespace Verse
{
struct VRef;

struct AUTORTFM_DISABLE FPredictsMutation
{
	AUTORTFM_ENABLE static COREUOBJECT_API void SetFieldChangedHandler(TFunction<void(UObject*, const FAnsiString&)> Handler);

#if !WITH_ENGINE
	// Calls the handler for the writes logged by every open transaction and empties their logs. Test hooks that
	// replicate or switch net mode inside a transaction call this so that those writes are marked first.
	static COREUOBJECT_API void FlushPendingWrites();
#endif

	static void Bind(FAllocationContext Context, UObject* Owner, const VShape::VEntry& Field, VValue FieldValue)
	{
		if (UNLIKELY(Field.bPredicts))
		{
			BindSlow(Context, Owner, Field, FieldValue);
		}
	}
	static COREUOBJECT_API void BindSlow(FAllocationContext Context, UObject* Owner, const VShape::VEntry& Field, VValue FieldValue);
	static COREUOBJECT_API void WriteRef(FAllocationContext Context, VRef& Ref, VValue Owner, const FAnsiString& FieldName);
	static COREUOBJECT_API void WriteNative(FAllocationContext Context, UObject* Owner, FProperty* Property);
};
} // namespace Verse

#endif
