// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Misc/PackageAccessTracking.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_WITH_PACKAGE_ACCESS_TRACKING

#include "CoreGlobals.h"
#include "Misc/EditorPathObjectInterface.h"
#include "Misc/PackageAccessTrackingOps.h"
#include "UObject/Class.h"
#include "UObject/ObjectHandleTracking.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClassImplementsInterfaceRecordsNothingTest,
	"System.Core.Cooker.PackageAccessTracking.ImplementsInterfaceRecordsNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FClassImplementsInterfaceRecordsNothingTest::RunTest(const FString& Parameters)
{
	using namespace PackageAccessTracking_Private;

	int32 Reads = 0;
	int32 RecordedReads = 0;
	bool bImplements = true;
	{
		FPackageAccessRefScope SaveScope(FName("/Temp/ClassImplementsInterfaceTest_Saving"), PackageAccessTrackingOps::NAME_Save);
		const UE::CoreUObject::FObjectHandleTrackingCallbackId CallbackId = UE::CoreUObject::AddObjectHandleReadCallback(
			[&Reads, &RecordedReads](const TArrayView<const UObject* const>& ReadObjects)
			{
				if (IsInGameThread())
				{
					const FTrackedData* Accumulated = FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
					++Reads;
					RecordedReads += (Accumulated && !Accumulated->BuildOpName.IsNone()) ? 1 : 0;
				}
			});
		bImplements = UClass::StaticClass()->ImplementsInterface(UEditorPathObjectInterface::StaticClass());
		UE::CoreUObject::RemoveObjectHandleReadCallback(CallbackId);
	}

	// A negative result walks the entire super chain, so every link's read goes through the callback.
	TestFalse(TEXT("UClass does not implement UEditorPathObjectInterface"), bImplements);
	// The tracker only records reads made under a BuildOpName; Reads guards against passing because nothing was read.
	TestTrue(TEXT("ImplementsInterface reads the super chain"), Reads > 0);
	TestEqual(TEXT("None of the super chain reads is recordable on the package being saved"), RecordedReads, 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_WITH_PACKAGE_ACCESS_TRACKING
