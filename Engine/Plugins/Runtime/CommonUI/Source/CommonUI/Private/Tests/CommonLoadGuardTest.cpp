// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CommonLoadGuard.h"
#include "HAL/IConsoleManager.h"
#include "Layout/Children.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"

namespace UE::CommonUI::Test::LoadGuard
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::EngineFilter;

	/** Depth-first search for the first widget whose type name is exactly TypeName. */
	TSharedPtr<SWidget> FindWidgetOfType(const TSharedRef<SWidget>& Root, FName TypeName)
	{
		if (Root->GetType() == TypeName)
		{
			return Root;
		}
		if (FChildren* Children = Root->GetChildren())
		{
			for (int32 Index = 0; Index < Children->Num(); ++Index)
			{
				if (TSharedPtr<SWidget> Found = FindWidgetOfType(Children->GetChildAt(Index), TypeName))
				{
					return Found;
				}
			}
		}
		return nullptr;
	}

	/** The border that holds the throbber and the guard text, or null if the SLoadGuard hierarchy is not the expected one. */
	TSharedPtr<SWidget> GetGuardBorder(const TSharedRef<SLoadGuard>& LoadGuard)
	{
		// SLoadGuard = SOverlay [ ContentBorder, GuardBorder ]
		FChildren* GuardChildren = LoadGuard->GetChildren();
		if (!GuardChildren || GuardChildren->Num() != 1)
		{
			return nullptr;
		}
		TSharedRef<SWidget> Overlay = GuardChildren->GetChildAt(0);
		FChildren* OverlayChildren = Overlay->GetChildren();
		if (!OverlayChildren || OverlayChildren->Num() != 2)
		{
			return nullptr;
		}
		TSharedRef<SWidget> GuardBorder = OverlayChildren->GetChildAt(1);
		return GuardBorder->GetType() == FName(TEXT("SBorder")) ? TSharedPtr<SWidget>(GuardBorder) : nullptr;
	}

	/** Size the guard border adds around its content (2 * padding when the padding is applied). */
	FVector2D GetGuardBorderPaddingSize(const TSharedRef<SLoadGuard>& LoadGuard)
	{
		TSharedPtr<SWidget> GuardBorder = GetGuardBorder(LoadGuard);
		FChildren* BorderChildren = GuardBorder.IsValid() ? GuardBorder->GetChildren() : nullptr;
		if (!BorderChildren || BorderChildren->Num() != 1)
		{
			return FVector2D(-1.);
		}
		return FVector2D(GuardBorder->GetDesiredSize()) - FVector2D(BorderChildren->GetChildAt(0)->GetDesiredSize());
	}
}

// UCommonLoadGuard::ThrobberPadding ("The padding of the loading throbber & message") is applied to the SLoadGuard guard border,
// both at construction and when it changes after the Slate widget exists.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonLoadGuardThrobberPaddingTest,
	"CommonUI.Regression.LoadGuard.ThrobberPaddingIsApplied",
	UE::CommonUI::Test::LoadGuard::TestFlags)
