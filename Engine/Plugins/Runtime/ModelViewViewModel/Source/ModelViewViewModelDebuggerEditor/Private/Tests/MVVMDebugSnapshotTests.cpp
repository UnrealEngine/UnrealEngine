// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#include "Misc/ScopeExit.h"
#include "MVVMDebugSnapshot.h"
#include "MVVMDebugView.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#if WITH_AUTOMATION_WORKER

/**
 * CreateSnapshot skips a view whose view class is null (a view that is not constructed yet).
 * UMG is not a dependency of this module, so the classes are found by path.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMVVMDebugSnapshotViewWithoutClassTest, "System.Plugins.MVVM.DebugSnapshot.ViewWithoutClass", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMVVMDebugSnapshotViewWithoutClassTest::RunTest(const FString& Parameters)
{
	UClass* UserWidgetClass = FindObject<UClass>(nullptr, TEXT("/Script/UMG.UserWidget"));
	UClass* ViewClass = FindObject<UClass>(nullptr, TEXT("/Script/ModelViewViewModel.MVVMView"));
	if (!TestNotNull(TEXT("UserWidget class"), UserWidgetClass) || !TestNotNull(TEXT("MVVMView class"), ViewClass))
	{
		return false;
	}

	// UUserWidget is abstract: use the first concrete native user widget class.
	UClass* ConcreteUserWidgetClass = nullptr;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (It->IsChildOf(UserWidgetClass) && It->IsNative() && !It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			ConcreteUserWidgetClass = *It;
			break;
		}
	}
	if (!TestNotNull(TEXT("Concrete UserWidget class"), ConcreteUserWidgetClass))
	{
		return false;
	}

	UObject* UserWidget = NewObject<UObject>(GetTransientPackage(), ConcreteUserWidgetClass, NAME_None, RF_Transient);
	UObject* View = NewObject<UObject>(UserWidget, ViewClass, NAME_None, RF_Transient);
	ON_SCOPE_EXIT
	{
		View->MarkAsGarbage();
		UserWidget->MarkAsGarbage();
	};

	TSharedPtr<UE::MVVM::FDebugSnapshot> Snapshot = UE::MVVM::FDebugSnapshot::CreateSnapshot();
	if (TestTrue(TEXT("Snapshot created"), Snapshot.IsValid()))
	{
		const FName UserWidgetName = UserWidget->GetFName();
		const bool bViewInSnapshot = Snapshot->GetViews().ContainsByPredicate([UserWidgetName](const TSharedPtr<FMVVMViewDebugEntry>& Entry)
			{
				return Entry.IsValid() && Entry->UserWidgetInstanceName == UserWidgetName;
			});
		TestFalse(TEXT("The view without class is not in the snapshot"), bViewInSnapshot);
	}
	return true;
}

#endif // WITH_AUTOMATION_WORKER
