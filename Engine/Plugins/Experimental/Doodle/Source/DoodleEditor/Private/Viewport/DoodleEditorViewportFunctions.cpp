// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Viewport/DoodleEditorViewportFunctions.h"
#include "DoodleEditorModule.h"
#include "DoodleEditorToolboxContext.h"
#include "DoodleEditorViewportContext.h"
#include "DoodleEditorViewportIntegration.h"
#include "Engine/EngineTypes.h"
#include "Misc/AssertionMacros.h"
#include "Modes/DoodleEditorContext.h"
#include "Modes/DoodleEditorDefaultMode.h"
#include "Modules/ModuleManager.h"
#include "SEditorViewport.h"
#include "Share/DoodleEditorShareRequest.h"
#include "ViewportToolbar/UnrealEdViewportToolbar.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"
#include "Widgets/SDoodleEditorOverlay.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

TSharedPtr<FEditorViewportIntegration> GetEditorViewportIntegration()
{
	const FEditorModule& EditorModule = FModuleManager::LoadModuleChecked<FEditorModule>(UE_MODULE_NAME);
	return EditorModule.GetEditorViewportIntegration();
}

} // Anonymous namespace
} // Private

TSharedRef<IEditorContext> MakeViewportEditorContext(TSharedRef<SEditorViewport> InEditorViewport, UObject* InProviderScope)
{
	UUnrealEdViewportToolbarContext* const ToolbarContext = UE::UnrealEd::CreateViewportToolbarDefaultContext(InEditorViewport);
	if (InProviderScope)
	{
		return MakeShared<FViewportContext>(ToolbarContext, InProviderScope);
	}
	return MakeShared<FViewportContext>(ToolbarContext);
}

TSharedPtr<SEditorOverlay> OpenViewportOverlay(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<FEditorViewportIntegration> EditorViewportIntegration = Private::GetEditorViewportIntegration())
	{
		return EditorViewportIntegration->OpenOverlay(InEditorViewport);
	}
	return nullptr;
}

TSharedPtr<SEditorOverlay> OpenViewportOverlay(TSharedPtr<SEditorViewport> InEditorViewport, FViewportOverlayArgs InArgs)
{
	if (const TSharedPtr<FEditorViewportIntegration> EditorViewportIntegration = Private::GetEditorViewportIntegration())
	{
		return EditorViewportIntegration->OpenOverlay(InEditorViewport, MoveTemp(InArgs));
	}
	return nullptr;
}

void SetViewportOverlayHost(TSharedPtr<SEditorViewport> InEditorViewport, FViewportOverlayArgs InArgs)
{
	if (const TSharedPtr<FEditorViewportIntegration> EditorViewportIntegration = Private::GetEditorViewportIntegration())
	{
		EditorViewportIntegration->SetOverlayHost(InEditorViewport, MoveTemp(InArgs));
	}
}

void ClearViewportOverlayHost(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<FEditorViewportIntegration> EditorViewportIntegration = Private::GetEditorViewportIntegration())
	{
		EditorViewportIntegration->ClearOverlayHost(InEditorViewport);
	}
}

bool CloseViewportOverlay(TSharedPtr<SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<FEditorViewportIntegration> EditorViewportIntegration = Private::GetEditorViewportIntegration())
	{
		return EditorViewportIntegration->CloseOverlay(InEditorViewport);
	}
	return false;
}

TSharedPtr<SEditorOverlay> FindViewportOverlay(TSharedPtr<const SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<const FEditorViewportIntegration> EditorViewportIntegration = Private::GetEditorViewportIntegration())
	{
		return EditorViewportIntegration->FindOverlay(InEditorViewport);
	}
	return nullptr;
}

const FDoodleScene* FindViewportScratchScene(TSharedPtr<const SEditorViewport> InEditorViewport)
{
	if (const TSharedPtr<const SEditorOverlay> EditorOverlay = FindViewportOverlay(InEditorViewport))
	{
		if (const TSharedPtr<const FDefaultMode> DefaultMode = EditorOverlay->FindMode<FDefaultMode>())
		{
			return DefaultMode->GetScratchScene();
		}
	}
	return nullptr;
}

TSharedPtr<SEditorViewport> FindEditorViewport(const FShareRequest& InRequest)
{
	if (const UDoodleEditorToolboxContext* ToolboxContext = InRequest.GetContext())
	{
		if (const UUnrealEdViewportToolbarContext* const ViewportContext = ToolboxContext->FindOverlayContext<UUnrealEdViewportToolbarContext>())
		{
			return ViewportContext->Viewport.Pin();
		}
	}
	return nullptr;
}

TSharedPtr<SEditorViewport> FindEditorViewport(const IEditorContext& InContext)
{
	if (const UUnrealEdViewportToolbarContext* const ViewportContext = InContext.FindContextObject<UUnrealEdViewportToolbarContext>())
	{
		return ViewportContext->Viewport.Pin();
	}
	return nullptr;
}

ESizeMode GetViewportSizeMode(EAspectRatioAxisConstraint InAxisConstraint, FIntPoint InViewportSize)
{
	switch (InAxisConstraint)
	{
	case AspectRatio_MaintainYFOV:
		return ESizeMode::FitHeight;

	case AspectRatio_MaintainXFOV:
		return ESizeMode::FitWidth;

	case AspectRatio_MajorAxisFOV:
		return InViewportSize.X > InViewportSize.Y
			? ESizeMode::FitWidth
			: ESizeMode::FitHeight;

	default:
		break;
	}

	ensureMsgf(0, TEXT("Unable to determine the Doodle Canvas size mode. Is there an unhandled AspectRatioAxisConstraint entry?"));
	return ESizeMode::Fit;
}

} // UE::Doodle