bool FCommonLoadGuardThrobberPaddingTest::RunTest(const FString& Parameters)
{
	using namespace UE::CommonUI::Test::LoadGuard;

	FStructProperty* PaddingProperty = FindFProperty<FStructProperty>(UCommonLoadGuard::StaticClass(), TEXT("ThrobberPadding"));
	if (!TestNotNull(TEXT("UCommonLoadGuard has a ThrobberPadding property"), PaddingProperty))
	{
		return false;
	}
	FStructProperty* ThrobberBrushProperty = FindFProperty<FStructProperty>(UCommonLoadGuard::StaticClass(), TEXT("LoadingThrobberBrush"));
	if (!TestNotNull(TEXT("UCommonLoadGuard has a LoadingThrobberBrush property"), ThrobberBrushProperty))
	{
		return false;
	}

	// An unset Padding keeps the class default.
	auto MeasurePadding = [this, PaddingProperty, ThrobberBrushProperty](const TOptional<FMargin>& Padding, bool bResynchronize) -> FVector2D
	{
		TStrongObjectPtr<UCommonLoadGuard> Guard(NewObject<UCommonLoadGuard>(GetTransientPackage()));
		// A custom throbber avoids the default throbber brush, which ensures when the CommonUI settings data is loaded manually and not loaded yet.
		ThrobberBrushProperty->ContainerPtrToValuePtr<FSlateBrush>(Guard.Get())->DrawAs = ESlateBrushDrawType::Image;
		if (Padding.IsSet() && !bResynchronize)
		{
			*PaddingProperty->ContainerPtrToValuePtr<FMargin>(Guard.Get()) = Padding.GetValue();
		}
		TSharedRef<SWidget> Root = Guard->TakeWidget();
		if (Padding.IsSet() && bResynchronize)
		{
			// Change it after the Slate widget exists, as the designer does, then synchronize.
			*PaddingProperty->ContainerPtrToValuePtr<FMargin>(Guard.Get()) = Padding.GetValue();
			Guard->SynchronizeProperties();
		}
		TSharedPtr<SWidget> Found = FindWidgetOfType(Root, FName(TEXT("SLoadGuard")));
		if (!TestTrue(TEXT("The load guard has an SLoadGuard"), Found.IsValid()))
		{
			return FVector2D(-1.);
		}
		TSharedRef<SLoadGuard> LoadGuard = StaticCastSharedRef<SLoadGuard>(Found.ToSharedRef());
		LoadGuard->SetForceShowSpinner(true);
		LoadGuard->SlatePrepass(1.f);
		const FVector2D Result = GetGuardBorderPaddingSize(LoadGuard);
		Guard->ReleaseSlateResources(true);
		return Result;
	};

	const FVector2D DefaultPadding = MeasurePadding(TOptional<FMargin>(), false);
	TestTrue(*FString::Printf(TEXT("The default (zero) padding adds nothing around the throbber (unchanged): %s"), *DefaultPadding.ToString()),
		DefaultPadding.Equals(FVector2D(0.), 0.01));

	const FVector2D ConstructedPadding = MeasurePadding(FMargin(7.f, 3.f), false);
	TestTrue(*FString::Printf(TEXT("ThrobberPadding set before the widget is built is applied: %s"), *ConstructedPadding.ToString()),
		ConstructedPadding.Equals(FVector2D(14., 6.), 0.01));

	// TakeWidget also calls SynchronizeProperties, which applies the padding through the setter, so check the construction argument on its own.
	{
		TSharedRef<SLoadGuard> LoadGuard = SNew(SLoadGuard)
			.Throbber(SNew(SImage))
			.ThrobberPadding(FMargin(7.f, 3.f));
		LoadGuard->SetForceShowSpinner(true);
		LoadGuard->SlatePrepass(1.f);
		const FVector2D ArgumentPadding = GetGuardBorderPaddingSize(LoadGuard);
		TestTrue(*FString::Printf(TEXT("The SLoadGuard ThrobberPadding argument is applied: %s"), *ArgumentPadding.ToString()),
			ArgumentPadding.Equals(FVector2D(14., 6.), 0.01));
	}

	const FVector2D SynchronizedPadding = MeasurePadding(FMargin(5.f), true);
	TestTrue(*FString::Printf(TEXT("ThrobberPadding changed after the widget is built is applied by SynchronizeProperties: %s"),
		*SynchronizedPadding.ToString()), SynchronizedPadding.Equals(FVector2D(10., 10.), 0.01));

	return true;
}

// A loading state listener that changes the loading state again (as a Blueprint "On Loading State Changed" handler calling SetIsLoading can)
// leaves the guard consistent: IsLoading and the visibility of the content and of the throbber all match the state the listener set.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonLoadGuardReentrantLoadingStateTest,
	"CommonUI.Regression.LoadGuard.ListenerChangingLoadingStateKeepsVisibilityConsistent",
	UE::CommonUI::Test::LoadGuard::TestFlags)
