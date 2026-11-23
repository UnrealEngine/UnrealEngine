// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/WidgetAnimation.h"
#include "Animation/MovieScene2DTransformSection.h"
#include "Animation/MovieSceneWidgetMaterialTrack.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/Image.h"
#include "Editor.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "MovieScene.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tests/TestAssetSandbox.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "WidgetAnimationToolset.h"
#include "WidgetBlueprint.h"
#include "WidgetBlueprintEditor.h"
#include "WidgetBlueprintEditorSubsystem.h"

BEGIN_DEFINE_SPEC(FWidgetAnimationToolsetSpec, "AIAssistant.Toolsets.WidgetAnimationToolset.WidgetAnimationToolsetSpec",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	// Where Widget Blueprint fixtures are created
	TUniquePtr<FTestAssetSandbox> Sandbox;
	TStrongObjectPtr<UMovieSceneWidgetMaterialTrack> MaterialTrack;
END_DEFINE_SPEC(FWidgetAnimationToolsetSpec)

void FWidgetAnimationToolsetSpec::Define()
{
	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FTestAssetSandbox>(TEXT("WidgetAnimationToolsetSpecTemp"));
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});

	It(TEXT("RemoveWidgetAnimation refreshes the animation list of an open Widget Blueprint editor"), [this]()
	{
		if (GIsBuildMachine || !FApp::CanEverRender())
		{
			AddInfo(TEXT("Skipping: opening a Widget Blueprint editor requires an active editor UI."));
			return;
		}

		UAssetEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!TestNotNull("AssetEditorSubsystem", Subsystem))
		{
			return;
		}

		const FString Name = FTestAssetSandbox::UniqueName(TEXT("WBP_RemoveAnimation"));
		UWidgetBlueprint* WidgetBlueprint = UWidgetBlueprintEditorSubsystem::CreateWidgetBlueprint(
			CreatePackage(*(Sandbox->Folder() / Name)), FName(*Name), BPTYPE_Normal, UUserWidget::StaticClass());
		if (!TestNotNull("WidgetBlueprint", WidgetBlueprint))
		{
			return;
		}

		ON_SCOPE_EXIT { Subsystem->CloseAllEditorsForAsset(WidgetBlueprint); };

		UWidgetAnimation* Animation = UWidgetAnimationToolset::CreateWidgetAnimation(WidgetBlueprint, TEXT("Anim")).Animation;
		Subsystem->OpenEditorForAsset(WidgetBlueprint);
		FWidgetBlueprintEditor* Editor = static_cast<FWidgetBlueprintEditor*>(Subsystem->FindEditorForAsset(WidgetBlueprint, /*bFocusIfOpen=*/false));
		if (!TestNotNull("Animation", Animation) || !TestNotNull("WidgetBlueprintEditor", Editor))
		{
			return;
		}

		int32 AnimationListUpdates = 0;
		const FDelegateHandle Handle = Editor->OnWidgetAnimationsUpdated.AddLambda([&AnimationListUpdates]() { ++AnimationListUpdates; });
		ON_SCOPE_EXIT { Editor->OnWidgetAnimationsUpdated.Remove(Handle); };

		TestTrue("removal succeeds", UWidgetAnimationToolset::RemoveWidgetAnimation(WidgetBlueprint, Animation));
		TestTrue("open editor's animation list was told to refresh", AnimationListUpdates > 0);
	});

	Describe("GetWidgetAnimationBindingInfos", [this]()
	{
		It("names the bound widget and flags a binding whose widget was removed", [this]()
		{
			const FString Name = FTestAssetSandbox::UniqueName(TEXT("WBP_BindingInfos"));
			UWidgetBlueprint* WidgetBlueprint = UWidgetBlueprintEditorSubsystem::CreateWidgetBlueprint(
				CreatePackage(*(Sandbox->Folder() / Name)), FName(*Name), BPTYPE_Normal, UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
			if (!TestNotNull("WidgetBlueprint", WidgetBlueprint))
			{
				return;
			}

			FText Error;
			UWidget* Icon = UWidgetBlueprintEditorSubsystem::CreateWidgetFromClass(WidgetBlueprint, UImage::StaticClass(), false, Error);
			if (!TestNotNull("Icon", Icon))
			{
				return;
			}
			TestTrue("icon added to the tree", UWidgetBlueprintEditorSubsystem::AddWidget(WidgetBlueprint, Icon, WidgetBlueprint->WidgetTree->RootWidget, 0, Error));

			UWidgetAnimation* Animation = UWidgetAnimationToolset::CreateWidgetAnimation(WidgetBlueprint, TEXT("Anim")).Animation;
			if (!TestNotNull("Animation", Animation))
			{
				return;
			}
			const FMovieSceneBindingProxy Proxy = UWidgetAnimationToolset::AddWidgetToAnimation(WidgetBlueprint, Animation, Icon);

			TArray<FWidgetAnimationBindingInfo> Infos = UWidgetAnimationToolset::GetWidgetAnimationBindingInfos(WidgetBlueprint, Animation);
			TestEqual("one binding", Infos.Num(), 1);
			if (Infos.Num() == 1)
			{
				TestEqual("binding id matches", Infos[0].Binding.BindingID, Proxy.BindingID);
				TestEqual("widget name", Infos[0].WidgetName, Icon->GetFName());
				TestFalse("not the root", Infos[0].bIsRootWidget);
				TestTrue("widget exists", Infos[0].bWidgetExists);
			}

			WidgetBlueprint->WidgetTree->RemoveWidget(Icon);
			Infos = UWidgetAnimationToolset::GetWidgetAnimationBindingInfos(WidgetBlueprint, Animation);
			TestEqual("binding is still listed", Infos.Num(), 1);
			if (Infos.Num() == 1)
			{
				TestFalse("orphaned binding is flagged", Infos[0].bWidgetExists);
			}
		});

		It("returns nothing for a null Widget Blueprint or a null animation", [this]()
		{
			TestTrue("null blueprint", UWidgetAnimationToolset::GetWidgetAnimationBindingInfos(nullptr, nullptr).IsEmpty());

			const FString Name = FTestAssetSandbox::UniqueName(TEXT("WBP_BindingInfosNull"));
			UWidgetBlueprint* WidgetBlueprint = UWidgetBlueprintEditorSubsystem::CreateWidgetBlueprint(
				CreatePackage(*(Sandbox->Folder() / Name)), FName(*Name), BPTYPE_Normal, UUserWidget::StaticClass());
			if (TestNotNull("WidgetBlueprint", WidgetBlueprint))
			{
				TestTrue("null animation", UWidgetAnimationToolset::GetWidgetAnimationBindingInfos(WidgetBlueprint, nullptr).IsEmpty());
			}
		});

		It("flags a binding with no widget entry as not existing", [this]()
		{
			const FString Name = FTestAssetSandbox::UniqueName(TEXT("WBP_BindingInfosNoEntry"));
			UWidgetBlueprint* WidgetBlueprint = UWidgetBlueprintEditorSubsystem::CreateWidgetBlueprint(
				CreatePackage(*(Sandbox->Folder() / Name)), FName(*Name), BPTYPE_Normal, UUserWidget::StaticClass(), UCanvasPanel::StaticClass());
			if (!TestNotNull("WidgetBlueprint", WidgetBlueprint))
			{
				return;
			}

			UWidgetAnimation* Animation = UWidgetAnimationToolset::CreateWidgetAnimation(WidgetBlueprint, TEXT("Anim")).Animation;
			if (!TestNotNull("Animation", Animation))
			{
				return;
			}

			// A possessable named after the root widget but with no UMG binding entry resolves no widget.
			const FGuid PossessableGuid = Animation->GetMovieScene()->AddPossessable(WidgetBlueprint->WidgetTree->RootWidget->GetName(), UCanvasPanel::StaticClass());
			const TArray<FWidgetAnimationBindingInfo> Infos = UWidgetAnimationToolset::GetWidgetAnimationBindingInfos(WidgetBlueprint, Animation);
			TestEqual("one binding", Infos.Num(), 1);
			if (Infos.Num() == 1)
			{
				TestEqual("binding id", Infos[0].Binding.BindingID, PossessableGuid);
				TestFalse("a same-named widget does not make an entry-less binding live", Infos[0].bWidgetExists);
			}
		});
	});

	Describe("2D transform section active channels", [this]()
	{
		It("SetTransformMask2D sets the active channels and GetTransformMask2D reads them back", [this]()
		{
			UMovieScene2DTransformSection* Section = NewObject<UMovieScene2DTransformSection>(GetTransientPackage());

			FWidgetAnimation2DTransformChannels Channels;
			Channels.bTranslationX = true;
			Channels.bRotation = true;
			Channels.bScaleY = true;
			TestTrue("set succeeds", UWidgetAnimationToolset::SetTransformMask2D(Section, Channels));

			const EMovieScene2DTransformChannel Expected = EMovieScene2DTransformChannel::TranslationX | EMovieScene2DTransformChannel::Rotation | EMovieScene2DTransformChannel::ScaleY;
			TestEqual("section mask", static_cast<uint32>(Section->GetMask().GetChannels()), static_cast<uint32>(Expected));

			const FWidgetAnimation2DTransformChannels ReadBack = UWidgetAnimationToolset::GetTransformMask2D(Section);
			TestTrue("translation X", ReadBack.bTranslationX);
			TestFalse("translation Y", ReadBack.bTranslationY);
			TestTrue("rotation", ReadBack.bRotation);
			TestFalse("scale X", ReadBack.bScaleX);
			TestTrue("scale Y", ReadBack.bScaleY);
			TestFalse("shear X", ReadBack.bShearX);
			TestFalse("shear Y", ReadBack.bShearY);

			TestTrue("clearing every channel succeeds", UWidgetAnimationToolset::SetTransformMask2D(Section, FWidgetAnimation2DTransformChannels()));
			TestEqual("no channels active", static_cast<uint32>(Section->GetMask().GetChannels()), static_cast<uint32>(EMovieScene2DTransformChannel::None));
		});

		It("rejects a null section", [this]()
		{
			TestFalse("set on null", UWidgetAnimationToolset::SetTransformMask2D(nullptr, FWidgetAnimation2DTransformChannels()));
			const FWidgetAnimation2DTransformChannels ReadBack = UWidgetAnimationToolset::GetTransformMask2D(nullptr);
			TestFalse("get on null reads as all inactive", ReadBack.bTranslationX || ReadBack.bTranslationY || ReadBack.bRotation
				|| ReadBack.bScaleX || ReadBack.bScaleY || ReadBack.bShearX || ReadBack.bShearY);
		});
	});

	Describe("Widget Material track brush property path", [this]()
	{
		BeforeEach([this]()
		{
			const FString Name = FTestAssetSandbox::UniqueName(TEXT("WBP_MaterialTrack"));
			UWidgetBlueprint* WidgetBlueprint = UWidgetBlueprintEditorSubsystem::CreateWidgetBlueprint(
				CreatePackage(*(Sandbox->Folder() / Name)), FName(*Name), BPTYPE_Normal, UUserWidget::StaticClass());
			UWidgetAnimation* Animation = UWidgetAnimationToolset::CreateWidgetAnimation(WidgetBlueprint, TEXT("Anim")).Animation;
			if (!TestNotNull("Animation", Animation))
			{
				return;
			}

			// The path setter does not need a bound widget, so the track is made directly on the animation's movie scene.
			MaterialTrack.Reset(NewObject<UMovieSceneWidgetMaterialTrack>(Animation->GetMovieScene(), NAME_None, RF_Transactional));
		});

		AfterEach([this]()
		{
			MaterialTrack.Reset();
		});

		It("sets the brush property path, reads it back and names the track after it", [this]()
		{
			UMovieSceneWidgetMaterialTrack* Track = MaterialTrack.Get();
			if (!TestNotNull("Track", Track))
			{
				return;
			}
			TestTrue("a new track has no path", UWidgetAnimationToolset::GetWidgetMaterialTrackBrushPropertyPath(Track).IsEmpty());

			TestTrue("set succeeds", UWidgetAnimationToolset::SetWidgetMaterialTrackBrushPropertyPath(Track, { FName(TEXT("Brush")) }));
			const TArray<FName> Path = UWidgetAnimationToolset::GetWidgetMaterialTrackBrushPropertyPath(Track);
			TestEqual("path length", Path.Num(), 1);
			if (Path.Num() == 1)
			{
				TestEqual("path entry", Path[0], FName(TEXT("Brush")));
			}
			TestEqual("track named after the path", Track->GetTrackName(), FName(TEXT("Brush")));
		});

		It("rejects a null track and an empty path without changing the track", [this]()
		{
			UMovieSceneWidgetMaterialTrack* Track = MaterialTrack.Get();
			if (!TestNotNull("Track", Track))
			{
				return;
			}
			TestFalse("null track", UWidgetAnimationToolset::SetWidgetMaterialTrackBrushPropertyPath(nullptr, { FName(TEXT("Brush")) }));
			TestTrue("path set", UWidgetAnimationToolset::SetWidgetMaterialTrackBrushPropertyPath(Track, { FName(TEXT("Brush")) }));
			TestFalse("empty path", UWidgetAnimationToolset::SetWidgetMaterialTrackBrushPropertyPath(Track, {}));
			TestEqual("existing path kept", UWidgetAnimationToolset::GetWidgetMaterialTrackBrushPropertyPath(Track), TArray<FName>({ FName(TEXT("Brush")) }));
			TestTrue("null track reads as empty", UWidgetAnimationToolset::GetWidgetMaterialTrackBrushPropertyPath(nullptr).IsEmpty());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
