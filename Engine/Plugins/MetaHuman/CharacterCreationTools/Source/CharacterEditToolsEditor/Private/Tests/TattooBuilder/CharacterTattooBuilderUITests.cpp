// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/InputBindingManager.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/Commands/UICommandList.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Layout/ArrangedChildren.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DataValidation.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "TattooBuilder/CharacterTattooBuilderCommands.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "TattooBuilder/CharacterTattooBuilderUIFactory.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderLayerStack.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderPanel.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderUVCanvas.h"
#include "TextureResource.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/SWindow.h"
#include "CharacterTattooBuilderUITestWardrobe.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "TattooBuilder/CharacterTattooBuilderArtworkDragDrop.h"

/**
 * UI tests of the tattoo panel. The canvas, stack and window tests drive the real Slate handlers with synthetic
 * pointer/key events against an arranged geometry and check the model (UCharacterEditTattooBuilderTool) state.
 *
 * A fixture whose model refuses the seeded layers or selection is a test error (RequireModel), never a deferral.
 */
namespace UE::CharacterEditToolsEditor::Tattoo::Tests
{
	namespace UVUtils = UE::CharacterEditTools::Tattoo::UVUtils;

	static const FName BodySurface = TEXT("Body");
	static const FName FaceSurface = TEXT("Face");
	/** Side 400 at zoom 1, origin (16, 16). */
	static const FVector2D CanvasSize(432.0, 432.0);