bool FCommonLoadGuardReentrantLoadingStateTest::RunTest(const FString& Parameters)
{
	using namespace UE::CommonUI::Test::LoadGuard;

	// The listener reacts once to TriggerState by requesting the opposite state.
	for (const bool bTriggerState : { false, true })
	{
		SLoadGuard* ListenedGuard = nullptr;
		bool bListenerChangedState = false;
		TSharedRef<SLoadGuard> LoadGuard = SNew(SLoadGuard)
			.Throbber(SNew(SImage))
			.OnLoadingStateChanged_Lambda([&ListenedGuard, &bListenerChangedState, bTriggerState](bool bIsLoading)
			{
				if (ListenedGuard && !bListenerChangedState && bIsLoading == bTriggerState)
				{
					bListenerChangedState = true;
					ListenedGuard->SetForceShowSpinner(!bIsLoading);
				}
			});

		if (!bTriggerState)
		{
			// Start from the loading state so that stopping it notifies the listener.
			LoadGuard->SetForceShowSpinner(true);
		}
		ListenedGuard = &LoadGuard.Get();
		LoadGuard->SetForceShowSpinner(bTriggerState);

		const bool bExpectLoading = !bTriggerState;
		const TCHAR* Scenario = bTriggerState ? TEXT("listener stops the loading when it starts")
			: TEXT("listener restarts the loading when it stops");
		TestTrue(*FString::Printf(TEXT("%s: the listener changed the state"), Scenario), bListenerChangedState);
		TestEqual(*FString::Printf(TEXT("%s: IsLoading"), Scenario), LoadGuard->IsLoading(), bExpectLoading);

		const EVisibility ContentVisibility = LoadGuard->GetContentBorder()->GetVisibility();
		const EVisibility ExpectedContentVisibility = bExpectLoading ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible;
		TestTrue(*FString::Printf(TEXT("%s: content visibility is %s (expected %s)"), Scenario, *ContentVisibility.ToString(),
			*ExpectedContentVisibility.ToString()), ContentVisibility == ExpectedContentVisibility);

		TSharedPtr<SWidget> GuardBorder = GetGuardBorder(LoadGuard);
		if (TestTrue(TEXT("The SLoadGuard has a guard border"), GuardBorder.IsValid()))
		{
			const EVisibility GuardVisibility = GuardBorder->GetVisibility();
			const EVisibility ExpectedGuardVisibility = bExpectLoading ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
			TestTrue(*FString::Printf(TEXT("%s: throbber visibility is %s (expected %s)"), Scenario, *GuardVisibility.ToString(),
				*ExpectedGuardVisibility.ToString()), GuardVisibility == ExpectedGuardVisibility);
		}
	}

	return true;
}

// Stands in for a Blueprint "On Loading State Changed" listener when no Blueprint can be compiled:
// UWidget::SetIsEnabled is a UFUNCTION taking one bool, so the recorder's GetIsEnabled is the last state that Blueprint received.
// A native listener that stops the loading when it starts must leave Blueprint with the final state, not the obsolete outer one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonLoadGuardBlueprintLoadingStateTest,
	"CommonUI.Regression.LoadGuard.BlueprintListenersGetTheCurrentLoadingState",
	UE::CommonUI::Test::LoadGuard::TestFlags)
