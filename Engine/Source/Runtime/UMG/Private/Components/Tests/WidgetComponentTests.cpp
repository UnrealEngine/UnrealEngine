// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/WidgetComponent.h"
#include "Input/HittestGrid.h"
#include "Input/VirtualPointerPosition.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/ArrangedWidget.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SViewport.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::UMG::Private::WidgetComponentTests
{
	/** Gives the tests access to the protected hit tester registration of UWidgetComponent. */
	struct FWidgetComponentAccess : public UWidgetComponent
	{
		static void EnableHardwareInput(UWidgetComponent& Component)
		{
			Component.*(&FWidgetComponentAccess::bReceiveHardwareInput) = true;
		}

		static void RegisterHitTester(UWidgetComponent& Component, const TSharedPtr<SViewport>& Viewport)
		{
			(Component.*(&FWidgetComponentAccess::RegisterHitTesterWithViewport))(Viewport);
		}

		static void UnregisterHitTester(UWidgetComponent& Component, const TSharedPtr<SViewport>& Viewport)
		{
			(Component.*(&FWidgetComponentAccess::UnregisterHitTesterWithViewport))(Viewport);
		}
	};

	/** A custom hit test path installed by another system. */
	class FForeignHitTestPath : public ICustomHitTestPath
	{
	public:
		virtual TArray<FWidgetAndPointer> GetBubblePathAndVirtualCursors(const FGeometry& InGeometry, FVector2D DesktopSpaceCoordinate, bool bIgnoreEnabledStatus) const override
		{
			return TArray<FWidgetAndPointer>();
		}

		virtual void ArrangeCustomHitTestChildren(FArrangedChildren& ArrangedChildren) const override
		{
		}

		virtual TOptional<FVirtualPointerPosition> TranslateMouseCoordinateForCustomHitTestChild(const SWidget& ChildWidget, const FGeometry& MyGeometry, const FVector2D ScreenSpaceMouseCoordinate, const FVector2D LastScreenSpaceMouseCoordinate) const override
		{
			return TOptional<FVirtualPointerPosition>();
		}
	};
}

// SetCylinderArcAngle enforces the property's ClampMin of 1, as the cylinder radius divides by the angle.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWidgetComponentCylinderArcAngleIsClampedTest,
		"System.Engine.UMG.Components.WidgetComponent.CylinderArcAngleIsClamped",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWidgetComponentCylinderArcAngleIsClampedTest::RunTest(const FString& Parameters)
{
	TStrongObjectPtr<UWidgetComponent> WidgetComponent(NewObject<UWidgetComponent>(GetTransientPackage()));
	WidgetComponent->SetCylinderArcAngle(0.0);
	TestTrue(TEXT("An arc angle of 0 is clamped to the property minimum"), WidgetComponent->GetCylinderArcAngle() >= 1.0);
	WidgetComponent->SetCylinderArcAngle(90.0);
	TestEqual(TEXT("A valid arc angle is kept"), WidgetComponent->GetCylinderArcAngle(), 90.0);
	return true;
}

// Registering and unregistering a widget component leaves a hit test path installed by another system untouched.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWidgetComponentKeepsForeignHitTestPathTest,
		"System.Engine.UMG.Components.WidgetComponent.HitTesterKeepsForeignHitTestPath",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWidgetComponentKeepsForeignHitTestPathTest::RunTest(const FString& Parameters)
{
	using UE::UMG::Private::WidgetComponentTests::FWidgetComponentAccess;

	TStrongObjectPtr<UWidgetComponent> WidgetComponent(NewObject<UWidgetComponent>(GetTransientPackage()));
	FWidgetComponentAccess::EnableHardwareInput(*WidgetComponent);

	const TSharedRef<SViewport> Viewport = SNew(SViewport);
	const TSharedPtr<ICustomHitTestPath> ForeignHitTestPath = MakeShared<UE::UMG::Private::WidgetComponentTests::FForeignHitTestPath>();
	Viewport->SetCustomHitTestPath(ForeignHitTestPath);

	FWidgetComponentAccess::RegisterHitTester(*WidgetComponent, Viewport);
	TestTrue(TEXT("Registering keeps the foreign hit test path"), Viewport->GetCustomHitTestPath() == ForeignHitTestPath);

	FWidgetComponentAccess::UnregisterHitTester(*WidgetComponent, Viewport);
	TestTrue(TEXT("Unregistering keeps the foreign hit test path"), Viewport->GetCustomHitTestPath() == ForeignHitTestPath);
	return true;
}

// A widget component installs its own hit test path on a viewport without one, and removes it when the last component unregisters.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWidgetComponentOwnsItsHitTestPathTest,
		"System.Engine.UMG.Components.WidgetComponent.HitTesterInstallsAndRemovesItsHitTestPath",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FWidgetComponentOwnsItsHitTestPathTest::RunTest(const FString& Parameters)
{
	using UE::UMG::Private::WidgetComponentTests::FWidgetComponentAccess;

	TStrongObjectPtr<UWidgetComponent> WidgetComponent(NewObject<UWidgetComponent>(GetTransientPackage()));
	FWidgetComponentAccess::EnableHardwareInput(*WidgetComponent);

	const TSharedRef<SViewport> Viewport = SNew(SViewport);
	FWidgetComponentAccess::RegisterHitTester(*WidgetComponent, Viewport);
	TestTrue(TEXT("Registering installs a hit test path"), Viewport->GetCustomHitTestPath().IsValid());

	FWidgetComponentAccess::UnregisterHitTester(*WidgetComponent, Viewport);
	TestFalse(TEXT("Unregistering the last component removes the hit test path"), Viewport->GetCustomHitTestPath().IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
