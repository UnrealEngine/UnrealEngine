// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Navigation/WidgetNavigationSimulation.h"

#include "Application/SlateWindowHelper.h"
#include "Framework/Application/SlateApplication.h"
#include "ISlateReflectorModule.h"
#include "Layout/WidgetPath.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Types/ReflectionMetadata.h"
#include "WidgetBlueprintEditorUtils.h"
#include "Widgets/SVirtualWindow.h"

namespace UE::UMGEditor::Private
{
	TArray<FSlateNavigationEventSimulator::FSimulationResult> SimulateDesignerNavigation(TSharedRef<SWidget> Content, int32 UserIndex, ENavigationGenesis Genesis, TOptional<EUINavigation> Direction)
	{
		TArray<FSlateNavigationEventSimulator::FSimulationResult> SimulationResult;
		if (!FSlateApplication::IsInitialized() || !FApp::CanEverRender())
		{
			return SimulationResult;
		}

		// The simulator needs a hit test grid, which only a window can build.
		const FVector2D WidgetSize{ 1024, 1024 };
		const float Scale = 1.f;
		const float DeltaTime = 0.1f;

		TSharedPtr<SWidget> OldParent = Content->GetParentWidget();
		TSharedRef<SVirtualWindow> VirtualWindow = SNew(SVirtualWindow)
			.Size(WidgetSize);
		VirtualWindow->AddMetadata<FReflectionMetaData>(MakeShared<FReflectionMetaData>(TEXT("Simulation Window"), nullptr, nullptr, nullptr));
		VirtualWindow->SetContent(Content);

		FWidgetBlueprintEditorUtils::UpdateHittestGrid(VirtualWindow->GetHittestGrid(), VirtualWindow, Scale, WidgetSize, DeltaTime);

		FWidgetPath FoundWidgetPath;
		{
			TArray<TSharedRef<SWindow>> SearchWindow;
			SearchWindow.Add(VirtualWindow);
			FSlateWindowHelper::FindPathToWidget(SearchWindow, Content, FoundWidgetPath);
		}

		if (FoundWidgetPath.IsValid())
		{
			FSlateNavigationEventSimulator* Simulator = FModuleManager::LoadModuleChecked<ISlateReflectorModule>(TEXT("SlateReflector")).GetNavigationEventSimulator();
			check(Simulator);
			if (Direction.IsSet())
			{
				SimulationResult = Simulator->SimulateForEachWidgets(FoundWidgetPath, UserIndex, Genesis, Direction.GetValue());
			}
			else
			{
				SimulationResult = Simulator->SimulateForEachWidgets(FoundWidgetPath, UserIndex, Genesis, FSlateNavigationEventSimulator::ENavigationStyle::FourCardinalDirections);
			}
		}

		if (OldParent.IsValid())
		{
			Content->AssignParentWidget(OldParent);
		}
		return SimulationResult;
	}
} // namespace UE::UMGEditor::Private