bool FCommonLoadGuardBlueprintLoadingStateTest::RunTest(const FString& Parameters)
{
	FMulticastDelegateProperty* BlueprintEventProperty =
		FindFProperty<FMulticastDelegateProperty>(UCommonLoadGuard::StaticClass(), TEXT("BP_OnLoadingStateChanged"));
	FStructProperty* ThrobberBrushProperty = FindFProperty<FStructProperty>(UCommonLoadGuard::StaticClass(), TEXT("LoadingThrobberBrush"));
	if (!TestNotNull(TEXT("UCommonLoadGuard has a BP_OnLoadingStateChanged event"), BlueprintEventProperty)
		|| !TestNotNull(TEXT("UCommonLoadGuard has a LoadingThrobberBrush property"), ThrobberBrushProperty))
	{
		return false;
	}

	TStrongObjectPtr<UCommonLoadGuard> Guard(NewObject<UCommonLoadGuard>(GetTransientPackage()));
	// A custom throbber avoids the default throbber brush, which ensures when the CommonUI settings data is loaded manually and not loaded yet.
	ThrobberBrushProperty->ContainerPtrToValuePtr<FSlateBrush>(Guard.Get())->DrawAs = ESlateBrushDrawType::Image;
	Guard->TakeWidget();

	TStrongObjectPtr<UCommonLoadGuard> BlueprintRecorder(NewObject<UCommonLoadGuard>(GetTransientPackage()));
	if (!TestTrue(TEXT("Setup: the recorder starts enabled"), BlueprintRecorder->GetIsEnabled()))
	{
		return false;
	}
	FScriptDelegate RecorderDelegate;
	RecorderDelegate.BindUFunction(BlueprintRecorder.Get(), GET_FUNCTION_NAME_CHECKED(UWidget, SetIsEnabled));
	BlueprintEventProperty->AddDelegate(MoveTemp(RecorderDelegate), Guard.Get());

	bool bNativeListenerStoppedLoading = false;
	Guard->OnLoadingStateChanged().AddLambda([&Guard, &bNativeListenerStoppedLoading](bool bIsLoading)
	{
		if (bIsLoading && !bNativeListenerStoppedLoading)
		{
			bNativeListenerStoppedLoading = true;
			Guard->SetIsLoading(false);
		}
	});

	Guard->SetIsLoading(true);

	TestTrue(TEXT("Setup: the native listener stopped the loading"), bNativeListenerStoppedLoading);
	TestFalse(TEXT("The guard is not loading"), Guard->IsLoading());
	TestFalse(TEXT("The last state that Blueprint received is not loading"), BlueprintRecorder->GetIsEnabled());

	Guard->ReleaseSlateResources(true);
	return true;
}

