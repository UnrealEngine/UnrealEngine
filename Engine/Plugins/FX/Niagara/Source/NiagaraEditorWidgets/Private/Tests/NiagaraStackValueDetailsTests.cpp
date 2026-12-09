// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraStackValueTestTypes.h"
#include "Stack/NiagaraStackValueStructOnScope.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraStackValueDetailsLifetimeTest,
	"Niagara.Editor.Widgets.StackFunctionInput.DetailsSnapshotLifetime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraStackValueDetailsLifetimeTest::RunTest(const FString& Parameters)
{
	TWeakObjectPtr<UObject> ReferencedObject;
	TSharedPtr<FNiagaraStackValueStructOnScope> RetainedDetailsData;
	{
		TSharedRef<FInstancedStruct> DisplayedValue = MakeShared<FInstancedStruct>(FInstancedStruct::Make<FNiagaraStackValueReferenceTestData>());
		UObject* Object = NewObject<UNiagaraStackValueReferenceTestObject>();
		DisplayedValue->GetMutable<FNiagaraStackValueReferenceTestData>().Object = Object;
		ReferencedObject = Object;
		RetainedDetailsData = MakeShared<FNiagaraStackValueStructOnScope>(DisplayedValue);
		const uint8* OriginalMemory = DisplayedValue->GetMemory();

		DisplayedValue = MakeShared<FInstancedStruct>(FInstancedStruct::Make<FNiagaraStackValueReferenceTestData>());
		TestTrue(TEXT("Retained Details adapter keeps its original allocation"), RetainedDetailsData->GetStructMemory() == OriginalMemory);
		TestTrue(TEXT("Replacement display owns a separate allocation"), DisplayedValue->GetMemory() != OriginalMemory);
	}

	CollectGarbage(RF_NoFlags);
	TestTrue(TEXT("Details adapter collects payload references after widget releases snapshot"), ReferencedObject.IsValid());
	TestTrue(TEXT("Details payload remains intact"),
		reinterpret_cast<const FNiagaraStackValueReferenceTestData*>(RetainedDetailsData->GetStructMemory())->Object == ReferencedObject.Get());

	RetainedDetailsData.Reset();
	CollectGarbage(RF_NoFlags);
	TestFalse(TEXT("Releasing Details releases the last payload reference"), ReferencedObject.IsValid());
	return !HasAnyErrors();
}

#endif