	static UTexture2D* MakeSolidTexture(const FColor& InColor, int32 InWidth = 4, int32 InHeight = 4)
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(InWidth, InHeight, PF_B8G8R8A8, NAME_None);
		check(Texture);
		Texture->SRGB = true;
		TArray<FColor> Pixels;
		Pixels.Init(InColor, InWidth * InHeight);
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		// No texture source: the UI only draws the platform data, and a source would make the editor rebuild the texture
		// asynchronously (grey until the build lands).
		Texture->UpdateResource();
		return Texture;
	}

	static FCharacterTattooBuilderLayer MakeLayer(FName InSurface, const FVector2D& InCenter, const FVector2D& InSize, UTexture2D* InArtwork,
		float InRotation = 0.f, const FString& InName = TEXT("Tattoo"), bool bInVisible = true)
	{
		FCharacterTattooBuilderLayer Layer;
		Layer.Id = FGuid::NewGuid();
		Layer.Name = InName;
		Layer.Kind = ECharacterTattooBuilderLayerKind::UV;
		Layer.Artwork = InArtwork;
		Layer.bVisible = bInVisible;
		Layer.bAspectLocked = true;
		Layer.UV.Surface = InSurface;
		Layer.UV.Center = InCenter;
		Layer.UV.Size = InSize;
		Layer.UV.RotationDegrees = InRotation;
		return Layer;
	}

	/** A transient model with the surface layout (Body Transfer, Face Native), presets optional, and an asset lock. */
	struct FModelFixture
	{
		TStrongObjectPtr<UTexture2D> Red;
		TStrongObjectPtr<UTexture2D> Blue;
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config;
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool;
		TStrongObjectPtr<UObject> Asset;
		TSharedPtr<FCharacterEditAssetLock> Lock;
		TSharedPtr<FCharacterTattooBuilderViewModel> ViewModel;
		int32 Commits = 0;
		int32 Changes = 0;
		/** The model took the seeded layers and the selection reset. */
		bool bModelReady = false;
		int32 SeededLayers = 0;

		/** InConfigure edits the config before Initialize (surface data, labels); InBodyId is the model's body. */
		explicit FModelFixture(const TArray<FCharacterTattooBuilderLayer>& InLayers, bool bInPresets = false,
			TFunction<void(TNotNull<UCharacterTattooBuilderConfig*>)> InConfigure = nullptr, FName InBodyId = NAME_None)
		{
			SeededLayers = InLayers.Num();
			Red.Reset(MakeSolidTexture(FColor::Red, 8, 4));
			Blue.Reset(MakeSolidTexture(FColor::Blue));

			Config.Reset(NewObject<UCharacterTattooBuilderConfig>(GetTransientPackage(), NAME_None, RF_Transient));
			FCharacterTattooBuilderSurfaceConfig& Body = Config->Surfaces.AddDefaulted_GetRef();
			Body.Name = BodySurface;
			Body.DisplayName = FText::FromString(TEXT("Body"));
			Body.MeshName = TEXT("Body");
			Body.UVMode = ECharacterTattooBuilderUVMode::Transfer;
			FCharacterTattooBuilderSurfaceConfig& Face = Config->Surfaces.AddDefaulted_GetRef();
			Face.Name = FaceSurface;
			Face.DisplayName = FText::FromString(TEXT("Face"));
			Face.MeshName = TEXT("Face");
			Face.UVMode = ECharacterTattooBuilderUVMode::Native;
			Config->Tags.Add({ TEXT("Tattoo"), FText::FromString(TEXT("Tattoo")) });
			Config->Tags.Add({ TEXT("Scar"), FText::FromString(TEXT("Scar")) });
			for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
			{
				ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
			}
			Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::CPU;
			if (bInPresets)
			{
				int32 Index = 0;
				for (const TPair<FName, UTexture2D*>& Entry : { TPair<FName, UTexture2D*>(TEXT("Tattoo"), Red.Get()), TPair<FName, UTexture2D*>(TEXT("Scar"), Blue.Get()) })
				{
					FCharacterTattooBuilderPreset& Preset = Config->Presets.AddDefaulted_GetRef();
					Preset.Name = *FString::Printf(TEXT("Preset%d"), Index++);
					Preset.DisplayName = FText::FromString(FString::Printf(TEXT("%s preset"), *Entry.Key.ToString()));
					Preset.Tags = { Entry.Key };
					Preset.Texture = Entry.Value;
				}
			}

			if (InConfigure)
			{
				InConfigure(Config.Get());
			}

			Asset.Reset(NewObject<UCharacterTattooBuilderConfig>(GetTransientPackage(), NAME_None, RF_Transient));
			Tool.Reset(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage(), NAME_None, RF_Transient));
			Lock = MakeShared<FCharacterEditAssetLock>(Asset.Get());
			Tool->SetAssetLock(Lock);

			FCharacterTattooBuilderToolInitParams Params;
			Params.Config = Config.Get();
			Params.InitialState.Layers = InLayers;
			for (FCharacterTattooBuilderLayer& Layer : Params.InitialState.Layers)
			{
				// Layers made without artwork get the red test texture (layers always have artwork).
				if (!Layer.Artwork)
				{
					Layer.Artwork = Red.Get();
				}
			}
			Params.ToolName = TEXT("TattooBuilder");
			Params.BodyId = InBodyId;
			Params.TransactionSessionName = FText::FromString(TEXT("Tattoo UI test"));
			Tool->Initialize(Params);
			Tool->RestoreState(Params.InitialState);
			bModelReady = Tool->GetLayers().Num() == InLayers.Num() && (InLayers.IsEmpty() ? Tool->GetActiveSurface() == BodySurface : true);
			if (!InLayers.IsEmpty() && bModelReady)
			{
				FText Error;
				bModelReady = Tool->SetSelectedLayer(FGuid(), Error);
			}

			ViewModel = MakeShared<FCharacterTattooBuilderViewModel>(Tool.Get());
			Tool->OnCommitted.AddLambda([this](FConstStructView)
			{
				++Commits;
			});
			Tool->OnChanged.AddLambda([this](FConstStructView)
			{
				++Changes;
			});
		}

		~FModelFixture()
		{
			Tool->OnCommitted.RemoveAll(this);
			Tool->OnChanged.RemoveAll(this);
			Tool->Shutdown();
			Tool->SetAssetLock(nullptr);
		}

		FCharacterTattooBuilderLayer Working(const FGuid& InId) const
		{
			FCharacterTattooBuilderLayer Layer;
			Tool->GetLayer(InId, Layer);
			return Layer;
		}

		FCharacterTattooBuilderLayer Committed(const FGuid& InId) const
		{
			const FCharacterTattooBuilderState State = Tool->GetState();
			const FCharacterTattooBuilderLayer* Layer = State.FindLayer(InId);
			return Layer ? *Layer : FCharacterTattooBuilderLayer();
		}

		void Select(const FGuid& InId)
		{
			FText Error;
			Tool->SetSelectedLayer(InId, Error);
			ViewModel->SyncFromModel();
		}
	};

	/** The fixture's model took the seeded layers and selection; an error (the test fails) otherwise (no deferral). */
	static bool RequireModel(FAutomationTestBase& InTest, const FModelFixture& InFixture)
	{
		if (InFixture.bModelReady)
		{
			return true;
		}
		InTest.AddError(FString::Printf(TEXT("TattooBuilder UI: the model did not take the fixture's %d layers / selection (it has %d layers)."),
			InFixture.SeededLayers, InFixture.Tool->GetLayers().Num()));
		return false;
	}

	static bool FindUnusedTattooBuilderChord(FInputChord& OutChord)
	{
		const FKey CandidateKeys[] = { EKeys::F12, EKeys::F11, EKeys::F10, EKeys::F9, EKeys::F8, EKeys::F7,
			EKeys::F6, EKeys::F5, EKeys::F4, EKeys::F3, EKeys::F2, EKeys::F1 };
		for (const FKey& CandidateKey : CandidateKeys)
		{
			for (int32 ModifierMask = 0; ModifierMask < 16; ++ModifierMask)
			{
				const FInputChord CandidateChord(CandidateKey, (ModifierMask & 1) != 0, (ModifierMask & 2) != 0,
					(ModifierMask & 4) != 0, (ModifierMask & 8) != 0);
				if (!FInputBindingManager::Get().FindCommandInContext(FCharacterTattooBuilderCommands::ContextName, CandidateChord, false).IsValid())
				{
					OutChord = CandidateChord;
					return true;
				}
			}
		}
		return false;
	}

	static FModifierKeysState Modifiers(bool bInShift = false, bool bInControl = false)
	{
		return FModifierKeysState(bInShift, false, bInControl, false, false, false, false, false, false);
	}

	static FModifierKeysState Modifiers(const FInputChord& InChord)
	{
		return FModifierKeysState(InChord.bShift, false, InChord.bCtrl, false, InChord.bAlt, false, InChord.bCmd, false, false);
	}

	static FPointerEvent Pointer(const FVector2D& InScreen, const FKey& InButton, bool bInShift = false, float InWheel = 0.f)
	{
		TSet<FKey> Pressed;
		if (InButton.IsValid())
		{
			Pressed.Add(InButton);
		}
		return FPointerEvent(0, FVector2f(InScreen), FVector2f(InScreen), Pressed, InButton, InWheel, Modifiers(bInShift));
	}

	static FKeyEvent Key(const FKey& InKey, bool bInControl = false)
	{
		return FKeyEvent(InKey, Modifiers(false, bInControl), 0, false, 0, 0);
	}

	static FKeyEvent Key(const FInputChord& InChord)
	{
		return FKeyEvent(InChord.Key, Modifiers(InChord), 0, false, 0, 0);
	}

	/** A canvas on a root geometry of CanvasSize (local == screen). */
	struct FCanvasRig
	{
		TSharedRef<SCharacterTattooBuilderUVCanvas> Canvas;
		FGeometry Geometry;

		explicit FCanvasRig(const FModelFixture& InFixture)
			: Canvas(SNew(SCharacterTattooBuilderUVCanvas).Model(InFixture.Tool.Get()).ViewModel(InFixture.ViewModel))
			, Geometry(FGeometry::MakeRoot(FVector2f(CanvasSize), FSlateLayoutTransform()))
		{
		}

		FVector2D At(const FVector2D& InUV) const { return Canvas->UVToLocal(CanvasSize, InUV); }

		FReply Press(const FVector2D& InUV, const FKey& InButton = EKeys::LeftMouseButton, bool bInShift = false)
		{
			return Canvas->OnMouseButtonDown(Geometry, Pointer(At(InUV), InButton, bInShift));
		}
		FReply PressLocal(const FVector2D& InLocal, const FKey& InButton = EKeys::LeftMouseButton)
		{
			return Canvas->OnMouseButtonDown(Geometry, Pointer(InLocal, InButton));
		}
		FReply Move(const FVector2D& InUV, bool bInShift = false, const FKey& InHeld = EKeys::LeftMouseButton)
		{
			return Canvas->OnMouseMove(Geometry, Pointer(At(InUV), FKey(), bInShift));
		}
		FReply MoveLocal(const FVector2D& InLocal)
		{
			return Canvas->OnMouseMove(Geometry, Pointer(InLocal, FKey()));
		}
		FReply Release(const FVector2D& InUV, const FKey& InButton = EKeys::LeftMouseButton)
		{
			return Canvas->OnMouseButtonUp(Geometry, Pointer(At(InUV), InButton));
		}
		FReply ReleaseLocal(const FVector2D& InLocal, const FKey& InButton = EKeys::LeftMouseButton)
		{
			return Canvas->OnMouseButtonUp(Geometry, Pointer(InLocal, InButton));
		}
		FReply Wheel(const FVector2D& InLocal, float InDelta)
		{
			return Canvas->OnMouseWheel(Geometry, Pointer(InLocal, FKey(), false, InDelta));
		}
		FReply KeyDown(const FKey& InKey, bool bInControl = false) { return Canvas->OnKeyDown(Geometry, Key(InKey, bInControl)); }
		FReply KeyDown(const FInputChord& InChord) { return Canvas->OnKeyDown(Geometry, Key(InChord)); }
		FReply KeyUp(const FKey& InKey) { return Canvas->OnKeyUp(Geometry, Key(InKey)); }
	};

	/** Finds the arranged geometry of InTarget under InWidget (depth first). */
	static bool FindArranged(const TSharedRef<SWidget>& InWidget, const FGeometry& InGeometry, const SWidget* InTarget, FGeometry& OutGeometry)
	{
		if (&InWidget.Get() == InTarget)
		{
			OutGeometry = InGeometry;
			return true;
		}
		FArrangedChildren Children(EVisibility::Visible);
		InWidget->ArrangeChildren(InGeometry, Children);
		for (int32 Index = 0; Index < Children.Num(); ++Index)
		{
			if (FindArranged(Children[Index].Widget, Children[Index].Geometry, InTarget, OutGeometry))
			{
				return true;
			}
		}
		return false;
	}

	/** First descendant of InWidget whose type is InType. */
	static TSharedPtr<SWidget> FindByType(const TSharedRef<SWidget>& InWidget, FName InType)
	{
		if (InWidget->GetType() == InType)
		{
			return InWidget;
		}
		FChildren* Children = InWidget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			if (TSharedPtr<SWidget> Found = FindByType(Children->GetChildAt(Index), InType))
			{
				return Found;
			}
		}
		return nullptr;
	}

	static bool NearlyEqual(const FVector2D& InA, const FVector2D& InB, double InTolerance = 1e-6)
	{
		return InA.Equals(InB, InTolerance);
	}

	/** Message returned when the validator rejects a footprint on an ambiguous overlap. */
	static const TCHAR* const AmbiguousMessage = TEXT("Tattoo footprint touches an ambiguous foot UV overlap; move or resize the layer.");

	static void AppendQuad(TArray<FVector2f>& OutCorners, float InX0, float InY0, float InX1, float InY1)
	{
		OutCorners.Append({ FVector2f(InX0, InY0), FVector2f(InX1, InY0), FVector2f(InX1, InY1), FVector2f(InX0, InY0), FVector2f(InX1, InY1), FVector2f(InX0, InY1) });
	}

	/**
	 * Transient Transfer surface data with source quads (.1,.1)-(.5,.9) + (.5,.1)-(.9,.9) and target quads
	 * (.1,.1)-(.4,.4) + (.6,.6)-(.9,.9). InRegions marks ambiguous authoring-UV regions; false bInAuthoringTriangles models an asset without authoring triangles.
	 */
	static UCharacterTattooBuilderSurfaceData* MakeQuadSurfaceData(const TArray<FBox2f>& InRegions, const TCHAR* InRevision, bool bInAuthoringTriangles = true)
	{
		UCharacterTattooBuilderSurfaceData* Data = NewObject<UCharacterTattooBuilderSurfaceData>(GetTransientPackage(), NAME_None, RF_Transient);
		Data->LayoutId = TEXT("TestLayout");
		Data->Revision = InRevision;
		Data->LayoutRevision = InRevision;
		Data->MappingRevision = InRevision;
		AppendQuad(Data->TransferSourceUVs, 0.1f, 0.1f, 0.5f, 0.9f);
		AppendQuad(Data->TransferSourceUVs, 0.5f, 0.1f, 0.9f, 0.9f);
		AppendQuad(Data->TransferTargetUVs, 0.1f, 0.1f, 0.4f, 0.4f);
		AppendQuad(Data->TransferTargetUVs, 0.6f, 0.6f, 0.9f, 0.9f);
		if (bInAuthoringTriangles)
		{
			Data->AuthoringTriangleUVs = Data->TransferSourceUVs;
		}
		Data->GuideEdges = { FVector2f(0.1f, 0.1f), FVector2f(0.9f, 0.1f), FVector2f(0.9f, 0.1f), FVector2f(0.9f, 0.9f) };
		Data->AmbiguousTargetRegions = InRegions;
		return Data;
	}

	/** The 14 Body labels used by the layout tests, authored into the test config. */
	static TArray<FCharacterTattooBuilderCanvasLabel> MakePrototypeLabels()
	{
		struct FRow
		{
			int32 Group;
			float U;
			float V;
			float Width;
			const TCHAR* Long;
			const TCHAR* Short;
		};
		const FRow Rows[] = {
			{ 0, .5f, .235f, .2f, TEXT("Torso back"), TEXT("Back") }, { 0, .5f, .5f, .22f, TEXT("Torso front"), TEXT("Front") },
			{ 1, .276f, .15f, .14f, TEXT("Right arm"), TEXT("R arm") }, { 1, .723f, .155f, .14f, TEXT("Left arm"), TEXT("L arm") },
			{ 2, .281f, .44f, .17f, TEXT("Right hand"), TEXT("R hand") }, { 2, .718f, .443f, .17f, TEXT("Left hand"), TEXT("L hand") },
			{ 3, .238f, .44f, .082f, TEXT("Back of hand"), TEXT("Back") }, { 3, .323f, .44f, .082f, TEXT("Palm"), TEXT("Palm") },
			{ 3, .676f, .443f, .082f, TEXT("Palm"), TEXT("Palm") }, { 3, .761f, .443f, .082f, TEXT("Back of hand"), TEXT("Back") },
			{ 4, .39f, .575f, .18f, TEXT("Right leg"), TEXT("R leg") }, { 4, .61f, .575f, .18f, TEXT("Left leg"), TEXT("L leg") },
			{ 5, .204f, .91f, .13f, TEXT("Right foot"), TEXT("R foot") }, { 5, .796f, .91f, .13f, TEXT("Left foot"), TEXT("L foot") },
		};
		TArray<FCharacterTattooBuilderCanvasLabel> Labels;
		for (const FRow& Row : Rows)
		{
			FCharacterTattooBuilderCanvasLabel& Label = Labels.AddDefaulted_GetRef();
			Label.Group = Row.Group;
			Label.UV = FVector2f(Row.U, Row.V);
			Label.Width = Row.Width;
			Label.LongText = FText::FromString(Row.Long);
			Label.ShortText = FText::FromString(Row.Short);
		}
		return Labels;
	}

	/** Renders InWidget in an offscreen window of InSize and writes <-TSBaselineDir>/<InName>.png (no-op without a renderer). */
	static void SaveWidgetScreenshot(FAutomationTestBase& InTest, const TSharedRef<SWidget>& InWidget, const FIntPoint& InSize, const FString& InName)
	{
		if (!FApp::CanEverRender() || FParse::Param(FCommandLine::Get(), TEXT("nullrhi")))
		{
			InTest.AddInfo(FString::Printf(TEXT("No renderer (null RHI): %s screenshot skipped."), *InName));
			return;
		}
		FString Dir;
		if (!FParse::Value(FCommandLine::Get(), TEXT("-TSBaselineDir="), Dir))
		{
			Dir = FPaths::ProjectSavedDir() / TEXT("TattooBuilder/Screenshots");
		}
		IFileManager::Get().MakeDirectory(*Dir, true);
		const TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(FText::FromString(InName))
			.ClientSize(FVector2f(InSize))
			.SizingRule(ESizingRule::FixedSize)
			.CreateTitleBar(false)
			.SupportsMaximize(false)
			.SupportsMinimize(false)
			.FocusWhenFirstShown(false)
			.ActivationPolicy(EWindowActivationPolicy::Never)
			[
				InWidget
			];
		FSlateApplication::Get().AddWindow(Window, true);
		TArray<FColor> Pixels;
		FIntVector Size;
		Window->SlatePrepass(FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor());
		FSlateApplication::Get().TakeScreenshot(Window, Pixels, Size);
		Pixels.Reset();
		Window->SlatePrepass(FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor());
		if (InTest.TestTrue(*FString::Printf(TEXT("%s screenshot"), *InName), FSlateApplication::Get().TakeScreenshot(Window, Pixels, Size) && Size.X > 0 && Size.Y > 0))
		{
			for (FColor& Pixel : Pixels)
			{
				Pixel.A = 255;
			}
			const FString Path = Dir / (InName + TEXT(".png"));
			if (InTest.TestTrue(*FString::Printf(TEXT("%s written"), *InName), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y))))
			{
				InTest.AddInfo(FString::Printf(TEXT("TattooBuilder screenshot: %s (%d x %d)"), *Path, Size.X, Size.Y));
			}
		}
		FSlateApplication::Get().RequestDestroyWindow(Window);
		FSlateApplication::Get().DestroyWindowImmediately(Window);
	}
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasSelectTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.Select",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasSelectTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const FCharacterTattooBuilderLayer Bottom = MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.3, 0.3), nullptr, 0.f, TEXT("Bottom"));
	const FCharacterTattooBuilderLayer Top = MakeLayer(BodySurface, FVector2D(0.6, 0.5), FVector2D(0.2, 0.2), nullptr, 45.f, TEXT("Top"));
	const FCharacterTattooBuilderLayer Hidden = MakeLayer(BodySurface, FVector2D(0.2, 0.2), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("Hidden"), false);
	const FCharacterTattooBuilderLayer FaceLayer = MakeLayer(FaceSurface, FVector2D(0.85, 0.85), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("Face"));
	FModelFixture Fixture({ Bottom, Top, Hidden, FaceLayer });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	int32 SelectionEvents = 0;
	Fixture.ViewModel->OnModelSelectionChanged().AddLambda([&SelectionEvents](const FGuid&, FName)
	{
		++SelectionEvents;
	});

	// Overlap of both: the topmost (last in the stack) wins.
	TestTrue(TEXT("A press is handled"), Rig.Press(FVector2D(0.6, 0.5)).IsEventHandled());
	Rig.Release(FVector2D(0.6, 0.5));
	TestEqual(TEXT("Overlap selects the topmost layer"), Fixture.Tool->GetSelectedLayer(), Top.Id);

	// Only the bottom layer: outside the rotated top rectangle (its corner region at 45° doesn't reach (0.4, 0.4)).
	Rig.Press(FVector2D(0.4, 0.4));
	Rig.Release(FVector2D(0.4, 0.4));
	TestEqual(TEXT("A press on the lower layer selects it"), Fixture.Tool->GetSelectedLayer(), Bottom.Id);

	// Rotation-aware: (0.6 + 0.135, 0.5) is inside the 45° rotated 0.2 square (half-diagonal 0.141) but outside the unrotated one (half-width 0.1).
	Rig.Press(FVector2D(0.6 + 0.135, 0.5));
	Rig.Release(FVector2D(0.6 + 0.135, 0.5));
	TestEqual(TEXT("The rotated rectangle is hit along its diagonal"), Fixture.Tool->GetSelectedLayer(), Top.Id);

	// Hidden layers don't hit; empty space deselects.
	Rig.Press(FVector2D(0.2, 0.2));
	Rig.Release(FVector2D(0.2, 0.2));
	TestFalse(TEXT("A hidden layer is not hit and empty space deselects"), Fixture.Tool->GetSelectedLayer().IsValid());

	// A layer of the other surface isn't hit on Body.
	Rig.Press(FVector2D(0.85, 0.85));
	Rig.Release(FVector2D(0.85, 0.85));
	TestFalse(TEXT("A Face layer is not hit on the Body canvas"), Fixture.Tool->GetSelectedLayer().IsValid());

	// Face tab: now it is.
	FText Error;
	TestTrue(TEXT("SetActiveSurface(Face)"), Fixture.Tool->SetActiveSurface(FaceSurface, Error));
	Rig.Press(FVector2D(0.85, 0.85));
	Rig.Release(FVector2D(0.85, 0.85));
	TestEqual(TEXT("The Face layer is hit on the Face canvas"), Fixture.Tool->GetSelectedLayer(), FaceLayer.Id);

	TestTrue(TEXT("The view-model mirrored the selection changes"), SelectionEvents >= 4);
	TestEqual(TEXT("Clicks commit nothing"), Fixture.Commits, 0);
	TestEqual(TEXT("Clicks don't change the layers"), Fixture.Tool->GetState(), Fixture.Tool->GetWorkingState());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasMoveTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.Move",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasMoveTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const FCharacterTattooBuilderLayer Layer = MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.2, 0.2), nullptr, 30.f);
	FModelFixture Fixture({ Layer });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);

	// Press off-centre (grab point), then two moves: the result depends only on the press snapshot.
	const FVector2D Grab(0.52, 0.47);
	TestTrue(TEXT("Press on the layer is handled"), Rig.Press(Grab).IsEventHandled());
	TestEqual(TEXT("Press selects the layer"), Fixture.Tool->GetSelectedLayer(), Layer.Id);
	TestEqual(TEXT("Press starts a move"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Move);
	TestTrue(TEXT("The view-model knows a drag is live"), Fixture.ViewModel->IsDragging());

	Rig.Move(Grab + FVector2D(0.3, 0.3));
	Rig.Move(Grab + FVector2D(0.1, -0.05));
	TestTrue(TEXT("Move: C' = C0 + (UV - UV0) (no drift)"), NearlyEqual(Fixture.Working(Layer.Id).UV.Center, FVector2D(0.6, 0.45), 1e-6));
	TestEqual(TEXT("Move keeps the size"), Fixture.Working(Layer.Id).UV.Size, Layer.UV.Size);
	TestEqual(TEXT("Move keeps the rotation"), Fixture.Working(Layer.Id).UV.RotationDegrees, Layer.UV.RotationDegrees);
	TestEqual(TEXT("Nothing is committed during the drag"), Fixture.Committed(Layer.Id).UV.Center, Layer.UV.Center);
	TestEqual(TEXT("No commit during the drag"), Fixture.Commits, 0);

	TestTrue(TEXT("Release is handled"), Rig.Release(Grab + FVector2D(0.1, -0.05)).IsEventHandled());
	TestEqual(TEXT("Release commits once"), Fixture.Commits, 1);
	TestTrue(TEXT("The committed centre is the dragged one"), NearlyEqual(Fixture.Committed(Layer.Id).UV.Center, FVector2D(0.6, 0.45), 1e-6));
	TestFalse(TEXT("The drag ended"), Fixture.ViewModel->IsDragging());

	// Moves are unclamped so a layer can be dragged partly off the atlas.
	Rig.Press(FVector2D(0.6, 0.45));
	Rig.Move(FVector2D(1.3, 0.45));
	TestTrue(TEXT("Moves are not clamped to the atlas"), NearlyEqual(Fixture.Working(Layer.Id).UV.Center, FVector2D(1.3, 0.45), 1e-6));

	// Esc cancels: the working state returns to the committed one, nothing is committed.
	TestTrue(TEXT("Esc during a drag is handled"), Rig.KeyDown(FCharacterTattooBuilderCommands::Get().CancelGesture->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get()).IsEventHandled());
	TestTrue(TEXT("Esc restores the committed centre"), NearlyEqual(Fixture.Working(Layer.Id).UV.Center, FVector2D(0.6, 0.45), 1e-6));
	TestEqual(TEXT("Esc commits nothing"), Fixture.Commits, 1);
	TestEqual(TEXT("Esc ends the drag"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::None);
	TestFalse(TEXT("Release after Esc is ignored"), Rig.Release(FVector2D(1.3, 0.45)).IsEventHandled());

	// Capture lost mid-drag cancels too.
	Rig.Press(FVector2D(0.6, 0.45));
	Rig.Move(FVector2D(0.7, 0.45));
	Rig.Canvas->OnMouseCaptureLost(FCaptureLostEvent(0, 0));
	TestTrue(TEXT("Capture loss restores the committed centre"), NearlyEqual(Fixture.Working(Layer.Id).UV.Center, FVector2D(0.6, 0.45), 1e-6));
	TestFalse(TEXT("Capture loss leaves no uncommitted change"), Fixture.Tool->HasUncommittedChanges());

	// A plain click (no move) commits nothing.
	Rig.Press(FVector2D(0.6, 0.45));
	Rig.Release(FVector2D(0.6, 0.45));
	TestEqual(TEXT("A click without a move commits nothing"), Fixture.Commits, 1);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasResizeTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.Resize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasResizeTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const FCharacterTattooBuilderLayer Layer = MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.2, 0.1), nullptr, 20.f);
	FModelFixture Fixture({ Layer });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	Fixture.Select(Layer.Id);
	const FVector2D Corner(1.0, 1.0);
	const FVector2D CornerUV = UVUtils::HandlePoint(Layer.UV.Center, Layer.UV.Size, Layer.UV.RotationDegrees, Corner);

	// Grab 4 px off the corner handle; a press without a move must not change the size (grab offset kept).
	const FVector2D GrabLocal = Rig.At(CornerUV) + FVector2D(4.0, -3.0);
	TestTrue(TEXT("Press near the corner handle is handled"), Rig.PressLocal(GrabLocal).IsEventHandled());
	TestEqual(TEXT("The corner handle starts a resize"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Resize);
	Rig.MoveLocal(GrabLocal);
	TestTrue(TEXT("No jump on the first move (grab offset kept)"), NearlyEqual(Fixture.Working(Layer.Id).UV.Size, Layer.UV.Size, 1e-9));

	// Drag 40 px right/down: the result is UVUtils::Resize of the handle point + the pointer delta, locked ratio.
	const FVector2D DeltaLocal(40.0, 20.0);
	Rig.MoveLocal(GrabLocal + DeltaLocal);
	const double Side = Rig.Canvas->GetSide(CanvasSize);
	const FVector2D Expected = UVUtils::Resize(Layer.UV.Center, Layer.UV.Size, Layer.UV.RotationDegrees, Corner, CornerUV + DeltaLocal / Side, true, 0.005, 2.0);
	TestTrue(TEXT("Locked resize = UVUtils::Resize(HandlePoint + delta)"), NearlyEqual(Fixture.Working(Layer.Id).UV.Size, Expected, 1e-6));
	TestTrue(TEXT("Locked resize keeps the ratio"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.Size.X / Fixture.Working(Layer.Id).UV.Size.Y, 2.0, 1e-6));
	TestTrue(TEXT("Resize is about the centre"), NearlyEqual(Fixture.Working(Layer.Id).UV.Center, Layer.UV.Center, 1e-9));

	// Shift inverts the lock: free resize.
	Rig.Canvas->OnMouseMove(Rig.Geometry, Pointer(GrabLocal + DeltaLocal, FKey(), /*bShift*/ true));
	const FVector2D ExpectedFree = UVUtils::Resize(Layer.UV.Center, Layer.UV.Size, Layer.UV.RotationDegrees, Corner, CornerUV + DeltaLocal / Side, false, 0.005, 2.0);
	TestTrue(TEXT("Shift inverts the ratio lock"), NearlyEqual(Fixture.Working(Layer.Id).UV.Size, ExpectedFree, 1e-6));
	Rig.ReleaseLocal(GrabLocal + DeltaLocal);
	TestEqual(TEXT("Release commits the resize once"), Fixture.Commits, 1);
	TestTrue(TEXT("The committed size is the free one"), NearlyEqual(Fixture.Committed(Layer.Id).UV.Size, ExpectedFree, 1e-6));

	// Clamp: shrinking past the handle range stops at its minimum.
	const FCharacterTattooBuilderLayer Resized = Fixture.Working(Layer.Id);
	const FVector2D EdgeUV = UVUtils::HandlePoint(Resized.UV.Center, Resized.UV.Size, Resized.UV.RotationDegrees, FVector2D(1.0, 0.5));
	Rig.PressLocal(Rig.At(EdgeUV));
	TestEqual(TEXT("The edge handle starts a resize"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Resize);
	Rig.Canvas->OnMouseMove(Rig.Geometry, Pointer(Rig.At(Resized.UV.Center), FKey(), true));
	TestEqual(TEXT("Width is clamped to the handle minimum"), Fixture.Working(Layer.Id).UV.Size.X, double(Fixture.Config->Limits.HandleUVSizeRange.X), 1e-6);
	TestTrue(TEXT("An edge handle with Shift (free) keeps the other axis"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.Size.Y, Resized.UV.Size.Y, 1e-9));
	Rig.KeyDown(FCharacterTattooBuilderCommands::Get().CancelGesture->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get());

	// Nearest handle: on a tiny layer every handle is within 11 px; the one closest to the pointer wins.
	FCharacterTattooBuilderLayer Tiny = Fixture.Working(Layer.Id);
	Tiny.UV.Size = FVector2D(0.03, 0.03);
	Tiny.UV.RotationDegrees = 0.f;
	FText Error;
	TestTrue(TEXT("SetLayer (tiny)"), Fixture.Tool->SetLayer(Tiny, Error));
	// 12 px square: the right-edge handle (index 6) is 1 px away, while the top-right corner (index 2) is 6.1 px away;
	// nearest-distance selection must choose the edge handle.
	const FVector2D RightEdge = Rig.At(UVUtils::HandlePoint(Tiny.UV.Center, Tiny.UV.Size, 0.0, FVector2D(1.0, 0.5)));
	TestEqual(TEXT("The nearest handle wins, not the first in table order"), Rig.Canvas->FindHandleAt(CanvasSize, Tiny, RightEdge + FVector2D(1.0, 0.0)), 6);
	TestEqual(TEXT("Nothing within 11 px → no handle"), Rig.Canvas->FindHandleAt(CanvasSize, Tiny, RightEdge + FVector2D(30.0, 30.0)), static_cast<int32>(INDEX_NONE));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasRotateTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.Rotate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasRotateTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const FCharacterTattooBuilderLayer Layer = MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.2, 0.2), nullptr, 170.f);
	FModelFixture Fixture({ Layer });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	Fixture.Select(Layer.Id);

	const FVector2D C = Layer.UV.Center;
	const FVector2D RotateUV = UVUtils::HandlePoint(C, Layer.UV.Size, Layer.UV.RotationDegrees, SCharacterTattooBuilderUVCanvas::Handles[SCharacterTattooBuilderUVCanvas::RotateHandleIndex]);
	TestTrue(TEXT("Press on the rotate handle is handled"), Rig.Press(RotateUV).IsEventHandled());
	TestEqual(TEXT("The rotate handle starts a rotation"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Rotate);

	// Sweep the pointer 30° then 60° clockwise (V down) around the centre: 170 → 200 → 230, no wrap to -160.
	const FVector2D Arm = RotateUV - C;
	Rig.Move(C + UVUtils::Rotate(Arm, 30.0));
	TestTrue(TEXT("Rotation follows the pointer (170 + 30)"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.RotationDegrees, 200.f, 1e-3f));
	Rig.Move(C + UVUtils::Rotate(Arm, 60.0));
	TestTrue(TEXT("No ±180 jump (170 + 60 = 230)"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.RotationDegrees, 230.f, 1e-3f));
	Rig.Move(C + UVUtils::Rotate(Arm, -100.0));
	TestTrue(TEXT("Counter-clockwise works from the press snapshot (170 - 100)"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.RotationDegrees, 70.f, 1e-3f));

	// Shift (default Input.RotateSnapModifier) snaps to Input.RotateSnapDegrees (15).
	Rig.Move(C + UVUtils::Rotate(Arm, 37.0), /*bShift*/ true);
	TestTrue(TEXT("Shift snaps to 15° (207 → 210)"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.RotationDegrees, 210.f, 1e-3f));
	TestTrue(TEXT("Rotation keeps the centre"), NearlyEqual(Fixture.Working(Layer.Id).UV.Center, C, 1e-9));
	TestTrue(TEXT("Rotation keeps the size"), NearlyEqual(Fixture.Working(Layer.Id).UV.Size, Layer.UV.Size, 1e-9));

	Rig.Release(C + UVUtils::Rotate(Arm, 37.0));
	TestEqual(TEXT("Release commits once"), Fixture.Commits, 1);
	TestTrue(TEXT("The committed rotation is the snapped one"), FMath::IsNearlyEqual(Fixture.Committed(Layer.Id).UV.RotationDegrees, 210.f, 1e-3f));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasZoomPanNoEditTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.ZoomPanNoEdit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasZoomPanNoEditTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	// Zoom/pan only touch the view-model: this test also runs against the stub model.
	const FCharacterTattooBuilderLayer Layer = MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.2, 0.2), nullptr);
	FModelFixture Fixture({ Layer });
	FCanvasRig Rig(Fixture);
	const FCharacterTattooBuilderState StateBefore = Fixture.Tool->GetWorkingState();
	const int64 RevisionBefore = Fixture.Tool->GetRevision();
	const int32 ChangesBefore = Fixture.Changes;

	// Geometry at zoom 1: side = min(W, H) - 32, centred.
	TestEqual(TEXT("Side at 100 %"), Rig.Canvas->GetSide(CanvasSize), 400.0);
	TestTrue(TEXT("UV (0,0) at the 16 px margin"), NearlyEqual(Rig.At(FVector2D(0.0, 0.0)), FVector2D(16.0, 16.0)));
	TestTrue(TEXT("UV → local → UV round trip"), NearlyEqual(Rig.Canvas->LocalToUV(CanvasSize, Rig.At(FVector2D(0.3, 0.7))), FVector2D(0.3, 0.7), 1e-9));

	// Wheel zoom about the cursor keeps the UV under it.
	const FVector2D Cursor(100.0, 300.0);
	const FVector2D AnchorUV = Rig.Canvas->LocalToUV(CanvasSize, Cursor);
	TestTrue(TEXT("Wheel is handled"), Rig.Wheel(Cursor, 2.f).IsEventHandled());
	TestTrue(TEXT("Wheel zooms by 1.2^delta"), FMath::IsNearlyEqual(Fixture.ViewModel->GetView(BodySurface).Zoom, 1.44f, 1e-4f));
	TestTrue(TEXT("The UV under the cursor stays put"), NearlyEqual(Rig.Canvas->LocalToUV(CanvasSize, Cursor), AnchorUV, 1e-6));

	// Clamped to [0.25, 16].
	Rig.Wheel(Cursor, 100.f);
	TestTrue(TEXT("Zoom clamps at 16"), FMath::IsNearlyEqual(Fixture.ViewModel->GetView(BodySurface).Zoom, 16.f, 1e-4f));
	Rig.Wheel(Cursor, -200.f);
	TestTrue(TEXT("Zoom clamps at 0.25"), FMath::IsNearlyEqual(Fixture.ViewModel->GetView(BodySurface).Zoom, 0.25f, 1e-4f));

	// FitView resets the canvas.
	TestTrue(TEXT("FitView is handled"), Rig.KeyDown(FCharacterTattooBuilderCommands::Get().FitView->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get()).IsEventHandled());
	TestEqual(TEXT("FitView resets the view"), Fixture.ViewModel->GetView(BodySurface), FCharacterTattooBuilderViewModel::FCanvasView());

	// Middle drag pans in local units; also over a layer, it never selects or moves it.
	TestTrue(TEXT("MMB press is handled"), Rig.PressLocal(Rig.At(FVector2D(0.5, 0.5)), EKeys::MiddleMouseButton).IsEventHandled());
	TestEqual(TEXT("MMB starts a pan"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Pan);
	Rig.MoveLocal(Rig.At(FVector2D(0.5, 0.5)) + FVector2D(30.0, -10.0));
	TestTrue(TEXT("Pan follows the pointer"), NearlyEqual(Fixture.ViewModel->GetView(BodySurface).Pan, FVector2D(30.0, -10.0), 1e-6));
	Rig.ReleaseLocal(FVector2D(0.0), EKeys::MiddleMouseButton);
	TestEqual(TEXT("MMB release ends the pan"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::None);

	// Space + LMB pans; Esc during a pan restores the start pan.
	Rig.KeyDown(EKeys::SpaceBar);
	Rig.PressLocal(FVector2D(200.0, 200.0), EKeys::LeftMouseButton);
	TestEqual(TEXT("Space + LMB starts a pan"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Pan);
	Rig.MoveLocal(FVector2D(260.0, 200.0));
	TestTrue(TEXT("Space-pan follows the pointer"), NearlyEqual(Fixture.ViewModel->GetView(BodySurface).Pan, FVector2D(90.0, -10.0), 1e-6));
	Rig.KeyDown(FCharacterTattooBuilderCommands::Get().CancelGesture->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get());
	TestTrue(TEXT("Esc restores the pan at the press"), NearlyEqual(Fixture.ViewModel->GetView(BodySurface).Pan, FVector2D(30.0, -10.0), 1e-6));
	Rig.KeyUp(EKeys::SpaceBar);

	// Views are per surface.
	TestEqual(TEXT("The Face view is untouched"), Fixture.ViewModel->GetView(FaceSurface), FCharacterTattooBuilderViewModel::FCanvasView());

	TestEqual(TEXT("Zoom/pan never edit the recipe"), Fixture.Tool->GetWorkingState(), StateBefore);
	TestEqual(TEXT("Zoom/pan never bump the revision"), Fixture.Tool->GetRevision(), RevisionBefore);
	TestEqual(TEXT("Zoom/pan fire no model change"), Fixture.Changes, ChangesBefore);
	TestEqual(TEXT("Zoom/pan commit nothing"), Fixture.Commits, 0);
	TestFalse(TEXT("Zoom/pan select nothing"), Fixture.Tool->GetSelectedLayer().IsValid());
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasKeysTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.Keys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasKeysTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const FCharacterTattooBuilderLayer A = MakeLayer(BodySurface, FVector2D(0.3, 0.3), FVector2D(0.2, 0.2), nullptr, 0.f, TEXT("A"));
	const FCharacterTattooBuilderLayer B = MakeLayer(BodySurface, FVector2D(0.7, 0.7), FVector2D(0.2, 0.2), nullptr, 0.f, TEXT("B"));
	FModelFixture Fixture({ A, B });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	const FCharacterTattooBuilderCommands& Commands = FCharacterTattooBuilderCommands::Get();
	const FInputChord DeleteChord = Commands.DeleteLayer->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord BackspaceChord = Commands.DeleteLayer->GetActiveChord(EMultipleKeyBindingIndex::Secondary).Get();
	const FInputChord DuplicateChord = Commands.DuplicateLayer->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord RotateRightChord = Commands.RotateLayerRight->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord CancelChord = Commands.CancelGesture->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();

	// Keys without a selection do nothing.
	TestTrue(TEXT("Delete without a selection is handled"), Rig.KeyDown(DeleteChord).IsEventHandled());
	TestEqual(TEXT("Delete without a selection removes nothing"), Fixture.Tool->GetLayers().Num(), 2);

	// Duplicate duplicates the selection, selects the copy (offset by DuplicateUVOffset), one commit.
	Fixture.Select(A.Id);
	TestTrue(TEXT("Duplicate is handled"), Rig.KeyDown(DuplicateChord).IsEventHandled());
	TestEqual(TEXT("Duplicate adds a layer"), Fixture.Tool->GetLayers().Num(), 3);
	const FGuid Copy = Fixture.Tool->GetSelectedLayer();
	TestTrue(TEXT("The copy is selected"), Copy.IsValid() && Copy != A.Id && Copy != B.Id);
	TestEqual(TEXT("The copy sits above its source"), Fixture.Tool->GetLayerIndex(Copy), Fixture.Tool->GetLayerIndex(A.Id) + 1);
	const FVector2f Offset = Fixture.Config->Limits.DuplicateUVOffset;
	TestTrue(TEXT("The copy is offset"), NearlyEqual(Fixture.Working(Copy).UV.Center, A.UV.Center + FVector2D(Offset.X, Offset.Y), 1e-6));
	TestEqual(TEXT("Duplicate commits once"), Fixture.Commits, 1);

	// RotateLayerRight does not duplicate: it changes the selected layer's rotation instead.
	const int32 LayersBeforeRotateRight = Fixture.Tool->GetLayers().Num();
	Rig.KeyDown(RotateRightChord);
	TestEqual(TEXT("RotateLayerRight does not duplicate"), Fixture.Tool->GetLayers().Num(), LayersBeforeRotateRight);
	TestEqual(*FString::Printf(TEXT("RotateLayerRight commits once (last error '%s')"), *Fixture.ViewModel->GetLastError().ToString()), Fixture.Commits, 2);
	Fixture.Commits = 1;

	// Delete and Backspace remove the selection.
	TestTrue(TEXT("Delete is handled"), Rig.KeyDown(DeleteChord).IsEventHandled());
	TestEqual(TEXT("Delete removes the copy"), Fixture.Tool->GetLayerIndex(Copy), static_cast<int32>(INDEX_NONE));
	TestFalse(TEXT("The removed layer is no longer selected"), Fixture.Tool->GetSelectedLayer() == Copy);
	Fixture.Select(B.Id);
	TestTrue(TEXT("Backspace is handled"), Rig.KeyDown(BackspaceChord).IsEventHandled());
	TestEqual(TEXT("Backspace removes the selection"), Fixture.Tool->GetLayers().Num(), 1);
	TestEqual(TEXT("Each key edit is one commit"), Fixture.Commits, 3);

	// Structural keys are ignored while a drag is live; Esc cancels it.
	Rig.Press(A.UV.Center);
	Rig.Move(A.UV.Center + FVector2D(0.1, 0.0));
	TestTrue(TEXT("Delete during a drag is swallowed"), Rig.KeyDown(DeleteChord).IsEventHandled());
	TestEqual(TEXT("Delete during a drag removes nothing"), Fixture.Tool->GetLayers().Num(), 1);
	Rig.KeyDown(CancelChord);
	TestTrue(TEXT("CancelGesture cancels the drag"), NearlyEqual(Fixture.Working(A.Id).UV.Center, A.UV.Center, 1e-9));
	TestEqual(TEXT("Esc commits nothing"), Fixture.Commits, 3);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasStandaloneWindowTest, "CharacterCreationTools.TattooBuilder.UI.CanvasStandaloneWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasStandaloneWindowTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	// The canvas can move: the factory's canvas, without the ITF tool or the toolkit, hosted by a plain SWindow.
	const FCharacterTattooBuilderLayer Layer = MakeLayer(BodySurface, FVector2D(0.4, 0.6), FVector2D(0.2, 0.2), nullptr);
	FModelFixture Fixture({ Layer });

	UE::CharacterEditToolsEditor::Tattoo::UIFactory::FUIContext Context;
	Context.Model = Fixture.Tool.Get();
	const TSharedRef<SWidget> CanvasView = UE::CharacterEditToolsEditor::Tattoo::UIFactory::MakeUVCanvas(Context);
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(FText::FromString(TEXT("Tattoo canvas (test)")))
		.ClientSize(FVector2f(520.f, 640.f))
		.ScreenPosition(FVector2f(100.f, 50.f))
		.SizingRule(ESizingRule::FixedSize)
		.CreateTitleBar(false)
		[
			CanvasView
		];
	Window->SlatePrepass(1.f);

	const TSharedPtr<SWidget> CanvasWidget = FindByType(Window, TEXT("SCharacterTattooBuilderUVCanvas"));
	if (!TestTrue(TEXT("The factory's canvas view contains the UV canvas"), CanvasWidget.IsValid()))
	{
		return false;
	}
	SCharacterTattooBuilderUVCanvas& Canvas = static_cast<SCharacterTattooBuilderUVCanvas&>(*CanvasWidget);

	// The window is never shown: arrange it from its requested client rect (no title bar), which needs no native window or
	// renderer (GetWindowGeometryInScreen is 0 x 0 under -nullrhi).
	const FGeometry WindowGeometry = FGeometry::MakeRoot(FVector2f(520.f, 640.f), FSlateLayoutTransform(FVector2f(100.f, 50.f)));
	FGeometry CanvasGeometry;
	if (!TestTrue(TEXT("The canvas is arranged in the window"), FindArranged(Window, WindowGeometry, CanvasWidget.Get(), CanvasGeometry)))
	{
		return false;
	}
	const FVector2D LocalSize(CanvasGeometry.GetLocalSize());
	AddInfo(FString::Printf(TEXT("Canvas in a 520 x 640 window: %.0f x %.0f, atlas side %.0f"), LocalSize.X, LocalSize.Y, Canvas.GetSide(LocalSize)));
	TestTrue(TEXT("The canvas gets most of the window"), LocalSize.X > 400.0 && LocalSize.Y > 400.0);
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}

	// Select + move through screen-space events.
	auto Screen = [&Canvas, &CanvasGeometry, &LocalSize](const FVector2D& InUV)
	{
		return FVector2D(CanvasGeometry.LocalToAbsolute(FVector2f(Canvas.UVToLocal(LocalSize, InUV))));
	};
	TestTrue(TEXT("Press in the window is handled"), Canvas.OnMouseButtonDown(CanvasGeometry, Pointer(Screen(FVector2D(0.4, 0.6)), EKeys::LeftMouseButton)).IsEventHandled());
	TestEqual(TEXT("Press selects the layer"), Fixture.Tool->GetSelectedLayer(), Layer.Id);
	Canvas.OnMouseMove(CanvasGeometry, Pointer(Screen(FVector2D(0.55, 0.5)), FKey()));
	Canvas.OnMouseButtonUp(CanvasGeometry, Pointer(Screen(FVector2D(0.55, 0.5)), EKeys::LeftMouseButton));
	TestTrue(TEXT("The layer moved by the pointer delta"), NearlyEqual(Fixture.Committed(Layer.Id).UV.Center, FVector2D(0.55, 0.5), 1e-4));
	TestEqual(TEXT("One commit"), Fixture.Commits, 1);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUILayerStackTest, "CharacterCreationTools.TattooBuilder.UI.LayerStack.Basics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUILayerStackTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const FCharacterTattooBuilderLayer A = MakeLayer(BodySurface, FVector2D(0.3, 0.3), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("A"));
	const FCharacterTattooBuilderLayer B = MakeLayer(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("B"));
	const FCharacterTattooBuilderLayer C = MakeLayer(BodySurface, FVector2D(0.7, 0.7), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("C"));
	FModelFixture Fixture({ A, B, C });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}

	const TSharedRef<SCharacterTattooBuilderLayerStack> Stack = SNew(SCharacterTattooBuilderLayerStack).Model(Fixture.Tool.Get()).ViewModel(Fixture.ViewModel);
	TestEqual(TEXT("Rows are top → bottom (reverse of the stack)"), Stack->GetRowIds(), TArray<FGuid>({ C.Id, B.Id, A.Id }));

	// Rename.
	TestTrue(TEXT("Rename"), Stack->RenameLayer(B.Id, TEXT("Rose")));
	TestEqual(TEXT("Rename reaches the model"), Fixture.Committed(B.Id).Name, FString(TEXT("Rose")));
	TestEqual(TEXT("Rename is one commit"), Fixture.Commits, 1);

	// Drag reorder: drop A above C in the list = on top of the stack.
	TestTrue(TEXT("Drop A above C"), Stack->DropLayer(A.Id, C.Id, EItemDropZone::AboveItem));
	TestEqual(TEXT("A is now on top of the stack"), Fixture.Tool->GetLayerIndex(A.Id), 2);
	TestEqual(TEXT("Rows follow the reorder"), Stack->GetRowIds(), TArray<FGuid>({ A.Id, C.Id, B.Id }));
	// Drop A below B = at the bottom.
	TestTrue(TEXT("Drop A below B"), Stack->DropLayer(A.Id, B.Id, EItemDropZone::BelowItem));
	TestEqual(TEXT("Rows after the second drop"), Stack->GetRowIds(), TArray<FGuid>({ C.Id, B.Id, A.Id }));
	TestEqual(TEXT("Ids are stable across reorders"), Fixture.Working(A.Id).Name, FString(TEXT("A")));
	// Up/down buttons.
	TestTrue(TEXT("Move A up"), Stack->MoveLayerBy(A.Id, 1));
	TestEqual(TEXT("Rows after moving up"), Stack->GetRowIds(), TArray<FGuid>({ C.Id, A.Id, B.Id }));
	TestFalse(TEXT("Moving the top layer up does nothing"), Stack->MoveLayerBy(C.Id, 1));

	// Visibility toggle.
	TestTrue(TEXT("Toggle visibility"), Stack->ToggleVisibility(C.Id));
	TestFalse(TEXT("C is hidden"), Fixture.Committed(C.Id).bVisible);

	// Show/hide all: one batch, one commit. Not all hidden → hide all; then all hidden → show all.
	const int32 CommitsBefore = Fixture.Commits;
	Stack->ToggleAllVisibility();
	TestEqual(TEXT("Hide all is one commit"), Fixture.Commits, CommitsBefore + 1);
	TestFalse(TEXT("Hide all hides A"), Fixture.Committed(A.Id).bVisible);
	TestFalse(TEXT("Hide all hides B"), Fixture.Committed(B.Id).bVisible);
	Stack->ToggleAllVisibility();
	TestEqual(TEXT("Show all is one commit"), Fixture.Commits, CommitsBefore + 2);
	TestTrue(TEXT("Show all shows C"), Fixture.Committed(C.Id).bVisible);

	// Selection both ways: stack → model, model (canvas/script) → list.
	TestTrue(TEXT("Select from the stack"), Stack->SelectLayer(B.Id));
	TestEqual(TEXT("The model follows the stack selection"), Fixture.Tool->GetSelectedLayer(), B.Id);
	TestEqual(TEXT("Selecting a Face layer makes Face active"), Fixture.Tool->GetActiveSurface(), FaceSurface);
	TestEqual(TEXT("The list shows the selection"), Stack->GetListSelection(), TArray<FGuid>({ B.Id }));
	Fixture.Select(A.Id);
	TestEqual(TEXT("The list follows a model selection"), Stack->GetListSelection(), TArray<FGuid>({ A.Id }));
	{
		// A script selection reaches the list through the model's native delegate, with no tick or SyncFromModel.
		FText SelectError;
		TestTrue(TEXT("Script SetSelectedLayer"), Fixture.Tool->SetSelectedLayer(C.Id, SelectError));
		TestEqual(TEXT("The list follows a script selection at once"), Stack->GetListSelection(), TArray<FGuid>({ C.Id }));
		TestTrue(TEXT("Script SetSelectedLayer back"), Fixture.Tool->SetSelectedLayer(A.Id, SelectError));
	}
	{
		// A click on empty list space clears the list selection and deselects the model too.
		const TSharedPtr<SListView<SCharacterTattooBuilderLayerStack::FItem>> List = Stack->GetListView();
		if (TestTrue(TEXT("The stack has a list"), List.IsValid()))
		{
			List->Private_ClearSelection();
			List->Private_SignalSelectionChanged(ESelectInfo::OnMouseClick);
			TestFalse(TEXT("Empty-space click deselects the model"), Fixture.Tool->GetSelectedLayer().IsValid());
			TestTrue(TEXT("Empty-space click clears the list selection"), Stack->GetListSelection().IsEmpty());
			Fixture.Select(A.Id);
			TestEqual(TEXT("A layer can be selected again"), Stack->GetListSelection(), TArray<FGuid>({ A.Id }));
		}
	}

	// Duplicate + delete from the footer.
	TestTrue(TEXT("Duplicate"), Stack->DuplicateLayer(A.Id));
	TestEqual(TEXT("Duplicate adds a row"), Stack->GetRowIds().Num(), 4);
	const FGuid Copy = Fixture.Tool->GetSelectedLayer();
	TestEqual(TEXT("The copy is named after its source"), Fixture.Working(Copy).Name, FString(TEXT("A copy")));
	TestTrue(TEXT("Delete"), Stack->RemoveLayer(Copy));
	TestEqual(TEXT("Delete removes the row"), Stack->GetRowIds().Num(), 3);

	// Delete all: one batch.
	const int32 CommitsBeforeDeleteAll = Fixture.Commits;
	Stack->RemoveAllLayers();
	TestEqual(TEXT("Delete all is one commit"), Fixture.Commits, CommitsBeforeDeleteAll + 1);
	TestEqual(TEXT("Delete all empties the stack"), Stack->GetRowIds().Num(), 0);

	// Row thumbnails follow the layer's artwork: a texture change with the same Id shows at once.
	{
		FModelFixture ArtFixture({ MakeLayer(BodySurface, FVector2D(0.3, 0.3), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("Art")) });
		if (!RequireModel(*this, ArtFixture))
		{
			return false;
		}
		const FGuid Art = ArtFixture.Tool->GetLayers()[0].Id;
		const TSharedRef<SCharacterTattooBuilderLayerStack> ArtStack = SNew(SCharacterTattooBuilderLayerStack).Model(ArtFixture.Tool.Get()).ViewModel(ArtFixture.ViewModel);
		const FSlateBrush* Before = ArtStack->GetThumbnail(Art);
		TestTrue(TEXT("The thumbnail shows the layer's artwork"), Before && Before->GetResourceObject() == ArtFixture.Red.Get());
		FText Error;
		TestTrue(TEXT("SetLayerTexture"), ArtFixture.Tool->SetLayerTexture(Art, ArtFixture.Blue.Get(), Error));
		ArtStack->Refresh();
		const FSlateBrush* After = ArtStack->GetThumbnail(Art);
		TestTrue(TEXT("The thumbnail follows the new artwork (same Id, no row rebuild)"), After && After->GetResourceObject() == ArtFixture.Blue.Get());
		TestEqual(TEXT("The row is not rebuilt for an artwork change"), ArtStack->GetRowIds(), TArray<FGuid>({ Art }));
	}

	// Row warnings (ambiguous-overlap guard): a layer kept but not rendered on the current body shows the reason; the status line counts them.
	{
		const FBox2f Region(FVector2f(0.625f, 0.75f), FVector2f(0.8125f, 0.875f));
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Ambiguous(MakeQuadSurfaceData({ Region }, TEXT("ui-f_med")));
		const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Clean(MakeQuadSurfaceData({}, TEXT("ui-m_med")));
		const FCharacterTattooBuilderLayer Feet = MakeLayer(BodySurface, FVector2D(0.7, 0.8), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("Feet"));
		const FCharacterTattooBuilderLayer Safe = MakeLayer(BodySurface, FVector2D(0.7, 0.4), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("Safe"));
		FModelFixture IssueFixture({ Safe, Feet }, false, [&Ambiguous, &Clean](TNotNull<UCharacterTattooBuilderConfig*> InConfig)
			{
				InConfig->Surfaces[0].SurfaceData.Add(TEXT("f_med"), Ambiguous.Get());
				InConfig->Surfaces[0].SurfaceData.Add(TEXT("m_med"), Clean.Get());
			}, TEXT("f_med"));
		if (!RequireModel(*this, IssueFixture))
		{
			return false;
		}
		const TSharedRef<SCharacterTattooBuilderLayerStack> IssueStack = SNew(SCharacterTattooBuilderLayerStack).Model(IssueFixture.Tool.Get()).ViewModel(IssueFixture.ViewModel);
		const FString Warning = IssueStack->GetRowWarning(Feet.Id).ToString();
		TestTrue(FString::Printf(TEXT("The flagged row shows the guard's reason (%s)"), *Warning), Warning.Contains(AmbiguousMessage));
		TestTrue(TEXT("A rendering row has no warning"), IssueStack->GetRowWarning(Safe.Id).IsEmpty());
		const FString Status = IssueFixture.ViewModel->GetLayerIssuesStatusText().ToString();
		TestEqual(TEXT("Status line"), Status, FString(TEXT("1 layer not shown on body 'f_med' (see layer warnings)")));
		FText Error;
		TestTrue(TEXT("SetBody(m_med)"), IssueFixture.Tool->SetBody(TEXT("m_med"), Error));
		TestTrue(TEXT("No warning on a body without the overlap"), IssueStack->GetRowWarning(Feet.Id).IsEmpty());
		TestTrue(TEXT("No status line then"), IssueFixture.ViewModel->GetLayerIssuesStatusText().IsEmpty());
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUIPanelScreenshotTest, "CharacterCreationTools.TattooBuilder.UI.PanelScreenshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUIPanelScreenshotTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	// Renders the whole panel (as the host's left panel shows it, minus the ITF details view) offscreen at left-panel
	// widths, writes PNGs to -TSBaselineDir (else Saved/TattooBuilder/Screenshots) and logs the canvas size per width.
	if (!FApp::CanEverRender() || FParse::Param(FCommandLine::Get(), TEXT("nullrhi")))
	{
		AddInfo(TEXT("No renderer (null RHI): panel screenshots skipped."));
		return true;
	}

	const TStrongObjectPtr<UTexture2D> Green(MakeSolidTexture(FColor(40, 200, 90), 8, 8));
	const TStrongObjectPtr<UTexture2D> Purple(MakeSolidTexture(FColor(150, 60, 200), 8, 8));
	TArray<FCharacterTattooBuilderLayer> Layers;
	Layers.Add(MakeLayer(BodySurface, FVector2D(0.32, 0.4), FVector2D(0.22, 0.11), Green.Get(), -15.f, TEXT("Banner")));
	Layers.Add(MakeLayer(BodySurface, FVector2D(0.62, 0.55), FVector2D(0.16, 0.16), Purple.Get(), 30.f, TEXT("Rose")));
	Layers.Add(MakeLayer(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.1, 0.1), Purple.Get(), 0.f, TEXT("Cheek")));
	FModelFixture Fixture(Layers, /*bInPresets*/ true);
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	Fixture.Select(Layers[1].Id);

	FString Dir;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-TSBaselineDir="), Dir))
	{
		Dir = FPaths::ProjectSavedDir() / TEXT("TattooBuilder/Screenshots");
	}
	IFileManager::Get().MakeDirectory(*Dir, true);

	// Widths: the host default (~180 px), the widened panel (380 px) and a wide one (460 px).
	for (const int32 Width : { 180, 380, 460 })
	{
		UE::CharacterEditToolsEditor::Tattoo::UIFactory::FUIContext Context;
		Context.Model = Fixture.Tool.Get();
		Context.ViewModel = Fixture.ViewModel;
		const TSharedRef<SWidget> Panel = UE::CharacterEditToolsEditor::Tattoo::UIFactory::MakePanel(Context);
		const TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(FText::FromString(TEXT("Tattoo panel (test)")))
			.ClientSize(FVector2f(static_cast<float>(Width), 700.f))
			.SizingRule(ESizingRule::FixedSize)
			.CreateTitleBar(false)
			.SupportsMaximize(false)
			.SupportsMinimize(false)
			.FocusWhenFirstShown(false)
			.ActivationPolicy(EWindowActivationPolicy::Never)
			[
				Panel
			];
		FSlateApplication::Get().AddWindow(Window, true);
		Window->SlatePrepass(FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor());

		// The first draw caches the geometry that wrapped text and splitters lay out from; the second one is kept.
		TArray<FColor> Pixels;
		FIntVector Size;
		FSlateApplication::Get().TakeScreenshot(Window, Pixels, Size);
		Window->SlatePrepass(FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor());
		Pixels.Reset();

		FGeometry CanvasGeometry;
		const TSharedPtr<SWidget> CanvasWidget = FindByType(Window, TEXT("SCharacterTattooBuilderUVCanvas"));
		const bool bCanvasFound = CanvasWidget.IsValid() && FindArranged(Window, Window->GetWindowGeometryInScreen(), CanvasWidget.Get(), CanvasGeometry);
		TestTrue(*FString::Printf(TEXT("The canvas is found in the %d px panel"), Width), bCanvasFound);
		if (bCanvasFound)
		{
			const FVector2D LocalSize(CanvasGeometry.GetLocalSize());
			const double Side = static_cast<SCharacterTattooBuilderUVCanvas&>(*CanvasWidget).GetSide(LocalSize);
			AddInfo(FString::Printf(TEXT("TattooBuilder panel %d px wide: canvas %.0f x %.0f, atlas side %.0f px (%.0f %% of the panel width)."),
				Width, LocalSize.X, LocalSize.Y, Side, 100.0 * Side / Width));
			TestTrue(*FString::Printf(TEXT("The atlas is at least 200 px at %d px"), Width), Side >= 200.0);
			// Minimum width while the tool is active: a narrower panel scrolls the canvas view instead of squeezing it.
			TestTrue(*FString::Printf(TEXT("The canvas keeps the minimum view width at %d px (%.0f)"), Width, LocalSize.X),
				LocalSize.X + 1.0 >= SCharacterTattooBuilderUVCanvasView::GetMinViewWidth(nullptr) - 8.0);
		}

		if (FSlateApplication::Get().TakeScreenshot(Window, Pixels, Size) && Size.X > 0 && Size.Y > 0)
		{
			for (FColor& Pixel : Pixels)
			{
				Pixel.A = 255;
			}
			const FString Path = Dir / FString::Printf(TEXT("TattooBuilderPanel_%dpx.png"), Width);
			const FImageView Image(Pixels.GetData(), Size.X, Size.Y);
			if (FImageUtils::SaveImageByExtension(*Path, Image))
			{
				AddInfo(FString::Printf(TEXT("TattooBuilder panel screenshot: %s (%d x %d)"), *Path, Size.X, Size.Y));
			}
			else
			{
				AddError(FString::Printf(TEXT("Could not write %s"), *Path));
			}
		}
		else
		{
			AddError(FString::Printf(TEXT("TakeScreenshot failed for the %d px panel."), Width));
		}
		FSlateApplication::Get().RequestDestroyWindow(Window);
		FSlateApplication::Get().DestroyWindowImmediately(Window);
	}
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

namespace UE::CharacterEditToolsEditor::Tattoo::Tests
{
	/** Modifier state with any of Shift / Ctrl / Alt held (left keys). */
	static FModifierKeysState ModifiersOf(bool bInShift, bool bInControl, bool bInAlt)
	{
		return FModifierKeysState(bInShift, false, bInControl, false, bInAlt, false, false, false, false);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICommandsRemapTest, "CharacterCreationTools.TattooBuilder.UI.Commands.Remap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICommandsRemapTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	// The commands are registered in their own "Tattoo Builder" binding context, which Editor Preferences > Keyboard Shortcuts
	// lists through FInputBindingManager's known contexts; the following checks verify its default bindings.
	if (!TestTrue(TEXT("FCharacterTattooBuilderCommands are registered by the module"), FCharacterTattooBuilderCommands::IsRegistered()))
	{
		return false;
	}
	const FCharacterTattooBuilderCommands& Commands = FCharacterTattooBuilderCommands::Get();
	FInputBindingManager& Bindings = FInputBindingManager::Get();
	const TSharedPtr<FBindingContext> BindingContext = Bindings.GetContextByName(FCharacterTattooBuilderCommands::ContextName);
	if (!TestTrue(TEXT("The TattooBuilder binding context exists"), BindingContext.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("Keyboard Shortcuts section name"), BindingContext->GetContextDesc().ToString(), FString(TEXT("Tattoo Builder")));
	TArray<TSharedPtr<FBindingContext>> KnownContexts;
	Bindings.GetKnownInputContexts(KnownContexts);
	TestTrue(TEXT("Keyboard Shortcuts lists the Tattoo Builder context"), KnownContexts.Contains(BindingContext));
	TArray<TSharedPtr<FUICommandInfo>> Infos;
	Bindings.GetCommandInfosFromContext(FCharacterTattooBuilderCommands::ContextName, Infos);
	TestEqual(TEXT("Fourteen Tattoo Builder commands (S1: 4, S4: 6, arrow moves: 4)"), Infos.Num(), 14);
	TestEqual(TEXT("MoveLayerUp default"), Commands.MoveLayerUp->GetDefaultChord(EMultipleKeyBindingIndex::Primary), FInputChord(EKeys::Up));
	TestEqual(TEXT("MoveLayerRight default"), Commands.MoveLayerRight->GetDefaultChord(EMultipleKeyBindingIndex::Primary), FInputChord(EKeys::Right));
	TestEqual(TEXT("DeleteLayer default"), Commands.DeleteLayer->GetDefaultChord(EMultipleKeyBindingIndex::Primary), FInputChord(EKeys::Delete));
	TestEqual(TEXT("DeleteLayer alternate default"), Commands.DeleteLayer->GetDefaultChord(EMultipleKeyBindingIndex::Secondary), FInputChord(EKeys::BackSpace));
	TestEqual(TEXT("DuplicateLayer default"), Commands.DuplicateLayer->GetDefaultChord(EMultipleKeyBindingIndex::Primary), FInputChord(EModifierKey::Control, EKeys::D));
	TestEqual(TEXT("FitView default"), Commands.FitView->GetDefaultChord(EMultipleKeyBindingIndex::Primary), FInputChord(EKeys::F));
	TestEqual(TEXT("CancelGesture default"), Commands.CancelGesture->GetDefaultChord(EMultipleKeyBindingIndex::Primary), FInputChord(EKeys::Escape));

	const FCharacterTattooBuilderLayer A = MakeLayer(BodySurface, FVector2D(0.3, 0.3), FVector2D(0.2, 0.2), nullptr, 0.f, TEXT("A"));
	FModelFixture Fixture({ A });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	const TSharedRef<SCharacterTattooBuilderLayerStack> Stack = SNew(SCharacterTattooBuilderLayerStack).Model(Fixture.Tool.Get()).ViewModel(Fixture.ViewModel);
	const FGeometry StackGeometry = FGeometry::MakeRoot(FVector2f(300.f, 400.f), FSlateLayoutTransform());

	// Remap Duplicate and FitView to unused chords; restore the user's active chords on exit.
	const FInputChord DuplicateDefault = Commands.DuplicateLayer->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord FitDefault = Commands.FitView->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	ON_SCOPE_EXIT
	{
		Commands.DuplicateLayer->SetActiveChord(DuplicateDefault, EMultipleKeyBindingIndex::Primary);
		Commands.FitView->SetActiveChord(FitDefault, EMultipleKeyBindingIndex::Primary);
	};
	FInputChord RemappedDuplicateChord;
	if (!TestTrue(TEXT("An unused Tattoo Builder chord is available for Duplicate"), FindUnusedTattooBuilderChord(RemappedDuplicateChord)))
	{
		return false;
	}
	Commands.DuplicateLayer->SetActiveChord(RemappedDuplicateChord, EMultipleKeyBindingIndex::Primary);
	FInputChord RemappedFitChord;
	if (!TestTrue(TEXT("An unused Tattoo Builder chord is available for FitView"), FindUnusedTattooBuilderChord(RemappedFitChord)))
	{
		return false;
	}
	Commands.FitView->SetActiveChord(RemappedFitChord, EMultipleKeyBindingIndex::Primary);

	Fixture.Select(A.Id);
	TestFalse(TEXT("The previous Duplicate chord no longer works on the canvas"), Rig.KeyDown(DuplicateDefault).IsEventHandled());
	TestEqual(TEXT("The previous chord adds nothing after the remap"), Fixture.Tool->GetLayers().Num(), 1);
	TestTrue(TEXT("The remapped Duplicate chord is handled by the canvas"), Rig.Canvas->OnKeyDown(Rig.Geometry, Key(RemappedDuplicateChord)).IsEventHandled());
	TestEqual(TEXT("The remapped Duplicate chord duplicates on the canvas"), Fixture.Tool->GetLayers().Num(), 2);
	const FGuid Copy = Fixture.Tool->GetSelectedLayer();
	TestTrue(TEXT("The remapped Duplicate chord selects the copy"), Copy.IsValid() && Copy != A.Id);

	// The layer stack uses the same commands.
	TestFalse(TEXT("The previous Duplicate chord no longer works in the stack"), Stack->OnKeyDown(StackGeometry, Key(DuplicateDefault)).IsEventHandled());
	TestTrue(TEXT("The remapped Duplicate chord is handled by the stack"), Stack->OnKeyDown(StackGeometry, Key(RemappedDuplicateChord)).IsEventHandled());
	TestEqual(TEXT("The remapped Duplicate chord duplicates in the stack"), Fixture.Tool->GetLayers().Num(), 3);

	// Fit follows its new chord.
	Rig.Wheel(FVector2D(100.0, 100.0), 2.f);
	TestFalse(TEXT("The previous FitView chord no longer works"), Rig.KeyDown(FitDefault).IsEventHandled());
	TestFalse(TEXT("The previous chord leaves the zoom unchanged"), Fixture.ViewModel->GetView(BodySurface) == FCharacterTattooBuilderViewModel::FCanvasView());
	TestTrue(TEXT("The remapped FitView chord is handled"), Rig.KeyDown(RemappedFitChord).IsEventHandled());
	TestEqual(TEXT("The remapped FitView chord resets the canvas"), Fixture.ViewModel->GetView(BodySurface), FCharacterTattooBuilderViewModel::FCanvasView());
	TestTrue(TEXT("The FitView chord text follows the remap"), !Commands.FitView->GetInputText().IsEmpty());

	// Restore the user's chord: Duplicate works again without touching the widgets.
	Commands.DuplicateLayer->SetActiveChord(DuplicateDefault, EMultipleKeyBindingIndex::Primary);
	TestTrue(TEXT("The restored Duplicate chord works again"), Rig.KeyDown(DuplicateDefault).IsEventHandled());
	TestEqual(TEXT("The restored chord duplicates again"), Fixture.Tool->GetLayers().Num(), 4);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUIInputSettingsTest, "CharacterCreationTools.TattooBuilder.UI.InputSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUIInputSettingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	// Config defaults for pointer and keyboard interaction.
	const FCharacterTattooBuilderInputSettings Defaults;
	TestEqual(TEXT("Default select button"), Defaults.SelectButton, EKeys::LeftMouseButton);
	TestEqual(TEXT("Default pan button"), Defaults.PanButton, EKeys::MiddleMouseButton);
	TestEqual(TEXT("Default pan hold key"), Defaults.PanHoldKey, EKeys::SpaceBar);
	TestEqual(TEXT("Default snap modifier"), Defaults.RotateSnapModifier, ECharacterTattooBuilderModifierKey::Shift);
	TestEqual(TEXT("Default lock-invert modifier"), Defaults.AspectLockInvertModifier, ECharacterTattooBuilderModifierKey::Shift);

	const FCharacterTattooBuilderLayer Layer = MakeLayer(BodySurface, FVector2D(0.5, 0.5), FVector2D(0.2, 0.1), nullptr, 0.f);
	FModelFixture Fixture({ Layer });
	FCanvasRig Rig(Fixture);
	const FString DefaultHint = Fixture.ViewModel->GetCanvasHint().ToString();
	TestEqual(TEXT("The configured default hint"), DefaultHint, FString(TEXT("Drag to move · Handles to transform · Shift flips lock / snaps · Space + drag to pan")));

	// Change the config only: snap on Ctrl at 45°, lock invert on Alt, pan on the right button, hold P to pan.
	FCharacterTattooBuilderInputSettings& Input = Fixture.Config->Input;
	Input.RotateSnapModifier = ECharacterTattooBuilderModifierKey::Control;
	Input.AspectLockInvertModifier = ECharacterTattooBuilderModifierKey::Alt;
	Input.RotateSnapDegrees = 45.f;
	Input.PanButton = EKeys::RightMouseButton;
	Input.PanHoldKey = EKeys::P;
	Input.CanvasZoomStep = 2.f;

	const FString Hint = Fixture.ViewModel->GetCanvasHint().ToString();
	TestTrue(TEXT("The hint follows the modifiers"), Hint.Contains(TEXT("flips lock")) && Hint.Contains(TEXT("snaps")) && !Hint.Contains(TEXT("Shift")));
	TestTrue(TEXT("The hint follows the pan hold key"), Hint.Contains(TEXT("P + drag to pan")));

	// Zoom step: one notch = x2.
	Rig.Wheel(FVector2D(216.0, 216.0), 1.f);
	TestTrue(TEXT("Wheel zooms by the configured step"), FMath::IsNearlyEqual(Fixture.ViewModel->GetView(BodySurface).Zoom, 2.f, 1e-4f));
	Fixture.ViewModel->ResetView(BodySurface);

	// Pan: MMB no longer pans, RMB does; Space no longer arms the select-button pan, P does.
	TestFalse(TEXT("MMB is not a pan button any more"), Rig.PressLocal(FVector2D(30.0, 30.0), EKeys::MiddleMouseButton).IsEventHandled());
	TestEqual(TEXT("MMB starts nothing"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::None);
	TestTrue(TEXT("RMB press is handled"), Rig.PressLocal(FVector2D(30.0, 30.0), EKeys::RightMouseButton).IsEventHandled());
	TestEqual(TEXT("RMB pans"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Pan);
	Rig.ReleaseLocal(FVector2D(30.0, 30.0), EKeys::RightMouseButton);
	TestFalse(TEXT("Space is not the pan hold key any more"), Rig.KeyDown(EKeys::SpaceBar).IsEventHandled());
	TestTrue(TEXT("P is the pan hold key"), Rig.KeyDown(EKeys::P).IsEventHandled());
	Rig.PressLocal(FVector2D(30.0, 30.0), EKeys::LeftMouseButton);
	TestEqual(TEXT("P + LMB pans"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Pan);
	Rig.ReleaseLocal(FVector2D(30.0, 30.0), EKeys::LeftMouseButton);
	Rig.KeyUp(EKeys::P);

	// Data validation reports unusable input settings.
	{
		FDataValidationContext Context;
		Fixture.Config->IsDataValid(Context);
		const int32 ErrorsWithGoodInput = Context.GetNumErrors();
		Input.PanButton = Input.SelectButton;
		Input.PanHoldKey = EKeys::LeftShift;
		Input.CanvasZoomStep = 1.f;
		FDataValidationContext BadContext;
		TestEqual(TEXT("IsDataValid flags bad input settings"), Fixture.Config->IsDataValid(BadContext), EDataValidationResult::Invalid);
		TestEqual(TEXT("Three input errors"), static_cast<int32>(BadContext.GetNumErrors()) - ErrorsWithGoodInput, 3);
		Input.PanButton = EKeys::RightMouseButton;
		Input.PanHoldKey = EKeys::P;
		Input.CanvasZoomStep = 2.f;
	}

	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	Fixture.Select(Layer.Id);

	// Rotate: Shift no longer snaps, Ctrl snaps to 45°.
	const FVector2D C = Layer.UV.Center;
	const FVector2D RotateUV = UVUtils::HandlePoint(C, Layer.UV.Size, Layer.UV.RotationDegrees, SCharacterTattooBuilderUVCanvas::Handles[SCharacterTattooBuilderUVCanvas::RotateHandleIndex]);
	const FVector2D Arm = RotateUV - C;
	auto MoveWith = [&Rig](const FVector2D& InUV, const FModifierKeysState& InModifiers)
	{
		const FVector2D Screen = Rig.At(InUV);
		return Rig.Canvas->OnMouseMove(Rig.Geometry, FPointerEvent(0, FVector2f(Screen), FVector2f(Screen), TSet<FKey>(), FKey(), 0.f, InModifiers));
	};
	Rig.Press(RotateUV);
	TestEqual(TEXT("Rotate starts"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Rotate);
	MoveWith(C + UVUtils::Rotate(Arm, 37.0), ModifiersOf(true, false, false));
	TestTrue(TEXT("Shift does not snap any more (37)"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.RotationDegrees, 37.f, 1e-3f));
	MoveWith(C + UVUtils::Rotate(Arm, 37.0), ModifiersOf(false, true, false));
	TestTrue(TEXT("Ctrl snaps to the configured 45°"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.RotationDegrees, 45.f, 1e-3f));
	Rig.KeyDown(FCharacterTattooBuilderCommands::Get().CancelGesture->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get());
	TestTrue(TEXT("Esc cancels the rotation"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.RotationDegrees, 0.f, 1e-3f));

	// Resize from the right edge of a ratio-locked layer: Shift keeps the lock, Alt frees the ratio for the drag.
	const int32 RightEdge = 6;
	const FVector2D EdgeUV = UVUtils::HandlePoint(C, Layer.UV.Size, Layer.UV.RotationDegrees, SCharacterTattooBuilderUVCanvas::Handles[RightEdge]);
	Rig.Press(EdgeUV);
	TestEqual(TEXT("Resize starts"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Resize);
	MoveWith(EdgeUV + FVector2D(0.1, 0.0), ModifiersOf(true, false, false));
	const FVector2D Locked = Fixture.Working(Layer.Id).UV.Size;
	TestTrue(TEXT("Shift no longer inverts the lock: the ratio is kept"), FMath::IsNearlyEqual(Locked.X / Locked.Y, Layer.UV.Size.X / Layer.UV.Size.Y, 1e-4) && Locked.Y > Layer.UV.Size.Y);
	MoveWith(EdgeUV + FVector2D(0.1, 0.0), ModifiersOf(false, false, true));
	TestTrue(TEXT("Alt inverts the lock: the height stays"), FMath::IsNearlyEqual(Fixture.Working(Layer.Id).UV.Size.Y, Layer.UV.Size.Y, 1e-6)
		&& Fixture.Working(Layer.Id).UV.Size.X > Layer.UV.Size.X);
	Rig.KeyDown(FCharacterTattooBuilderCommands::Get().CancelGesture->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get());
	TestEqual(TEXT("Nothing was committed"), Fixture.Commits, 0);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasLabelsTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.Labels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasLabelsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const TArray<FCharacterTattooBuilderCanvasLabel> Labels = MakePrototypeLabels();
	// A fixed-width measure (6 px per character, 12 px high) makes the fit rules exact.
	auto Measure = [](const FText& InText)
	{
		return FVector2D(6.0 * InText.ToString().Len(), 12.0);
	};
	auto TextsOfGroup = [&Labels](const TArray<SCharacterTattooBuilderUVCanvas::FLabelLayout>& InLayout, int32 InGroup)
	{
		TArray<FString> Texts;
		for (const SCharacterTattooBuilderUVCanvas::FLabelLayout& Entry : InLayout)
		{
			if (Labels[Entry.Label].Group == InGroup)
			{
				Texts.Add(Entry.Text.ToString());
			}
		}
		return Texts;
	};

	// Side 400 (the 432 px canvas): torso/arms/legs/feet fit long; back-of-hand only fits short, so its whole group goes short
	// ("Back", "Palm"). Those boxes overlap the hand labels, so the hand group is hidden.
	TArray<SCharacterTattooBuilderUVCanvas::FLabelLayout> Layout;
	SCharacterTattooBuilderUVCanvas::LayoutLabels(Labels, 400.0, Measure, Layout);
	TestEqual(TEXT("400: torso long"), TextsOfGroup(Layout, 0), TArray<FString>({ TEXT("Torso back"), TEXT("Torso front") }));
	TestEqual(TEXT("400: arms long"), TextsOfGroup(Layout, 1), TArray<FString>({ TEXT("Right arm"), TEXT("Left arm") }));
	TestEqual(TEXT("400: hands hidden by the palm/back group"), TextsOfGroup(Layout, 2).Num(), 0);
	TestEqual(TEXT("400: palm/back short as a group"), TextsOfGroup(Layout, 3), TArray<FString>({ TEXT("Back"), TEXT("Palm"), TEXT("Palm"), TEXT("Back") }));
	TestEqual(TEXT("400: legs long"), TextsOfGroup(Layout, 4), TArray<FString>({ TEXT("Right leg"), TEXT("Left leg") }));
	if (TestEqual(TEXT("400: feet long"), TextsOfGroup(Layout, 5), TArray<FString>({ TEXT("Right foot"), TEXT("Left foot") })))
	{
		const SCharacterTattooBuilderUVCanvas::FLabelLayout* Foot = Layout.FindByPredicate([](const SCharacterTattooBuilderUVCanvas::FLabelLayout& InEntry)
		{
			return InEntry.Text.ToString() == TEXT("Right foot");
		});
		TestTrue(TEXT("Labels sit at their authoring UV"), Foot && NearlyEqual(Foot->UV, FVector2D(0.204, 0.91), 1e-6));
	}

	// Side 250: torso, arms and hands only fit their short texts; back of hand fits nothing, so its group hides and the hands show.
	SCharacterTattooBuilderUVCanvas::LayoutLabels(Labels, 250.0, Measure, Layout);
	TestEqual(TEXT("250: torso short"), TextsOfGroup(Layout, 0), TArray<FString>({ TEXT("Back"), TEXT("Front") }));
	TestEqual(TEXT("250: arms short"), TextsOfGroup(Layout, 1), TArray<FString>({ TEXT("R arm"), TEXT("L arm") }));
	TestEqual(TEXT("250: palm/back hidden (Back of hand fits nothing)"), TextsOfGroup(Layout, 3).Num(), 0);
	TestEqual(TEXT("250: the hands show once palm/back hide"), TextsOfGroup(Layout, 2), TArray<FString>({ TEXT("R hand"), TEXT("L hand") }));

	// Side 200: "R arm" (40 px) no longer fits 37.8 px: a group with one label that fits nothing hides entirely. "Front" touches
	// the leg labels, but overlap alone hides no group, so the torso stays visible in short form.
	SCharacterTattooBuilderUVCanvas::LayoutLabels(Labels, 200.0, Measure, Layout);
	TestEqual(TEXT("200: arms hidden"), TextsOfGroup(Layout, 1).Num(), 0);
	TestEqual(TEXT("200: legs short"), TextsOfGroup(Layout, 4), TArray<FString>({ TEXT("R leg"), TEXT("L leg") }));
	TestEqual(TEXT("200: torso short (overlap hides nothing)"), TextsOfGroup(Layout, 0), TArray<FString>({ TEXT("Back"), TEXT("Front") }));

	// Side 60: nothing fits.
	SCharacterTattooBuilderUVCanvas::LayoutLabels(Labels, 60.0, Measure, Layout);
	TestEqual(TEXT("60: every label hidden"), Layout.Num(), 0);

	// Zoomed in (side 2000): everything fits long; palm/back labels take precedence over the overlapping hands.
	SCharacterTattooBuilderUVCanvas::LayoutLabels(Labels, 2000.0, Measure, Layout);
	TestEqual(TEXT("2000: 12 labels (hands hidden by palm/back)"), Layout.Num(), 12);
	TestEqual(TEXT("2000: hands hidden"), TextsOfGroup(Layout, 2).Num(), 0);
	TestEqual(TEXT("2000: back of hand long"), TextsOfGroup(Layout, 3), TArray<FString>({ TEXT("Back of hand"), TEXT("Palm"), TEXT("Palm"), TEXT("Back of hand") }));

	// Compare group visibility across every side from 40 to 3000 px using two text-width models; group ids are test data.
	for (const double CharWidth : { 6.0, 7.5 })
	{
		auto ReferenceMeasure = [CharWidth](const FText& InText)
		{
			return FVector2D(CharWidth * InText.ToString().Len(), 12.0);
		};
		int32 Mismatches = 0;
		FString FirstMismatch;
		for (double Side = 40.0; Side <= 3000.0; Side += 5.0)
		{
			TMap<int32, int32> Levels;
			for (const FCharacterTattooBuilderCanvasLabel& Label : Labels)
			{
				const double Available = Label.Width * Side * 1.35;
				const int32 Level = ReferenceMeasure(Label.LongText).X + 10.0 <= Available ? 0 : ReferenceMeasure(Label.ShortText).X + 10.0 <= Available ? 1 : -1;
				int32& GroupLevel = Levels.FindOrAdd(Label.Group, 0);
				GroupLevel = (Level < 0 || GroupLevel < 0) ? -1 : FMath::Max(Level, GroupLevel);
			}
			if (Levels.FindChecked(3) >= 0)
			{
				Levels.FindChecked(2) = -1;
			}
			TArray<FString> Expected;
			for (const FCharacterTattooBuilderCanvasLabel& Label : Labels)
			{
				if (Levels.FindChecked(Label.Group) >= 0)
				{
					Expected.Add((Levels.FindChecked(Label.Group) == 0 ? Label.LongText : Label.ShortText).ToString());
				}
			}
			SCharacterTattooBuilderUVCanvas::LayoutLabels(Labels, Side, ReferenceMeasure, Layout);
			TArray<FString> Actual;
			for (const SCharacterTattooBuilderUVCanvas::FLabelLayout& Entry : Layout)
			{
				Actual.Add(Entry.Text.ToString());
			}
			if (Actual != Expected)
			{
				FirstMismatch = FirstMismatch.IsEmpty() ? FString::Printf(TEXT("side %.0f: [%s] vs expected [%s]"), Side, *FString::Join(Actual, TEXT(", ")), *FString::Join(Expected, TEXT(", "))) : FirstMismatch;
				++Mismatches;
			}
		}
		TestEqual(*FString::Printf(TEXT("Layout matches the expected labels at every side (%.1f px/char; first mismatch: %s)"), CharWidth, *FirstMismatch), Mismatches, 0);
	}

	// The canvas draws the config's labels behind the "Labels" toggle, per surface; "Mesh" draws the authoring triangles.
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Data(MakeQuadSurfaceData({}, TEXT("ui-labels")));
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> LegacyData(MakeQuadSurfaceData({}, TEXT("ui-labels-s1"), /*bInAuthoringTriangles*/ false));
	FModelFixture Fixture({}, false, [&Data, &Labels](TNotNull<UCharacterTattooBuilderConfig*> InConfig)
		{
			InConfig->Surfaces[0].CanvasLabels = Labels;
			InConfig->Surfaces[0].SurfaceData.Add(NAME_None, Data.Get());
		});
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCharacterTattooBuilderViewModel& ViewModel = *Fixture.ViewModel;
	const bool bLabelsBefore = ViewModel.IsLabelsShown(BodySurface);
	const bool bMeshBefore = ViewModel.IsMeshShown(BodySurface);
	FCanvasRig Rig(Fixture);

	ViewModel.SetLabelsShown(BodySurface, true);
	Rig.Canvas->GetLabelLayout(CanvasSize, Layout);
	TestTrue(TEXT("Labels on: the canvas lays out the Body labels"), Layout.Num() > 0);
	ViewModel.SetLabelsShown(BodySurface, false);
	Rig.Canvas->GetLabelLayout(CanvasSize, Layout);
	TestEqual(TEXT("Labels off: none"), Layout.Num(), 0);
	bool bSaved = true;
	TestTrue(TEXT("The toggle is saved per project and surface"), GConfig && GConfig->GetBool(FCharacterTattooBuilderViewModel::GetSettingsSection(), TEXT("ShowLabels.Body"), bSaved, GEditorPerProjectIni) && !bSaved);
	ViewModel.SetLabelsShown(BodySurface, true);
	FText Error;
	TestTrue(TEXT("Face tab"), Fixture.Tool->SetActiveSurface(FaceSurface, Error));
	Rig.Canvas->GetLabelLayout(CanvasSize, Layout);
	TestEqual(TEXT("A surface without labels draws none"), Layout.Num(), 0);
	TestTrue(TEXT("Body tab"), Fixture.Tool->SetActiveSurface(BodySurface, Error));

	ViewModel.SetMeshShown(BodySurface, false);
	TestEqual(TEXT("Mesh off: no wireframe"), Rig.Canvas->GetMeshTriangles().Num(), 0);
	ViewModel.SetMeshShown(BodySurface, true);
	TestEqual(TEXT("Mesh on: the authoring triangles"), Rig.Canvas->GetMeshTriangles().Num(), Data->AuthoringTriangleUVs.Num());

	SaveWidgetScreenshot(*this, SNew(SCharacterTattooBuilderUVCanvasView).Model(Fixture.Tool.Get()).ViewModel(Fixture.ViewModel), FIntPoint(460, 520),
		TEXT("TattooBuilderCanvas_LabelsMesh"));

	// An asset without AuthoringTriangleUVs: the transfer's source triangles.
	{
		FModelFixture LegacyFixture({}, false, [&LegacyData](TNotNull<UCharacterTattooBuilderConfig*> InConfig)
	{
		InConfig->Surfaces[0].SurfaceData.Add(NAME_None, LegacyData.Get());
	});
		LegacyFixture.ViewModel->SetMeshShown(BodySurface, true);
		FCanvasRig LegacyRig(LegacyFixture);
		TestEqual(TEXT("S1 data: the mesh falls back to the transfer source triangles"), LegacyRig.Canvas->GetMeshTriangles().Num(), LegacyData->TransferSourceUVs.Num());
	}

	ViewModel.SetLabelsShown(BodySurface, bLabelsBefore);
	ViewModel.SetMeshShown(BodySurface, bMeshBefore);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasAmbiguousOverlayTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.AmbiguousOverlay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasAmbiguousOverlayTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const FBox2f Region(FVector2f(0.625f, 0.75f), FVector2f(0.8125f, 0.875f));
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Ambiguous(MakeQuadSurfaceData({ Region }, TEXT("ui-overlay-f_med")));
	const TStrongObjectPtr<UCharacterTattooBuilderSurfaceData> Clean(MakeQuadSurfaceData({}, TEXT("ui-overlay-m_med")));
	const FCharacterTattooBuilderLayer Feet = MakeLayer(BodySurface, FVector2D(0.7, 0.8), FVector2D(0.15, 0.1), nullptr, 0.f, TEXT("Feet"));
	const FCharacterTattooBuilderLayer Safe = MakeLayer(BodySurface, FVector2D(0.3, 0.4), FVector2D(0.15, 0.15), nullptr, 0.f, TEXT("Safe"));
	FModelFixture Fixture({ Safe, Feet }, false, [&Ambiguous, &Clean](TNotNull<UCharacterTattooBuilderConfig*> InConfig)
		{
			InConfig->Surfaces[0].SurfaceData.Add(TEXT("f_med"), Ambiguous.Get());
			InConfig->Surfaces[0].SurfaceData.Add(TEXT("m_med"), Clean.Get());
		}, TEXT("f_med"));
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	TArray<FBox2f> Regions;

	Rig.Canvas->GetAmbiguousOverlayRegions(Regions);
	TestEqual(TEXT("No selection: no overlay"), Regions.Num(), 0);
	Fixture.Select(Safe.Id);
	Rig.Canvas->GetAmbiguousOverlayRegions(Regions);
	TestEqual(TEXT("A rendering layer selected: no overlay"), Regions.Num(), 0);
	Fixture.Select(Feet.Id);
	Rig.Canvas->GetAmbiguousOverlayRegions(Regions);
	if (TestEqual(TEXT("The flagged layer selected: the body's regions are drawn"), Regions.Num(), 1))
	{
		TestEqual(TEXT("The region drawn is the surface data's (authoring UV)"), Regions[0], Region);
	}

	SaveWidgetScreenshot(*this, SNew(SCharacterTattooBuilderUVCanvasView).Model(Fixture.Tool.Get()).ViewModel(Fixture.ViewModel), FIntPoint(460, 520),
		TEXT("TattooBuilderCanvas_AmbiguousOverlay"));

	// A drag off the region clears the overlay live (the issue follows the working state).
	FCharacterTattooBuilderLayer Moved = Fixture.Working(Feet.Id);
	Moved.UV.Center = FVector2D(0.7, 0.4);
	FText Error;
	TestTrue(TEXT("PreviewLayer off the region"), Fixture.Tool->PreviewLayer(Moved, Error));
	Rig.Canvas->GetAmbiguousOverlayRegions(Regions);
	TestEqual(TEXT("Moved off: no overlay"), Regions.Num(), 0);
	Fixture.Tool->CancelPreview();
	Rig.Canvas->GetAmbiguousOverlayRegions(Regions);
	TestEqual(TEXT("Back on the region after cancel"), Regions.Num(), 1);

	// Another body without the overlap: nothing to draw.
	TestTrue(TEXT("SetBody(m_med)"), Fixture.Tool->SetBody(TEXT("m_med"), Error));
	Rig.Canvas->GetAmbiguousOverlayRegions(Regions);
	TestEqual(TEXT("m_med: no overlay"), Regions.Num(), 0);
	TestTrue(TEXT("SetBody(f_med)"), Fixture.Tool->SetBody(TEXT("f_med"), Error));
	Rig.Canvas->GetAmbiguousOverlayRegions(Regions);
	TestEqual(TEXT("f_med again: overlay"), Regions.Num(), 1);

	// Hidden layers are never flagged, so their selection shows no overlay (and the canvas doesn't edit hidden layers).
	TestTrue(TEXT("Hide the flagged layer"), Fixture.Tool->SetLayerVisible(Feet.Id, false, Error));
	Rig.Canvas->GetAmbiguousOverlayRegions(Regions);
	TestEqual(TEXT("Hidden: no overlay"), Regions.Num(), 0);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Footprints, keyboard transforms, Hide outfit, stamp rows, canvas drop, rotate handle, canvas paint cost.

namespace UE::CharacterEditToolsEditor::Tattoo::Tests
{
	/** A stamp layer anchored on InSurface (anchor triangle 0; it does not resolve on the fixture's data-less surfaces). */
	static FCharacterTattooBuilderLayer MakeStampLayer(FName InSurface, UTexture2D* InArtwork, const FString& InName = TEXT("Stamp"))
	{
		FCharacterTattooBuilderLayer Layer;
		Layer.Id = FGuid::NewGuid();
		Layer.Name = InName;
		Layer.Kind = ECharacterTattooBuilderLayerKind::Stamp;
		Layer.Artwork = InArtwork;
		Layer.Stamp.Anchor.Surface = InSurface;
		Layer.Stamp.Anchor.Triangle = 0;
		Layer.Stamp.SizeCm = FVector2D(10.0, 10.0);
		Layer.Stamp.DepthCm = 3.f;
		return Layer;
	}

	/** A footprint of InLayer covering the UV square [InMin, InMax] with InCells x InCells x 2 triangles, feather InFeather. */
	static FCharacterTattooBuilderStampFootprint MakeSquareFootprint(const FGuid& InLayer, FName InSurface, const FVector2f& InMin, const FVector2f& InMax,
		int32 InCells = 1, float InFeather = 1.f)
	{
		FCharacterTattooBuilderStampFootprint Footprint;
		Footprint.LayerId = InLayer;
		Footprint.Surface = InSurface;
		const FVector2f Step = (InMax - InMin) / static_cast<float>(InCells);
		for (int32 Y = 0; Y < InCells; ++Y)
		{
			for (int32 X = 0; X < InCells; ++X)
			{
				const FVector2f A = InMin + Step * FVector2f(X, Y);
				const FVector2f Corners[6] = { A, A + FVector2f(Step.X, 0.f), A + Step, A, A + Step, A + FVector2f(0.f, Step.Y) };
				for (const FVector2f& Corner : Corners)
				{
					Footprint.CanvasUVs.Add(Corner);
					Footprint.ArtworkUVs.Add((Corner - InMin) / (InMax - InMin));
					Footprint.Feather.Add(InFeather);
				}
			}
		}
		return Footprint;
	}

	static FDragDropEvent DragEvent(const FVector2D& InScreen, const TSharedPtr<FDragDropOperation>& InOperation)
	{
		return FDragDropEvent(Pointer(InScreen, FKey()), InOperation);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasFootprintsTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.Footprints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasFootprintsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const TStrongObjectPtr<UTexture2D> Green(MakeSolidTexture(FColor(40, 200, 90), 8, 8));
	const FCharacterTattooBuilderLayer UVBelow = MakeLayer(BodySurface, FVector2D(0.3, 0.3), FVector2D(0.2, 0.2), nullptr, 0.f, TEXT("UV below"));
	const FCharacterTattooBuilderLayer Stamp = MakeStampLayer(BodySurface, Green.Get(), TEXT("Stamp"));
	const FCharacterTattooBuilderLayer UVAbove = MakeLayer(BodySurface, FVector2D(0.7, 0.7), FVector2D(0.2, 0.2), nullptr, 0.f, TEXT("UV above"));
	const FCharacterTattooBuilderLayer FaceStamp = MakeStampLayer(FaceSurface, Green.Get(), TEXT("Face stamp"));
	FModelFixture Fixture({ UVBelow, Stamp, UVAbove, FaceStamp });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);

	// The canvas draws what the model's GetStampFootprints returns; a fixed source here: the stamp covers [0.25, 0.75]^2 on
	// Body (over the lower UV layer, under the upper one), the face stamp a Face square, and a stale entry of another surface.
	int32 SourceCalls = 0;
	Rig.Canvas->SetFootprintSource([&](FName InSurface, TArray<FCharacterTattooBuilderStampFootprint>& OutFootprints)
	{
		++SourceCalls;
		OutFootprints.Add(MakeSquareFootprint(Stamp.Id, BodySurface, FVector2f(0.25f), FVector2f(0.75f), 4, 0.5f));
		OutFootprints.Add(MakeSquareFootprint(FaceStamp.Id, FaceSurface, FVector2f(0.1f), FVector2f(0.2f)));
		return true;
	});

	TArray<FCharacterTattooBuilderStampFootprint> Footprints;
	Rig.Canvas->GetFootprints(Footprints);
	TestEqual(TEXT("Body canvas: the Body footprint only"), Footprints.Num(), 1);
	TestTrue(TEXT("It is the stamp's"), Footprints.Num() == 1 && Footprints[0].LayerId == Stamp.Id);

	// Paint and hit tests read the cached footprints; the source is asked again only after a change.
	{
		const int32 CallsBefore = SourceCalls;
		Rig.Canvas->GetFootprints(Footprints);
		Rig.Canvas->FindFootprintAt(FVector2D(0.5, 0.5));
		Rig.Canvas->FindFootprintAt(FVector2D(0.9, 0.9));
		TestEqual(TEXT("Cached: repeated reads and hit tests do not ask the source"), SourceCalls, CallsBefore);
		Fixture.Tool->OnOutputsUpdatedNative.Broadcast(Fixture.Tool->GetRevision());
		Rig.Canvas->GetFootprints(Footprints);
		TestEqual(TEXT("OnOutputsUpdated refreshes the cache once"), SourceCalls, CallsBefore + 1);
		Fixture.Tool->OnStampPreviewReadyNative.Broadcast(NAME_None);
		Rig.Canvas->FindFootprintAt(FVector2D(0.5, 0.5));
		TestEqual(TEXT("OnStampPreviewReady refreshes the cache once"), SourceCalls, CallsBefore + 2);
		FText RevisionError;
		TestTrue(TEXT("An edit bumps the model revision"), Fixture.Tool->SetLayerVisible(UVBelow.Id, false, RevisionError) && Fixture.Tool->SetLayerVisible(UVBelow.Id, true, RevisionError));
		Rig.Canvas->GetFootprints(Footprints);
		TestEqual(TEXT("A model revision change refreshes the cache once"), SourceCalls, CallsBefore + 3);
		Fixture.Commits = 0;
	}

	// Click: the footprint selects its stamp (no drag, no commit); a higher UV layer still wins where it overlaps; a lower one loses.
	Rig.Press(FVector2D(0.5, 0.5));
	Rig.Release(FVector2D(0.5, 0.5));
	TestEqual(TEXT("A click on the footprint selects the stamp"), Fixture.Tool->GetSelectedLayer(), Stamp.Id);
	TestEqual(TEXT("No drag starts on a stamp"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::None);
	Rig.Press(FVector2D(0.3, 0.3));
	Rig.Release(FVector2D(0.3, 0.3));
	TestEqual(TEXT("The stamp above the lower UV layer wins"), Fixture.Tool->GetSelectedLayer(), Stamp.Id);
	Rig.Press(FVector2D(0.7, 0.7));
	Rig.Release(FVector2D(0.7, 0.7));
	TestEqual(TEXT("The UV layer above the stamp wins"), Fixture.Tool->GetSelectedLayer(), UVAbove.Id);
	Rig.Press(FVector2D(0.9, 0.1));
	Rig.Release(FVector2D(0.9, 0.1));
	TestFalse(TEXT("Outside every footprint and layer: deselect"), Fixture.Tool->GetSelectedLayer().IsValid());
	TestEqual(TEXT("Clicks commit nothing"), Fixture.Commits, 0);

	// Hidden stamps are not hit.
	{
		FText Error;
		TestTrue(TEXT("Hide the stamp"), Fixture.Tool->SetLayerVisible(Stamp.Id, false, Error));
		TestFalse(TEXT("A hidden stamp's footprint is not hit"), Rig.Canvas->FindFootprintAt(FVector2D(0.5, 0.5)).IsValid());
		TestTrue(TEXT("Show the stamp"), Fixture.Tool->SetLayerVisible(Stamp.Id, true, Error));
	}

	// "Footprints" toggle = the ToggleFootprints command on the canvas command list (no default chord): off draws and hits nothing.
	const TSharedPtr<FUICommandList> Commands = Rig.Canvas->GetCommandList();
	const TSharedPtr<FUICommandInfo> Toggle = FCharacterTattooBuilderCommands::Get().ToggleFootprints;
	TestTrue(TEXT("Footprints are on by default"), Fixture.ViewModel->IsFootprintsShown());
	const FUIAction* ToggleAction = Commands->GetActionForCommand(Toggle);
	TestTrue(TEXT("ToggleFootprints is mapped on the canvas"), ToggleAction != nullptr);
	TestTrue(TEXT("ToggleFootprints reads checked"), ToggleAction && ToggleAction->GetCheckState() == ECheckBoxState::Checked);
	TestTrue(TEXT("ToggleFootprints runs"), Commands->ExecuteAction(Toggle.ToSharedRef()));
	TestFalse(TEXT("Footprints off"), Fixture.ViewModel->IsFootprintsShown());
	const int32 CallsWhenOff = SourceCalls;
	Rig.Canvas->GetFootprints(Footprints);
	TestEqual(TEXT("Off: no footprints"), Footprints.Num(), 0);
	TestEqual(TEXT("Off: the model is not asked"), SourceCalls, CallsWhenOff);
	TestFalse(TEXT("Off: footprints are not hit"), Rig.Canvas->FindFootprintAt(FVector2D(0.5, 0.5)).IsValid());
	Commands->ExecuteAction(Toggle.ToSharedRef());
	TestTrue(TEXT("Footprints back on"), Fixture.ViewModel->IsFootprintsShown());

	// Face canvas: the face stamp's footprint.
	FText Error;
	TestTrue(TEXT("Face tab"), Fixture.Tool->SetActiveSurface(FaceSurface, Error));
	TestEqual(TEXT("Face canvas: the face footprint"), Rig.Canvas->FindFootprintAt(FVector2D(0.15, 0.15)), FaceStamp.Id);
	TestTrue(TEXT("Body tab"), Fixture.Tool->SetActiveSurface(BodySurface, Error));

	// Without a test source the canvas asks the model; the stamps here have no surface data, so nothing is ready (and no box fallback).
	Rig.Canvas->SetFootprintSource(nullptr);
	Rig.Canvas->GetFootprints(Footprints);
	AddInfo(FString::Printf(TEXT("Model footprints of unresolved stamps on Body: %d (expected 0: no surface data)."), Footprints.Num()));
	TestEqual(TEXT("Unresolved stamps have no footprint (no box fallback)"), Footprints.Num(), 0);

	// Picture: the selected stamp outlined, feathered at 50 %.
	Fixture.Select(Stamp.Id);
	const TSharedRef<SCharacterTattooBuilderUVCanvasView> View = SNew(SCharacterTattooBuilderUVCanvasView).Model(Fixture.Tool.Get()).ViewModel(Fixture.ViewModel);
	View->GetCanvas()->SetFootprintSource([&](FName InSurface, TArray<FCharacterTattooBuilderStampFootprint>& OutFootprints)
	{
		OutFootprints.Add(MakeSquareFootprint(Stamp.Id, BodySurface, FVector2f(0.25f), FVector2f(0.75f), 4, 0.5f));
		return true;
	});
	SaveWidgetScreenshot(*this, View, FIntPoint(460, 560), TEXT("TattooBuilderCanvas_Footprints"));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasKeyboardTransformTest, "CharacterCreationTools.TattooBuilder.UI.CanvasKeyboardTransform",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasKeyboardTransformTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	// The transform commands act on the selected UV layer through ScaleLayer/RotateLayer on the canvas and stack.
	const FCharacterTattooBuilderLayer A = MakeLayer(BodySurface, FVector2D(0.4, 0.4), FVector2D(0.2, 0.1), nullptr, 10.f, TEXT("A"));
	FModelFixture Fixture({ A });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	const FCharacterTattooBuilderCommands& Commands = FCharacterTattooBuilderCommands::Get();
	const FInputChord GrowChord = Commands.GrowLayer->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord ShrinkChord = Commands.ShrinkLayer->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord RotateLeftChord = Commands.RotateLayerLeft->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord RotateRightChord = Commands.RotateLayerRight->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FInputChord CancelChord = Commands.CancelGesture->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	TestEqual(TEXT("GrowLayer default W"), Commands.GrowLayer->GetDefaultChord(EMultipleKeyBindingIndex::Primary), FInputChord(EKeys::W));
	TestEqual(TEXT("RotateLayerLeft default A"), Commands.RotateLayerLeft->GetDefaultChord(EMultipleKeyBindingIndex::Primary), FInputChord(EKeys::A));

	// Without a selection the commands don't run.
	TestFalse(TEXT("Grow without a selection is not handled"), Rig.KeyDown(GrowChord).IsEventHandled());

	Fixture.Select(A.Id);
	TestTrue(TEXT("Grow is handled with a selection"), Rig.KeyDown(GrowChord).IsEventHandled());
	const float Factor = Fixture.Config->Viewport.KeyboardResizeFactor;
	const float Degrees = Fixture.Config->Viewport.KeyboardRotateDegrees;
	TestTrue(TEXT("Grow scales by KeyboardResizeFactor about the centre"), NearlyEqual(Fixture.Committed(A.Id).UV.Size, A.UV.Size * Factor, 1e-5)
		&& NearlyEqual(Fixture.Committed(A.Id).UV.Center, A.UV.Center, 1e-9));
	TestEqual(TEXT("Grow is one commit"), Fixture.Commits, 1);
	Rig.KeyDown(ShrinkChord);
	TestTrue(TEXT("ShrinkLayer shrinks back"), NearlyEqual(Fixture.Committed(A.Id).UV.Size, A.UV.Size, 1e-5));
	Rig.KeyDown(RotateLeftChord);
	// RotateLayerLeft turns a UV layer left on the canvas: UV rotation is clockwise on the canvas, so RotationDegrees decreases.
	const float AfterA = Fixture.Committed(A.Id).UV.RotationDegrees;
	TestTrue(*FString::Printf(TEXT("RotateLayerLeft decreases rotation by KeyboardRotateDegrees (%.2f -> %.2f)"), A.UV.RotationDegrees, AfterA),
		FMath::IsNearlyEqual(AfterA, A.UV.RotationDegrees - Degrees, 1e-3f));
	Rig.KeyDown(RotateRightChord);
	TestTrue(TEXT("RotateLayerRight rotates back"), FMath::IsNearlyEqual(Fixture.Committed(A.Id).UV.RotationDegrees, A.UV.RotationDegrees, 1e-3f));
	TestEqual(TEXT("Four command chords, four commits"), Fixture.Commits, 4);

	// The stack takes the same commands.
	const TSharedRef<SCharacterTattooBuilderLayerStack> Stack = SNew(SCharacterTattooBuilderLayerStack).Model(Fixture.Tool.Get()).ViewModel(Fixture.ViewModel);
	TestTrue(TEXT("GrowLayer in the stack"), Stack->OnKeyDown(FGeometry::MakeRoot(FVector2f(300.f, 400.f), FSlateLayoutTransform()), Key(GrowChord)).IsEventHandled());
	TestTrue(TEXT("GrowLayer in the stack grows"), NearlyEqual(Fixture.Committed(A.Id).UV.Size, A.UV.Size * Factor, 1e-5));

	// No transform during a live drag (the key is swallowed).
	const FVector2D SizeBefore = Fixture.Working(A.Id).UV.Size;
	Rig.Press(A.UV.Center);
	Rig.Move(A.UV.Center + FVector2D(0.05, 0.0));
	Rig.KeyDown(GrowChord);
	TestTrue(TEXT("GrowLayer during a drag changes nothing"), NearlyEqual(Fixture.Working(A.Id).UV.Size, SizeBefore, 1e-9));
	Rig.KeyDown(CancelChord);

	// Remap: Alt+K grows, the previous chord no longer does.
	const FInputChord GrowDefault = Commands.GrowLayer->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	ON_SCOPE_EXIT
	{
		Commands.GrowLayer->SetActiveChord(GrowDefault, EMultipleKeyBindingIndex::Primary);
	};
	Commands.GrowLayer->SetActiveChord(FInputChord(EModifierKey::Alt, EKeys::K), EMultipleKeyBindingIndex::Primary);
	const int32 CommitsBefore = Fixture.Commits;
	TestFalse(TEXT("The previous Grow chord no longer works after the remap"), Rig.KeyDown(GrowChord).IsEventHandled());
	TestTrue(TEXT("Alt+K grows"), Rig.KeyDown(FInputChord(EModifierKey::Alt, EKeys::K)).IsEventHandled());
	TestEqual(TEXT("Alt+K commits"), Fixture.Commits, CommitsBefore + 1);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUIHideOutfitToggleTest, "CharacterCreationTools.TattooBuilder.UI.HideOutfitToggle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUIHideOutfitToggleTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	FModelFixture Fixture({});
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	const TSharedPtr<FUICommandList> Commands = Rig.Canvas->GetCommandList();
	const TSharedPtr<FUICommandInfo> Toggle = FCharacterTattooBuilderCommands::Get().ToggleHideOutfit;
	const FUIAction* Action = Commands->GetActionForCommand(Toggle);
	if (Action == nullptr)
	{
		AddError(TEXT("ToggleHideOutfit is mapped on the canvas"));
		return false;
	}
	TestFalse(TEXT("No host service: disabled"), Action->CanExecute());

	const TStrongObjectPtr<UCharacterTattooBuilderUITestWardrobe> Wardrobe(NewObject<UCharacterTattooBuilderUITestWardrobe>());
	Fixture.Tool->SetWardrobeVisibility(TScriptInterface<ICharacterEditWardrobeVisibility>(Wardrobe.Get()));
	TestTrue(TEXT("The tool can hide the outfit through the host service"), Fixture.Tool->CanHideWardrobe());
	TestTrue(TEXT("Service with an outfit: enabled"), Action->CanExecute());
	TestEqual(TEXT("Unchecked at start"), Action->GetCheckState(), ECheckBoxState::Unchecked);
	TestTrue(TEXT("Toggle hides"), Commands->ExecuteAction(Toggle.ToSharedRef()));
	TestTrue(TEXT("The host hides the outfit for the tool"), Wardrobe->IsWardrobeHidden() && Fixture.Tool->IsWardrobeHidden());
	TestEqual(TEXT("Checked while hidden"), Action->GetCheckState(), ECheckBoxState::Checked);
	TestEqual(TEXT("Hide outfit is not an edit (no commit)"), Fixture.Commits, 0);
	Commands->ExecuteAction(Toggle.ToSharedRef());
	TestFalse(TEXT("Toggle again shows it"), Wardrobe->IsWardrobeHidden());

	// Nothing to hide, or the config forbids it: disabled.
	Wardrobe->bHideable = false;
	TestFalse(TEXT("Nothing hideable: disabled"), Action->CanExecute());
	Wardrobe->bHideable = true;
	Fixture.Config->Viewport.bAllowHideOutfit = false;
	TestFalse(TEXT("Viewport.bAllowHideOutfit off: disabled"), Action->CanExecute());
	Fixture.Config->Viewport.bAllowHideOutfit = true;

	// The config forbidding it while the outfit is hidden must not trap the user; showing again stays allowed.
	TestTrue(TEXT("Hide again"), Commands->ExecuteAction(Toggle.ToSharedRef()) && Wardrobe->IsWardrobeHidden());
	Fixture.Config->Viewport.bAllowHideOutfit = false;
	TestTrue(TEXT("Hidden, bAllowHideOutfit off: still enabled to show the outfit"), Action->CanExecute());
	Commands->ExecuteAction(Toggle.ToSharedRef());
	TestFalse(*FString::Printf(TEXT("Showing the outfit again is allowed while Viewport.bAllowHideOutfit is off (last error '%s')"),
		*Fixture.ViewModel->GetLastError().ToString()), Wardrobe->IsWardrobeHidden());
	TestFalse(TEXT("Shown, bAllowHideOutfit off: disabled"), Action->CanExecute());
	Fixture.Config->Viewport.bAllowHideOutfit = true;

	// The toggle acts on the tool's own request only. Another requester hiding the outfit is neither released nor
	// counted as the tool's: the toggle stays unchecked, adds the tool's request, and toggling back leaves the other request in place.
	const FName OtherRequester = TEXT("OtherRequester");
	Wardrobe->SetWardrobeHidden(OtherRequester, true);
	TestEqual(TEXT("Another requester's hide: unchecked (not the tool's request)"), Action->GetCheckState(), ECheckBoxState::Unchecked);
	TestFalse(TEXT("... and IsWardrobeHiddenByTool is false"), Fixture.Tool->IsWardrobeHiddenByTool());
	Commands->ExecuteAction(Toggle.ToSharedRef());
	TestTrue(TEXT("Toggle adds the tool's own request"), Fixture.Tool->IsWardrobeHiddenByTool() && Wardrobe->Requesters.Num() == 2);
	Wardrobe->SetWardrobeHidden(OtherRequester, false);
	TestTrue(TEXT("The other requester releasing keeps the tool's request"), Fixture.Tool->IsWardrobeHiddenByTool() && Wardrobe->IsWardrobeHidden());
	Commands->ExecuteAction(Toggle.ToSharedRef());
	TestFalse(TEXT("Toggling back releases the tool's request: the outfit shows"), Wardrobe->IsWardrobeHidden() || Fixture.Tool->IsWardrobeHiddenByTool());
	Wardrobe->SetWardrobeHidden(OtherRequester, true);
	Commands->ExecuteAction(Toggle.ToSharedRef());
	Commands->ExecuteAction(Toggle.ToSharedRef());
	TestTrue(TEXT("Toggling twice never releases another requester's hide"), Wardrobe->Requesters.Num() == 1 && Wardrobe->Requesters.Contains(OtherRequester));
	Wardrobe->SetWardrobeHidden(OtherRequester, false);

	// The fixture's Shutdown releases the tool's request (Tool.Wardrobe); leave it shown here.
	Fixture.Tool->SetWardrobeVisibility(nullptr);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUILayerStackStampsTest, "CharacterCreationTools.TattooBuilder.UI.LayerStack.Stamps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUILayerStackStampsTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	const FCharacterTattooBuilderLayer Body = MakeLayer(BodySurface, FVector2D(0.3, 0.3), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("Body art"));
	const FCharacterTattooBuilderLayer Face = MakeLayer(FaceSurface, FVector2D(0.5, 0.5), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("Face art"));
	const FCharacterTattooBuilderLayer Stamp = MakeStampLayer(BodySurface, nullptr, TEXT("Shoulder stamp"));
	FModelFixture Fixture({ Body, Face, Stamp });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	const TSharedRef<SCharacterTattooBuilderLayerStack> Stack = SNew(SCharacterTattooBuilderLayerStack).Model(Fixture.Tool.Get()).ViewModel(Fixture.ViewModel);
	TestEqual(TEXT("Stamp rows are rows like the others"), Stack->GetRowIds(), TArray<FGuid>({ Stamp.Id, Face.Id, Body.Id }));

	// The Kind column shows "Body UV" / "Face UV" / "Surface stamp"; the stamp's tooltip names its anchor surface.
	TestEqual(TEXT("Kind 'Body UV'"), Stack->GetKindText(Body.Id).ToString(), FString(TEXT("Body UV")));
	TestEqual(TEXT("Kind 'Face UV'"), Stack->GetKindText(Face.Id).ToString(), FString(TEXT("Face UV")));
	TestEqual(TEXT("Kind 'Surface stamp'"), Stack->GetKindText(Stamp.Id).ToString(), FString(TEXT("Surface stamp")));
	TestTrue(TEXT("The stamp kind tooltip names the anchor surface"), Stack->GetKindTip(Stamp.Id).ToString().Contains(TEXT("anchored on Body")));
	{
		// The transform keys come from the commands' active chords (remappable), not from a literal.
		const FText GrowChord = FCharacterTattooBuilderCommands::Get().GrowLayer->GetInputText();
		TestTrue(*FString::Printf(TEXT("The stamp kind tooltip spells the Grow chord '%s'"), *GrowChord.ToString()),
			GrowChord.IsEmpty() || Stack->GetKindTip(Stamp.Id).ToString().Contains(GrowChord.ToString()));
	}
	TestTrue(TEXT("UV rows have no kind tooltip"), Stack->GetKindTip(Body.Id).IsEmpty());

	// Issue icon: an anchor that does not resolve (no surface data here) is the UnresolvedAnchor issue.
	const FText Warning = Stack->GetRowWarning(Stamp.Id);
	AddInfo(FString::Printf(TEXT("Stamp row warning: '%s'"), *Warning.ToString()));
	TestFalse(TEXT("The unresolved stamp row shows a warning"), Warning.IsEmpty());
	TestTrue(TEXT("UV rows show none"), Stack->GetRowWarning(Body.Id).IsEmpty());

	// Ratio link, visibility, rename, reorder and duplicate work on stamps too.
	TestTrue(TEXT("Ratio link on a stamp"), Stack->ToggleAspectLock(Stamp.Id));
	TestFalse(TEXT("The stamp's ratio is unlocked"), Fixture.Committed(Stamp.Id).bAspectLocked);
	TestTrue(TEXT("Hide the stamp"), Stack->ToggleVisibility(Stamp.Id));
	TestFalse(TEXT("The stamp is hidden"), Fixture.Committed(Stamp.Id).bVisible);
	TestTrue(TEXT("Rename the stamp"), Stack->RenameLayer(Stamp.Id, TEXT("Rose stamp")));
	TestTrue(TEXT("Move the stamp down"), Stack->MoveLayerBy(Stamp.Id, -1));
	TestEqual(TEXT("Rows after the move"), Stack->GetRowIds(), TArray<FGuid>({ Face.Id, Stamp.Id, Body.Id }));
	TestTrue(TEXT("Select the stamp from the stack"), Stack->SelectLayer(Stamp.Id));
	TestEqual(TEXT("The model selects the stamp"), Fixture.Tool->GetSelectedLayer(), Stamp.Id);

	// W on the stack scales the selected stamp (ratio-clamped cm).
	const FGeometry StackGeometry = FGeometry::MakeRoot(FVector2f(300.f, 400.f), FSlateLayoutTransform());
	const FInputChord GrowChord = FCharacterTattooBuilderCommands::Get().GrowLayer->GetActiveChord(EMultipleKeyBindingIndex::Primary).Get();
	const FVector2D SizeBefore = Fixture.Committed(Stamp.Id).Stamp.SizeCm;
	Stack->OnKeyDown(StackGeometry, Key(GrowChord));
	TestTrue(*FString::Printf(TEXT("Grow scales the stamp (last error '%s')"), *Fixture.ViewModel->GetLastError().ToString()), Fixture.Committed(Stamp.Id).Stamp.SizeCm.X > SizeBefore.X);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasDropTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.Drop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasDropTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	FModelFixture Fixture({}, /*bInPresets*/ true);
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	const TStrongObjectPtr<UTexture2D> Wide(MakeSolidTexture(FColor(200, 120, 40), 8, 4));

	// A project texture (no preset): ghost over the atlas, no ghost outside, then a drop adds a UV layer at the drop UV.
	const TSharedRef<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp> Operation = UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp::New(Wide.Get(), NAME_None, Fixture.ViewModel.ToSharedRef());
	Rig.Canvas->OnDragEnter(Rig.Geometry, DragEvent(Rig.At(FVector2D(0.6, 0.4)), Operation));
	TestTrue(TEXT("Drag over the atlas is accepted"), Rig.Canvas->OnDragOver(Rig.Geometry, DragEvent(Rig.At(FVector2D(0.6, 0.4)), Operation)).IsEventHandled());
	FVector2D GhostCenter;
	FVector2D GhostSize;
	TestTrue(TEXT("A drop ghost shows"), Rig.Canvas->GetDropPreview(GhostCenter, GhostSize));
	TestTrue(TEXT("The ghost sits under the pointer"), NearlyEqual(GhostCenter, FVector2D(0.6, 0.4), 1e-6));
	TestTrue(*FString::Printf(TEXT("The ghost has the drop size (%.3f x %.3f): default width, texture aspect"), GhostSize.X, GhostSize.Y),
		NearlyEqual(GhostSize, FVector2D(0.15, 0.075), 1e-5));
	TestFalse(TEXT("Over the margin (outside the atlas): not accepted"), Rig.Canvas->OnDragOver(Rig.Geometry, DragEvent(FVector2D(4.0, 4.0), Operation)).IsEventHandled());
	TestFalse(TEXT("No ghost outside the atlas"), Rig.Canvas->GetDropPreview(GhostCenter, GhostSize));
	TestFalse(TEXT("A drop outside the atlas is not taken"), Rig.Canvas->OnDrop(Rig.Geometry, DragEvent(FVector2D(4.0, 4.0), Operation)).IsEventHandled());
	TestEqual(TEXT("Nothing added outside"), Fixture.Tool->GetLayers().Num(), 0);

	TestTrue(TEXT("Drop on the atlas is handled"), Rig.Canvas->OnDrop(Rig.Geometry, DragEvent(Rig.At(FVector2D(0.6, 0.4)), Operation)).IsEventHandled());
	if (TestEqual(TEXT("The drop adds one layer"), Fixture.Tool->GetLayers().Num(), 1))
	{
		const FCharacterTattooBuilderLayer Added = Fixture.Tool->GetLayers()[0];
		TestEqual(TEXT("A UV layer"), Added.Kind, ECharacterTattooBuilderLayerKind::UV);
		TestEqual(TEXT("On the active surface"), Added.UV.Surface, BodySurface);
		TestTrue(TEXT("Centred at the drop UV"), NearlyEqual(Added.UV.Center, FVector2D(0.6, 0.4), 1e-6));
		TestTrue(*FString::Printf(TEXT("Width 0.15, height from the aspect (%.3f x %.3f)"), Added.UV.Size.X, Added.UV.Size.Y), NearlyEqual(Added.UV.Size, FVector2D(0.15, 0.075), 1e-5));
		TestEqual(TEXT("With the dragged artwork"), Added.Artwork.Get(), Wide.Get());
		TestEqual(TEXT("The new layer is selected"), Fixture.Tool->GetSelectedLayer(), Added.Id);
	}
	TestEqual(TEXT("One drop, one commit"), Fixture.Commits, 1);
	TestFalse(TEXT("The ghost is gone after the drop"), Rig.Canvas->GetDropPreview(GhostCenter, GhostSize));

	// A preset tile: AddPresetLayer at the drop UV (preset defaults), on the Face canvas.
	FText Error;
	TestTrue(TEXT("Face tab"), Fixture.Tool->SetActiveSurface(FaceSurface, Error));
	const TSharedRef<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp> PresetOperation = UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp::New(Fixture.Red.Get(), TEXT("Preset0"), Fixture.ViewModel.ToSharedRef());
	TestTrue(TEXT("Preset drop is handled"), Rig.Canvas->OnDrop(Rig.Geometry, DragEvent(Rig.At(FVector2D(0.3, 0.7)), PresetOperation)).IsEventHandled());
	if (TestEqual(TEXT("The preset drop adds a layer"), Fixture.Tool->GetLayers().Num(), 2))
	{
		const FCharacterTattooBuilderLayer Added = Fixture.Tool->GetLayers()[1];
		TestEqual(TEXT("Preset layer on Face"), Added.UV.Surface, FaceSurface);
		TestTrue(TEXT("Preset layer at the drop UV"), NearlyEqual(Added.UV.Center, FVector2D(0.3, 0.7), 1e-6));
		TestEqual(TEXT("Preset artwork"), Added.Artwork.Get(), Fixture.Red.Get());
	}

	// A tile of another session (another view-model) is refused.
	const TSharedPtr<FCharacterTattooBuilderViewModel> Other = MakeShared<FCharacterTattooBuilderViewModel>(Fixture.Tool.Get());
	const TSharedRef<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp> Foreign = UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp::New(Wide.Get(), NAME_None, Other.ToSharedRef());
	TestFalse(TEXT("A foreign session's tile is not accepted"), Rig.Canvas->OnDrop(Rig.Geometry, DragEvent(Rig.At(FVector2D(0.5, 0.5)), Foreign)).IsEventHandled());
	TestEqual(TEXT("Nothing added from a foreign tile"), Fixture.Tool->GetLayers().Num(), 2);
	AddInfo(TEXT("The drag decorator (64 px tile) and the gallery side (UI.Gallery.DragToCanvas) are S5-L's."));
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUICanvasRotateHandleTopTest, "CharacterCreationTools.TattooBuilder.UI.Canvas.RotateHandleTop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUICanvasRotateHandleTopTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	namespace UVUtils = UE::CharacterEditTools::Tattoo::UVUtils;

	// A layer near the atlas top would have its rotate handle above the widget (unreachable at 100 %): it flips below the layer.
	const FCharacterTattooBuilderLayer Top = MakeLayer(BodySurface, FVector2D(0.5, 0.04), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("Top"));
	const FCharacterTattooBuilderLayer Middle = MakeLayer(BodySurface, FVector2D(0.5, 0.6), FVector2D(0.1, 0.1), nullptr, 0.f, TEXT("Middle"));
	FModelFixture Fixture({ Top, Middle });
	if (!RequireModel(*this, Fixture))
	{
		return false;
	}
	FCanvasRig Rig(Fixture);
	TestFalse(TEXT("A layer in the middle keeps the handle above"), Rig.Canvas->IsRotateHandleFlipped(CanvasSize, Middle));
	TestTrue(TEXT("A layer at the atlas top flips the handle below"), Rig.Canvas->IsRotateHandleFlipped(CanvasSize, Top));
	const FVector2D HandleUV = UVUtils::HandlePoint(Top.UV.Center, Top.UV.Size, Top.UV.RotationDegrees, Rig.Canvas->GetHandle(CanvasSize, Top, SCharacterTattooBuilderUVCanvas::RotateHandleIndex));
	const FVector2D HandleLocal = Rig.At(HandleUV);
	TestTrue(*FString::Printf(TEXT("The flipped handle is inside the widget (%.1f, %.1f)"), HandleLocal.X, HandleLocal.Y),
		HandleLocal.Y > SCharacterTattooBuilderUVCanvas::HandlePickRadius && HandleLocal.Y < CanvasSize.Y - SCharacterTattooBuilderUVCanvas::HandlePickRadius);

	// Grab it and rotate: the angle follows the pointer around the centre as with the usual handle.
	Fixture.Select(Top.Id);
	TestTrue(TEXT("Press on the flipped handle"), Rig.PressLocal(HandleLocal).IsEventHandled());
	TestEqual(TEXT("It starts a rotation"), Rig.Canvas->GetDragMode(), SCharacterTattooBuilderUVCanvas::EDragMode::Rotate);
	// Quarter turn around the centre: from below the centre to its left (V down: clockwise on the canvas = +90).
	const FVector2D Arm = HandleUV - Top.UV.Center;
	const FVector2D Target = Top.UV.Center + FVector2D(-Arm.Y, Arm.X);
	Rig.MoveLocal(Rig.At(Target));
	Rig.ReleaseLocal(Rig.At(Target));
	TestTrue(*FString::Printf(TEXT("Rotated a quarter turn (%.2f)"), Fixture.Committed(Top.Id).UV.RotationDegrees),
		FMath::IsNearlyEqual(Fixture.Committed(Top.Id).UV.RotationDegrees, 90.f, 0.01f));
	TestEqual(TEXT("One commit"), Fixture.Commits, 1);
	return true;
}

// ---------------------------------------------------------------------------------------------------------------------

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderBenchmarkCanvasPaintTest, "CharacterCreationTools.TattooBuilder.Benchmark.CanvasPaint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderBenchmarkCanvasPaintTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	// Slate paint cost per frame of the canvas with 50 UV layers + 10 stamp footprints,
	// and with one 120k-triangle footprint (the per-surface budget; cached and rebuilt every frame), at panel and full-screen size. A render-target canvas is built only if Slate exceeds 2 ms per frame.
	// Rows: game-thread paint (SWindow::PaintWindow element generation, the whole canvas view) and, with a renderer, a whole frame
	// (paint + draw + GPU + readback through TakeScreenshot) minus the same window without layers; medians of warm frames.
	const TStrongObjectPtr<UTexture2D> Art(MakeSolidTexture(FColor(180, 60, 160), 64, 64));
	TArray<FCharacterTattooBuilderLayer> Layers;
	for (int32 Index = 0; Index < 50; ++Index)
	{
		Layers.Add(MakeLayer(BodySurface, FVector2D(0.1 + 0.8 * (Index % 10) / 9.0, 0.1 + 0.8 * (Index / 10) / 4.0), FVector2D(0.08, 0.08), Art.Get(), Index * 7.f,
			FString::Printf(TEXT("L%d"), Index)));
	}
	TArray<FCharacterTattooBuilderLayer> Stamps;
	for (int32 Index = 0; Index < 10; ++Index)
	{
		Stamps.Add(MakeStampLayer(BodySurface, Art.Get(), FString::Printf(TEXT("S%d"), Index)));
	}
	TArray<FCharacterTattooBuilderLayer> All = Layers;
	All.Append(Stamps);
	FModelFixture Fixture(All);
	FModelFixture Empty({});
	if (!RequireModel(*this, Fixture) || !RequireModel(*this, Empty))
	{
		return false;
	}
	Fixture.Select(Layers[25].Id);
	// 10 footprints of 2 x 30 x 30 = 1800 triangles each (a mid-size stamp on the body; per-surface budget is 120 000).
	TArray<FCharacterTattooBuilderStampFootprint> Footprints;
	for (int32 Index = 0; Index < Stamps.Num(); ++Index)
	{
		const FVector2f Min(0.05f + 0.09f * Index, 0.55f);
		Footprints.Add(MakeSquareFootprint(Stamps[Index].Id, BodySurface, Min, Min + FVector2f(0.12f, 0.2f), 30, 0.8f));
	}
	// The per-surface budget case, one footprint of 2 x 245 x 245 = 120 050 triangles (Limits.MaxFootprintTriangles 120 000),
	// drawn from the canvas cache (static view) and rebuilt every frame (what a drag or a model update costs).
	TArray<FCharacterTattooBuilderStampFootprint> BudgetFootprints;
	BudgetFootprints.Add(MakeSquareFootprint(Stamps[0].Id, BodySurface, FVector2f(0.1f, 0.5f), FVector2f(0.6f, 0.95f), 245, 0.8f));
	const int32 BudgetTriangles = BudgetFootprints[0].CanvasUVs.Num() / 3;
	AddInfo(FString::Printf(TEXT("TattooBuilder CanvasPaint: budget footprint of %d triangles."), BudgetTriangles));
	TestTrue(TEXT("The budget footprint has at least 120 000 triangles"), BudgetTriangles >= 120000);

	const bool bRender = FApp::CanEverRender() && !FParse::Param(FCommandLine::Get(), TEXT("nullrhi"));
	struct FRow
	{
		FString Case;
		FIntPoint Size;
		double PaintMs = 0.0;
		double FrameMs = -1.0;
	};
	TArray<FRow> Rows;
	constexpr int32 Frames = 40;
	auto Median = [](TArray<double>& InValues)
	{
		InValues.Sort();
		return InValues.IsEmpty() ? 0.0 : InValues[InValues.Num() / 2];
	};

	for (const FIntPoint Size : { FIntPoint(380, 520), FIntPoint(1920, 1080) })
	{
		for (int32 Case = 0; Case < 5; ++Case)
		{
			FModelFixture& Source = Case == 0 ? Empty : Fixture;
			const TSharedRef<SCharacterTattooBuilderUVCanvasView> View = SNew(SCharacterTattooBuilderUVCanvasView).Model(Source.Tool.Get()).ViewModel(Source.ViewModel);
			const bool bRebuildEveryFrame = Case == 4;
			if (Case == 2)
			{
				View->GetCanvas()->SetFootprintSource([&Footprints](FName, TArray<FCharacterTattooBuilderStampFootprint>& OutFootprints)
				{
					OutFootprints = Footprints;
					return true;
				});
			}
			else if (Case >= 3)
			{
				View->GetCanvas()->SetFootprintSource([&BudgetFootprints](FName, TArray<FCharacterTattooBuilderStampFootprint>& OutFootprints)
				{
					OutFootprints = BudgetFootprints;
					return true;
				});
			}
			const TSharedRef<SWindow> Window = SNew(SWindow).ClientSize(FVector2f(Size)).SizingRule(ESizingRule::FixedSize).CreateTitleBar(false)
				.SupportsMaximize(false).SupportsMinimize(false).FocusWhenFirstShown(false).ActivationPolicy(EWindowActivationPolicy::Never)[View];
			FSlateApplication::Get().AddWindow(Window, bRender);
			const float Scale = FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor();
			Window->SlatePrepass(Scale);

			FRow& Row = Rows.AddDefaulted_GetRef();
			Row.Case = Case == 0 ? TEXT("empty") : Case == 1 ? TEXT("50 layers") : Case == 2 ? TEXT("50 layers + 10 footprints")
				: Case == 3 ? TEXT("50 layers + 120k-triangle footprint (cached)") : TEXT("50 layers + 120k-triangle footprint (rebuilt every frame)");
			Row.Size = Size;
			TArray<double> Paint;
			for (int32 Frame = 0; Frame < Frames + 5; ++Frame)
			{
				FSlateWindowElementList Elements(Window);
				if (bRebuildEveryFrame)
				{
					View->GetCanvas()->InvalidateFootprints();
				}
				const double Start = FPlatformTime::Seconds();
				Window->PaintWindow(FSlateApplication::Get().GetCurrentTime(), 0.016f, Elements, FWidgetStyle(), true);
				const double Ms = (FPlatformTime::Seconds() - Start) * 1000.0;
				if (Frame >= 5)
				{
					Paint.Add(Ms);
				}
			}
			Row.PaintMs = Median(Paint);
			if (bRender)
			{
				TArray<double> Frame;
				TArray<FColor> Pixels;
				FIntVector Captured;
				for (int32 Index = 0; Index < 12; ++Index)
				{
					Pixels.Reset();
					if (bRebuildEveryFrame)
					{
						View->GetCanvas()->InvalidateFootprints();
					}
					const double Start = FPlatformTime::Seconds();
					FSlateApplication::Get().TakeScreenshot(Window, Pixels, Captured);
					if (Index >= 2)
					{
						Frame.Add((FPlatformTime::Seconds() - Start) * 1000.0);
					}
				}
				Row.FrameMs = Median(Frame);
			}
			FSlateApplication::Get().RequestDestroyWindow(Window);
			FSlateApplication::Get().DestroyWindowImmediately(Window);
		}
	}

	FString Csv = TEXT("case,width,height,slate_paint_ms_median,frame_with_readback_ms_median,frame_minus_empty_ms,rhi\n");
	const FString Rhi = bRender ? FApp::GetGraphicsRHI() : FString(TEXT("null"));
	double WorstPaint = 0.0;
	for (const FRow& Row : Rows)
	{
		const FRow* Base = Rows.FindByPredicate([&Row](const FRow& InRow)
		{
			return InRow.Size == Row.Size && InRow.Case == TEXT("empty");
		});
		const double Delta = Row.FrameMs >= 0.0 && Base ? Row.FrameMs - Base->FrameMs : -1.0;
		Csv += FString::Printf(TEXT("%s,%d,%d,%.4f,%.4f,%.4f,%s\n"), *Row.Case, Row.Size.X, Row.Size.Y, Row.PaintMs, Row.FrameMs, Delta, *Rhi);
		AddInfo(FString::Printf(TEXT("TattooBuilder CanvasPaint %s %dx%d: Slate paint %.3f ms, frame %.3f ms (%.3f ms over empty)"),
			*Row.Case, Row.Size.X, Row.Size.Y, Row.PaintMs, Row.FrameMs, Delta));
		WorstPaint = FMath::Max(WorstPaint, Row.PaintMs);
	}
	FString Dir;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-TSBaselineDir="), Dir))
	{
		Dir = FPaths::ProjectSavedDir() / TEXT("TattooBuilder/Screenshots");
	}
	IFileManager::Get().MakeDirectory(*Dir, true);
	TestTrue(TEXT("canvas_paint.csv written"), FFileHelper::SaveStringToFile(Csv, *(Dir / TEXT("canvas_paint.csv"))));
	AddInfo(FString::Printf(TEXT("TattooBuilder CanvasPaint: worst Slate paint %.3f ms per frame -> %s (Q3: render-target canvas only above 2 ms)."), WorstPaint,
		WorstPaint > 2.0 ? TEXT("above 2 ms, a render-target canvas is warranted") : TEXT("Slate canvas kept")));
	return true;
}

/**
 * Tool model of Hide outfit (kept in the editor module with the test fake; the tool part needs no editor): the
 * host service's requests, the config switch, a service handed over when the host recreates its actor, and Shutdown releasing the request.
 * The fake itself first: requesters are counted and every call is recorded.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderToolWardrobeTest, "CharacterCreationTools.TattooBuilder.Tool.Wardrobe",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderToolWardrobeTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests;

	// The fake host outfit service: requesters are counted, every call is recorded.
	{
		const TStrongObjectPtr<UCharacterTattooBuilderUITestWardrobe> Fake(NewObject<UCharacterTattooBuilderUITestWardrobe>());
		Fake->SetWardrobeHidden(TEXT("A"), true);
		Fake->SetWardrobeHidden(TEXT("B"), true);
		Fake->SetWardrobeHidden(TEXT("A"), false);
		TestTrue(TEXT("One requester left keeps the outfit hidden"), Fake->IsWardrobeHidden());
		Fake->SetWardrobeHidden(TEXT("B"), false);
		TestFalse(TEXT("No requester shows the outfit"), Fake->IsWardrobeHidden());
		TestEqual(TEXT("Every call is recorded"), Fake->Calls.Num(), 4);
	}

	// A tool of its own on the fixture's config (the fixture's tool and view-model stay untouched).
	FModelFixture Fixture({});
	const FName ViewportToolName = TEXT("TattooBuilder");
	const TStrongObjectPtr<UCharacterEditTattooBuilderTool> ToolPtr(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage(), NAME_None, RF_Transient));
	{
		FCharacterTattooBuilderToolInitParams Params;
		Params.Config = Fixture.Config.Get();
		Params.ToolName = ViewportToolName;
		ToolPtr->Initialize(Params);
	}
	UCharacterEditTattooBuilderTool* Tool = ToolPtr.Get();
	FText Error;
	int32 Commits = 0;
	Tool->OnCommitted.AddLambda([&Commits](FConstStructView)
	{
		++Commits;
	});
	const FCharacterTattooBuilderState Before = Tool->GetState();

	TestFalse(TEXT("No service: nothing to hide"), Tool->CanHideWardrobe());
	TestFalse(TEXT("No service: refused"), Tool->SetWardrobeHidden(true, Error));
	TestTrue(*FString::Printf(TEXT("No service reason (%s)"), *Error.ToString()), Error.ToString().Contains(TEXT("outfit visibility service")));
	TestFalse(TEXT("No service: not hidden"), Tool->IsWardrobeHidden());

	const TStrongObjectPtr<UCharacterTattooBuilderUITestWardrobe> Service(NewObject<UCharacterTattooBuilderUITestWardrobe>());
	Tool->SetWardrobeVisibility(TScriptInterface<ICharacterEditWardrobeVisibility>(Service.Get()));
	TestTrue(TEXT("Service with cloth: can hide"), Tool->CanHideWardrobe());
	TestTrue(TEXT("Hide"), Tool->SetWardrobeHidden(true, Error));
	TestTrue(TEXT("The request is the tool's name"), Service->Requesters.Contains(ViewportToolName));
	TestTrue(TEXT("Hidden"), Tool->IsWardrobeHidden());
	TestTrue(TEXT("Show"), Tool->SetWardrobeHidden(false, Error));
	TestFalse(TEXT("Released"), Service->Requesters.Contains(ViewportToolName) || Tool->IsWardrobeHidden());
	TestTrue(TEXT("Not saved, not undone: the state is unchanged and nothing committed"), Tool->GetState() == Before && Commits == 0);

	// The config switch.
	Fixture.Config->Viewport.bAllowHideOutfit = false;
	TestFalse(TEXT("Not allowed: can't hide"), Tool->CanHideWardrobe());
	TestFalse(TEXT("Not allowed: refused"), Tool->SetWardrobeHidden(true, Error));
	TestTrue(TEXT("Not allowed reason"), Error.ToString().Contains(TEXT("bAllowHideOutfit")));
	Fixture.Config->Viewport.bAllowHideOutfit = true;

	// Nothing to hide.
	Service->bHideable = false;
	TestFalse(TEXT("Nothing hideable: the toggle is disabled"), Tool->CanHideWardrobe());
	Service->bHideable = true;

	// A new service (host recreated its actor) takes the request over; Shutdown releases it.
	TestTrue(TEXT("Hide again"), Tool->SetWardrobeHidden(true, Error));
	const TStrongObjectPtr<UCharacterTattooBuilderUITestWardrobe> Other(NewObject<UCharacterTattooBuilderUITestWardrobe>());
	Tool->SetWardrobeVisibility(TScriptInterface<ICharacterEditWardrobeVisibility>(Other.Get()));
	TestFalse(TEXT("The old service is released"), Service->Requesters.Contains(ViewportToolName));
	TestTrue(TEXT("The new service holds the request"), Other->Requesters.Contains(ViewportToolName));
	Tool->SetWardrobeVisibility(TScriptInterface<ICharacterEditWardrobeVisibility>());
	TestFalse(TEXT("Detaching releases"), Other->Requesters.Contains(ViewportToolName));
	TestFalse(TEXT("Detached: refused"), Tool->SetWardrobeHidden(true, Error));
	Tool->SetWardrobeVisibility(TScriptInterface<ICharacterEditWardrobeVisibility>(Other.Get()));
	TestTrue(TEXT("Hide on the reattached service"), Tool->SetWardrobeHidden(true, Error) && Other->Requesters.Contains(ViewportToolName));
	Tool->Shutdown();
	TestFalse(TEXT("Shutdown releases the tool's request"), Other->Requesters.Contains(ViewportToolName));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