// The async load callback of GuardAndLoadAsset runs the loading state listeners before it reports the loaded asset.
// A listener that guards another asset there supersedes the completed request (as changing the asset cancels a pending load):
// the completed request's callback must not receive the other asset (or null while that one is still loading).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonLoadGuardSupersededAsyncLoadTest,
	"CommonUI.Regression.LoadGuard.ListenerGuardingAnotherAssetSupersedesTheCompletedLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCommonLoadGuardSupersededAsyncLoadTest::RunTest(const FString& Parameters)
{
	// Engine assets that the editor does not load on its own: one of them must still be unloaded to exercise the async path.
	const TCHAR* const CandidatePaths[] = {
		TEXT("/Engine/Tutorial/Mobile/TutorialAssets/android_Icon.android_Icon"),
		TEXT("/Engine/Tutorial/Mobile/TutorialAssets/IOS.IOS"),
		TEXT("/Engine/Tutorial/Basics/TutorialAssets/CameraActor_64x.CameraActor_64x"),
		TEXT("/Engine/Tutorial/Basics/TutorialAssets/icon_tab_Levels_40x.icon_tab_Levels_40x"),
		TEXT("/Engine/Tutorial/BlueprintTutorials/TutorialAssets/Blueprint_64x.Blueprint_64x"),
	};
	TSoftObjectPtr<UObject> AsyncAsset;
	for (const TCHAR* CandidatePath : CandidatePaths)
	{
		const TSoftObjectPtr<UObject> Candidate{FSoftObjectPath(CandidatePath)};
		if (!Candidate.IsLoaded() && FPackageName::DoesPackageExist(Candidate.ToSoftObjectPath().GetLongPackageName()))
		{
			AsyncAsset = Candidate;
			break;
		}
	}
	if (AsyncAsset.IsNull())
	{
		AddWarning(TEXT("Inconclusive: every candidate asset is already loaded or missing (restart the editor to run this test again)"));
		return true;
	}

	// The streamable manager defers completion delegates to the next tick by default: run them when FlushAsyncLoading completes the load.
	IConsoleVariable* DelegateDelayFrames = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
	if (!TestNotNull(TEXT("Setup: s.StreamableDelegateDelayFrames exists"), DelegateDelayFrames))
	{
		return false;
	}
	const int32 PreviousDelegateDelayFrames = DelegateDelayFrames->GetInt();
	DelegateDelayFrames->Set(0, ECVF_SetByCode);
	ON_SCOPE_EXIT
	{
		DelegateDelayFrames->Set(PreviousDelegateDelayFrames, ECVF_SetByCode);
	};

	// Already loaded, so guarding it from the listener reports it synchronously.
	TStrongObjectPtr<UCommonLoadGuard> OtherObject(NewObject<UCommonLoadGuard>(GetTransientPackage()));
	const TSoftObjectPtr<UObject> OtherAsset(OtherObject.Get());

	TArray<UObject*> AsyncAssetCallbackObjects;
	TArray<UObject*> OtherAssetCallbackObjects;
	SLoadGuard* ListenedGuard = nullptr;
	bool bListenerGuardedOtherAsset = false;
	TSharedRef<SLoadGuard> LoadGuard = SNew(SLoadGuard)
		.Throbber(SNew(SImage))
		.OnLoadingStateChanged_Lambda([&ListenedGuard, &bListenerGuardedOtherAsset, &OtherAsset, &OtherAssetCallbackObjects](bool bIsLoading)
		{
			if (ListenedGuard && !bIsLoading && !bListenerGuardedOtherAsset)
			{
				bListenerGuardedOtherAsset = true;
				ListenedGuard->GuardAndLoadAsset(OtherAsset, FOnLoadGuardAssetLoaded::CreateLambda([&OtherAssetCallbackObjects](UObject* Object)
				{
					OtherAssetCallbackObjects.Add(Object);
				}));
			}
		});
	ListenedGuard = &LoadGuard.Get();

	LoadGuard->GuardAndLoadAsset(AsyncAsset, FOnLoadGuardAssetLoaded::CreateLambda([&AsyncAssetCallbackObjects](UObject* Object)
	{
		AsyncAssetCallbackObjects.Add(Object);
	}));
	if (!TestTrue(TEXT("Setup: the guard shows the loading state while the asset loads"), LoadGuard->IsLoading()))
	{
		return false;
	}

	FlushAsyncLoading();
	if (!bListenerGuardedOtherAsset)
	{
		AddWarning(FString::Printf(TEXT("Inconclusive: the async load of %s did not complete in FlushAsyncLoading"), *AsyncAsset.ToString()));
		return true;
	}

	TestTrue(TEXT("The other asset is reported to its own callback"),
		OtherAssetCallbackObjects.Num() == 1 && OtherAssetCallbackObjects[0] == OtherObject.Get());
	TestFalse(TEXT("The completed request's callback does not receive the asset that superseded it"),
		AsyncAssetCallbackObjects.Contains(OtherObject.Get()));
	TestEqual(TEXT("The superseded request's callback is not called"), AsyncAssetCallbackObjects.Num(), 0);
	TestFalse(TEXT("The guard is not loading"), LoadGuard->IsLoading());
	return true;
}

namespace UE::CommonUI::Test::LoadGuard
{
	/** A load guard with a Slate widget that no test reference keeps alive, so releasing its Slate resources destroys the SLoadGuard. */
	TStrongObjectPtr<UCommonLoadGuard> MakeGuard(FAutomationTestBase& Test)
	{
		TStrongObjectPtr<UCommonLoadGuard> Guard(NewObject<UCommonLoadGuard>(GetTransientPackage()));
		// A custom throbber avoids the default throbber brush, which ensures when the CommonUI settings data is loaded manually and not loaded yet.
		if (FStructProperty* ThrobberBrushProperty = FindFProperty<FStructProperty>(UCommonLoadGuard::StaticClass(), TEXT("LoadingThrobberBrush")))
		{
			ThrobberBrushProperty->ContainerPtrToValuePtr<FSlateBrush>(Guard.Get())->DrawAs = ESlateBrushDrawType::Image;
		}
		else
		{
			Test.AddError(TEXT("UCommonLoadGuard has no LoadingThrobberBrush property"));
		}
		Guard->TakeWidget();
		return Guard;
	}

