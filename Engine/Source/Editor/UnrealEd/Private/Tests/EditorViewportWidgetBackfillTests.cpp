// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "EditorViewportClient.h"
#include "PreviewScene.h"
#include "SEditorViewport.h"
#include "Slate/SceneViewport.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"

namespace UE::Editor::Tests
{
	/** Hosts a client created before the widget, the way FBaseAssetToolkit and SAssetEditorViewport do. */
	class SEditorViewportWidgetBackfillTestViewport : public SEditorViewport
	{
	public:
		SLATE_BEGIN_ARGS(SEditorViewportWidgetBackfillTestViewport) {}
			SLATE_ARGUMENT(TSharedPtr<FEditorViewportClient>, EditorViewportClient)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			ProvidedClient = InArgs._EditorViewportClient;
			SEditorViewport::Construct(SEditorViewport::FArguments());
		}

	protected:
		virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override
		{
			return ProvidedClient.ToSharedRef();
		}

	private:
		TSharedPtr<FEditorViewportClient> ProvidedClient;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEditorViewportWidgetBackfillTest, "Editor.Viewport.EditorViewportWidgetBackfill",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	bool FEditorViewportWidgetBackfillTest::RunTest(const FString& Parameters)
	{
		// Each viewport owns a scene viewport holding its client, so the widgets go first, then the clients, then the scenes.
		TUniquePtr<FPreviewScene> WidgetlessScene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues());
		TUniquePtr<FPreviewScene> PresetScene = MakeUnique<FPreviewScene>(FPreviewScene::ConstructionValues());
		{
			TSharedPtr<FEditorViewportClient> WidgetlessClient = MakeShared<FEditorViewportClient>(nullptr, WidgetlessScene.Get());
			TestFalse(TEXT("A client constructed without a widget starts with none"), WidgetlessClient->GetEditorViewportWidget().IsValid());

			TSharedPtr<SEditorViewportWidgetBackfillTestViewport> FirstViewport = SNew(SEditorViewportWidgetBackfillTestViewport)
				.EditorViewportClient(WidgetlessClient);
			TestTrue(TEXT("The viewport constructed around a widget-less client becomes its widget"),
				WidgetlessClient->GetEditorViewportWidget() == StaticCastSharedPtr<SEditorViewport>(FirstViewport));

			TSharedPtr<FEditorViewportClient> PresetClient = MakeShared<FEditorViewportClient>(nullptr, PresetScene.Get(), FirstViewport);
			TSharedPtr<SEditorViewportWidgetBackfillTestViewport> SecondViewport = SNew(SEditorViewportWidgetBackfillTestViewport)
				.EditorViewportClient(PresetClient);
			TestTrue(TEXT("A client constructed with a widget keeps it when another viewport is constructed around it"),
				PresetClient->GetEditorViewportWidget() == StaticCastSharedPtr<SEditorViewport>(FirstViewport));

			SecondViewport.Reset();
			FirstViewport.Reset();
			TestFalse(TEXT("A destroyed viewport no longer counts as the client's widget"), WidgetlessClient->GetEditorViewportWidget().IsValid());

			TSharedPtr<SEditorViewportWidgetBackfillTestViewport> RefillViewport = SNew(SEditorViewportWidgetBackfillTestViewport)
				.EditorViewportClient(WidgetlessClient);
			TestTrue(TEXT("A viewport constructed around the client after its widget was destroyed becomes its widget"),
				WidgetlessClient->GetEditorViewportWidget() == StaticCastSharedPtr<SEditorViewport>(RefillViewport));

			// The reverse edge follows the association, so it must go when the scene viewport lets go of the client
			// even though the widget itself is still alive, and come back when the client is associated again.
			TSharedPtr<FSceneViewport> RefillSceneViewport = RefillViewport->GetSceneViewport();
			RefillSceneViewport->SetViewportClient(nullptr);
			TestFalse(TEXT("Disassociating the client from its viewport clears its widget"), WidgetlessClient->GetEditorViewportWidget().IsValid());

			RefillSceneViewport->SetViewportClient(WidgetlessClient);
			TestTrue(TEXT("Associating the client with the viewport again restores its widget"),
				WidgetlessClient->GetEditorViewportWidget() == StaticCastSharedPtr<SEditorViewport>(RefillViewport));

			// SEditorViewport checks that it holds the last reference to its scene viewport when it is destroyed.
			RefillSceneViewport.Reset();

			PresetClient = MakeShared<FEditorViewportClient>(nullptr, PresetScene.Get(), RefillViewport);
			TSharedPtr<SEditorViewportWidgetBackfillTestViewport> PresetHostViewport = SNew(SEditorViewportWidgetBackfillTestViewport)
				.EditorViewportClient(PresetClient);
			PresetHostViewport->GetSceneViewport()->SetViewportClient(nullptr);
			TestTrue(TEXT("Disassociating a client never clears a widget it was given at construction"),
				PresetClient->GetEditorViewportWidget() == StaticCastSharedPtr<SEditorViewport>(RefillViewport));

			PresetHostViewport.Reset();
			RefillViewport.Reset();
			PresetClient.Reset();
			WidgetlessClient.Reset();
		}
		PresetScene.Reset();
		WidgetlessScene.Reset();
		return true;
	}
}

#endif // WITH_AUTOMATION_TESTS
