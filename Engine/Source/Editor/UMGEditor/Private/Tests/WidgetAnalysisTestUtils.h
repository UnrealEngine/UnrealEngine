// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/UserWidget.h"
#include "UMGEditorTestFlags.h"
#include "UObject/Package.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditorSubsystem.h"

namespace UE::UMGEditor::Tests
{
	/** Creates an empty, unregistered widget blueprint under Folder named NamePrefix + InOutCounter (incremented). */
	inline UWidgetBlueprint* MakeEmptyWidgetBlueprintForTest(
		const TCHAR* NamePrefix, int32& InOutCounter, const FString& Folder = TestMountPoint)
	{
		const FString Name = FString::Printf(TEXT("%s%d"), NamePrefix, InOutCounter++);
		UPackage* Package = CreatePackage(*(Folder / Name));

		return UWidgetBlueprintEditorSubsystem::CreateWidgetBlueprint(
			Package, FName(*Name), BPTYPE_Normal,
			UUserWidget::StaticClass(), nullptr, NAME_None, /*bRegisterAndCompile=*/false);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