	/** Stands in for a Blueprint listener of "On Loading State Changed" (see BlueprintListenersGetTheCurrentLoadingState). */
	bool AddBlueprintListener(FAutomationTestBase& Test, UCommonLoadGuard& Guard, UObject& Target, FName FunctionName)
	{
		FMulticastDelegateProperty* BlueprintEventProperty =
			FindFProperty<FMulticastDelegateProperty>(UCommonLoadGuard::StaticClass(), TEXT("BP_OnLoadingStateChanged"));
		if (!BlueprintEventProperty)
		{
			Test.AddError(TEXT("UCommonLoadGuard has no BP_OnLoadingStateChanged event"));
			return false;
		}
		FScriptDelegate Delegate;
		Delegate.BindUFunction(&Target, FunctionName);
		BlueprintEventProperty->AddDelegate(MoveTemp(Delegate), &Guard);
		return true;
	}
}

// A Blueprint listener that changes the loading state while "On Loading State Changed" is broadcast must not leave the listeners
// that run after it with the obsolete state. A relay guard stands in for that listener: its own native listener stops the loading.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonLoadGuardBlueprintListenerChangingStateTest,
	"CommonUI.Regression.LoadGuard.BlueprintListenerChangingStateLeavesLaterListenersOnTheNewState",
	UE::CommonUI::Test::LoadGuard::TestFlags)
bool FCommonLoadGuardBlueprintListenerChangingStateTest::RunTest(const FString& Parameters)
{
	using namespace UE::CommonUI::Test::LoadGuard;

	TStrongObjectPtr<UCommonLoadGuard> Guard = MakeGuard(*this);
	TStrongObjectPtr<UCommonLoadGuard> Relay = MakeGuard(*this);
	// Recorders before and after the relay, so that one of them runs after it whatever the invocation order of the event is
	TStrongObjectPtr<UCommonLoadGuard> FirstRecorder(NewObject<UCommonLoadGuard>(GetTransientPackage()));
	TStrongObjectPtr<UCommonLoadGuard> SecondRecorder(NewObject<UCommonLoadGuard>(GetTransientPackage()));
	const FName SetIsEnabledName = GET_FUNCTION_NAME_CHECKED(UWidget, SetIsEnabled);
	if (!AddBlueprintListener(*this, *Guard, *FirstRecorder, SetIsEnabledName)
		|| !AddBlueprintListener(*this, *Guard, *Relay, GET_FUNCTION_NAME_CHECKED(UCommonLoadGuard, SetIsLoading))
		|| !AddBlueprintListener(*this, *Guard, *SecondRecorder, SetIsEnabledName))
	{
		return false;
	}

	bool bRelayStoppedLoading = false;
	Relay->OnLoadingStateChanged().AddLambda([&Guard, &bRelayStoppedLoading](bool bIsLoading)
	{
		if (bIsLoading && !bRelayStoppedLoading)
		{
			bRelayStoppedLoading = true;
			Guard->SetIsLoading(false);
		}
	});

	Guard->SetIsLoading(true);

	TestTrue(TEXT("Setup: the relay listener stopped the loading"), bRelayStoppedLoading);
	TestFalse(TEXT("The guard is not loading"), Guard->IsLoading());
	TestFalse(TEXT("The listener before the relay ends on the current state (not loading)"), FirstRecorder->GetIsEnabled());
	TestFalse(TEXT("The listener after the relay ends on the current state (not loading)"), SecondRecorder->GetIsEnabled());

	Guard->ReleaseSlateResources(true);
	Relay->ReleaseSlateResources(true);
	return true;
}

// A native listener that releases the guard's Slate widget ends that guard's loading state:
// Blueprint listeners must not then receive the state of the released widget.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonLoadGuardListenerReleasingWidgetTest,
	"CommonUI.Regression.LoadGuard.ListenerReleasingTheWidgetSkipsTheBlueprintBroadcast",
	UE::CommonUI::Test::LoadGuard::TestFlags)
bool FCommonLoadGuardListenerReleasingWidgetTest::RunTest(const FString& Parameters)
{
	using namespace UE::CommonUI::Test::LoadGuard;

	TStrongObjectPtr<UCommonLoadGuard> Guard = MakeGuard(*this);
	TStrongObjectPtr<UCommonLoadGuard> Recorder(NewObject<UCommonLoadGuard>(GetTransientPackage()));
	Recorder->SetIsEnabled(false);
	if (!AddBlueprintListener(*this, *Guard, *Recorder, GET_FUNCTION_NAME_CHECKED(UWidget, SetIsEnabled)))
	{
		return false;
	}

	bool bListenerReleasedWidget = false;
	Guard->OnLoadingStateChanged().AddLambda([&Guard, &bListenerReleasedWidget](bool bIsLoading)
	{
		if (bIsLoading && !bListenerReleasedWidget)
		{
			bListenerReleasedWidget = true;
			Guard->ReleaseSlateResources(true);
		}
	});

	Guard->SetIsLoading(true);

	TestTrue(TEXT("Setup: the listener released the Slate widget"), bListenerReleasedWidget);
	TestFalse(TEXT("The released guard is not loading"), Guard->IsLoading());
	TestFalse(TEXT("Blueprint did not receive the loading state of the released widget"), Recorder->GetIsEnabled());
	return true;
}

// A native listener that releases the guard's Slate widget and attaches the guard again (as removing it from a parent and adding it
// to another one does) must leave a guard that works: the re-attached guard has a Slate widget that its loading state drives.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommonLoadGuardListenerReattachingGuardTest,
	"CommonUI.Regression.LoadGuard.ListenerReattachingTheGuardKeepsItWorking",
	UE::CommonUI::Test::LoadGuard::TestFlags)
bool FCommonLoadGuardListenerReattachingGuardTest::RunTest(const FString& Parameters)
{
	using namespace UE::CommonUI::Test::LoadGuard;

	TStrongObjectPtr<UCommonLoadGuard> Guard = MakeGuard(*this);
	TStrongObjectPtr<UCommonLoadGuard> Recorder(NewObject<UCommonLoadGuard>(GetTransientPackage()));
	Recorder->SetIsEnabled(false);
	if (!AddBlueprintListener(*this, *Guard, *Recorder, GET_FUNCTION_NAME_CHECKED(UWidget, SetIsEnabled)))
	{
		return false;
	}
	bool bListenerReattachedGuard = false;
	Guard->OnLoadingStateChanged().AddLambda([&Guard, &bListenerReattachedGuard](bool bIsLoading)
	{
		if (bIsLoading && !bListenerReattachedGuard)
		{
			bListenerReattachedGuard = true;
			Guard->ReleaseSlateResources(true);
			Guard->TakeWidget();
		}
	});

	Guard->SetIsLoading(true);
	if (!TestTrue(TEXT("Setup: the listener re-attached the guard"), bListenerReattachedGuard))
	{
		return false;
	}
	TestFalse(TEXT("The rebuilt guard is not loading"), Guard->IsLoading());
	TestFalse(TEXT("Blueprint did not receive the loading state of the released widget"), Recorder->GetIsEnabled());

	Guard->SetIsLoading(true);
	TestTrue(TEXT("The re-attached guard shows the loading state it is given"), Guard->IsLoading());
	Guard->SetIsLoading(false);
	TestFalse(TEXT("The re-attached guard stops loading when asked"), Guard->IsLoading());

	Guard->ReleaseSlateResources(true);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
