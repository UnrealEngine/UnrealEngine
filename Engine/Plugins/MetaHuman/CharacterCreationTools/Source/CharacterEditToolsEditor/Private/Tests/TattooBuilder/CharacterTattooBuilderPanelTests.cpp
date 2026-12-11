// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Texture2D.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ScopeExit.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "TattooBuilder/CharacterTattooBuilderUIFactory.h"
#include "TattooBuilder/CharacterTattooBuilderViewModel.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderGallery.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderLayerStack.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderPanel.h"
#include "TextureResource.h"
#include "Tools/CharacterEditAssetLock.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Text/STextBlock.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

namespace UE::CharacterEditToolsEditor::Tattoo::Tests::PanelTests
{
	UTexture2D* MakeSolidTexture(const FColor& InColor)
	{
		constexpr int32 Size = 4;
		UTexture2D* Texture = UTexture2D::CreateTransient(Size, Size, PF_B8G8R8A8, NAME_None);
		check(Texture);
		Texture->SRGB = true;
		TArray<FColor> Pixels;
		Pixels.Init(InColor, Size * Size);
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
#if WITH_EDITORONLY_DATA
		// The CPU compositor reads the source.
		Texture->GetPartial<FTextureBuildData>().Source.Init(Size, Size, /*NumSlices*/ 1, /*NumMips*/ 1, TSF_BGRA8, reinterpret_cast<const uint8*>(Pixels.GetData()));
#endif
		Texture->UpdateResource();
		return Texture;
	}

	/** Keeps editor automation commits out of the user's undo/redo buffer. */
	class FScopedPanelTransactionBuffer
	{
	public:
		FScopedPanelTransactionBuffer()
		{
			if (GEditor == nullptr || GEditor->Trans.Get() == nullptr || GEditor->Trans->IsActive() || GIsTransacting)
			{
				return;
			}
			OriginalBuffer.Reset(GEditor->Trans.Get());
			TestBuffer.Reset(NewObject<UTransBuffer>(GetTransientPackage()));
			TestBuffer->SetFlags(RF_Transient);
			TestBuffer->Initialize(16 * 1024 * 1024);
			GEditor->Trans = TestBuffer.Get();
			bInstalled = true;
		}

		~FScopedPanelTransactionBuffer()
		{
			if (bInstalled && GEditor != nullptr)
			{
				GEditor->Trans = OriginalBuffer.Get();
			}
		}

		bool IsInstalled() const
		{
			return bInstalled;
		}

	private:
		TStrongObjectPtr<UTransactor> OriginalBuffer;
		TStrongObjectPtr<UTransBuffer> TestBuffer;
		bool bInstalled = false;
	};

	/** A transient model with one Face (Native) layer, CPU compositor, an asset lock and a panel on it. */
	struct FPanelFixture
	{
		TStrongObjectPtr<UTexture2D> Artwork;
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config;
		TStrongObjectPtr<UCharacterEditTattooBuilderTool> Tool;
		TStrongObjectPtr<UObject> Asset;
		TSharedPtr<FCharacterEditAssetLock> Lock;
		TSharedPtr<SCharacterTattooBuilderPanel> Panel;
		FCharacterTattooBuilderToolInitParams InitParams;
		FGuid LayerId;

		FPanelFixture()
		{
			Artwork.Reset(MakeSolidTexture(FColor::Red));
			Config.Reset(NewObject<UCharacterTattooBuilderConfig>(GetTransientPackage(), NAME_None, RF_Transient));
			FCharacterTattooBuilderSurfaceConfig& Face = Config->Surfaces.AddDefaulted_GetRef();
			Face.Name = TEXT("Face");
			Face.DisplayName = FText::FromString(TEXT("Face"));
			Face.MeshName = TEXT("Face");
			Face.UVMode = ECharacterTattooBuilderUVMode::Native;
			Config->Tags.Add({ TEXT("Tattoo"), FText::FromString(TEXT("Tattoo")) });
			for (FCharacterTattooBuilderSurfaceConfig& ConfigSurface : Config->Surfaces)
			{
				ConfigSurface.OutputTextureResolution = ECharacterTattooBuilderResolution::Res256;
			}
			Config->Quality.CompositorBackend = ECharacterTattooBuilderBackend::CPU;

			Asset.Reset(NewObject<UCharacterTattooBuilderConfig>(GetTransientPackage(), NAME_None, RF_Transient));
			Tool.Reset(NewObject<UCharacterEditTattooBuilderTool>(GetTransientPackage(), NAME_None, RF_Transient));
			Lock = MakeShared<FCharacterEditAssetLock>(Asset.Get());
			Tool->SetAssetLock(Lock);

			FCharacterTattooBuilderLayer& Layer = InitParams.InitialState.Layers.AddDefaulted_GetRef();
			LayerId = FGuid::NewGuid();
			Layer.Id = LayerId;
			Layer.Name = TEXT("Cheek");
			Layer.Kind = ECharacterTattooBuilderLayerKind::UV;
			Layer.Artwork = Artwork.Get();
			Layer.UV.Surface = TEXT("Face");
			Layer.UV.Center = FVector2D(0.5, 0.5);
			Layer.UV.Size = FVector2D(0.2, 0.2);
			InitParams.Config = Config.Get();
			InitParams.ToolName = TEXT("TattooBuilder");
			InitParams.TransactionSessionName = FText::FromString(TEXT("Tattoo panel test"));
			Tool->Initialize(InitParams);
			Tool->RestoreState(InitParams.InitialState);
		}

		~FPanelFixture()
		{
			Panel.Reset();
			Tool->Shutdown();
			Tool->SetAssetLock(nullptr);
		}

		void MakePanel(TSharedPtr<SWidget> InLayerDetails = nullptr)
		{
			UE::CharacterEditToolsEditor::Tattoo::UIFactory::FUIContext Context;
			Context.Model = Tool.Get();
			Context.ViewModel = MakeShared<FCharacterTattooBuilderViewModel>(Tool.Get());
			Context.LayerDetails = InLayerDetails;
			Panel = SNew(SCharacterTattooBuilderPanel).Context(Context);
		}
	};
}

/**
 * With auto update off the panel says "Out of date" when the maps show an older revision than the working
 * state, and Update (RequestUpdate) brings them up. The per-user Auto update option is a UI preference: it is not pushed
 * into the model scripts and tests drive.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUIPanelOutOfDateTest, "CharacterCreationTools.TattooBuilder.UI.PanelOutOfDate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUIPanelOutOfDateTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::PanelTests;

	// The user's stored preference says "off"; an automation session keeps the model's (config) value.
	bool bHadPreference = false;
	bool bPreference = true;
	if (GConfig)
	{
		bHadPreference = GConfig->GetBool(SCharacterTattooBuilderPanel::AutoUpdateSection, SCharacterTattooBuilderPanel::AutoUpdateKey, bPreference, GEditorPerProjectIni);
		GConfig->SetBool(SCharacterTattooBuilderPanel::AutoUpdateSection, SCharacterTattooBuilderPanel::AutoUpdateKey, false, GEditorPerProjectIni);
	}
	ON_SCOPE_EXIT
	{
		if (GConfig)
		{
			if (bHadPreference)
			{
				GConfig->SetBool(SCharacterTattooBuilderPanel::AutoUpdateSection, SCharacterTattooBuilderPanel::AutoUpdateKey, bPreference, GEditorPerProjectIni);
			}
			else
			{
				GConfig->RemoveKey(SCharacterTattooBuilderPanel::AutoUpdateSection, SCharacterTattooBuilderPanel::AutoUpdateKey, GEditorPerProjectIni);
			}
		}
	};

	FScopedPanelTransactionBuffer Transactions;
	if (!Transactions.IsInstalled())
	{
		AddWarning(TEXT("Skipping the transaction test because the editor undo buffer is already active."));
		return true;
	}
	FPanelFixture Fixture;
	if (!TestEqual(TEXT("The fixture has its layer"), Fixture.Tool->GetLayers().Num(), 1))
	{
		return true;
	}
	Fixture.MakePanel();
	TestTrue(TEXT("Building the panel in an automation session does not apply the per-user Auto update option to the model"), Fixture.Tool->IsAutoUpdate());

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer (-nullrhi): the maps never land, so the Out of date / Update checks need one. Skipping them."));
		return true;
	}

	TestTrue(TEXT("WaitForIdle (initial maps)"), Fixture.Tool->WaitForIdle(10.f));
	TestFalse(TEXT("Auto update on: never out of date"), Fixture.Panel->IsOutOfDate());
	TestFalse(TEXT("Auto update on, idle status is available"), Fixture.Panel->GetStatusText().IsEmpty());

	// Auto update off: an edit leaves the maps behind.
	Fixture.Tool->SetAutoUpdate(false);
	TestFalse(TEXT("Auto update off, nothing edited: not out of date"), Fixture.Panel->IsOutOfDate());
	FText Error;
	TestTrue(FString::Printf(TEXT("Opacity edit (%s)"), *Error.ToString()), Fixture.Tool->SetLayerOpacity(Fixture.LayerId, 0.5f, Error));
	TestTrue(TEXT("Auto update off, edited: out of date"), Fixture.Panel->IsOutOfDate());
	TestFalse(TEXT("Out-of-date status is available"), Fixture.Panel->GetStatusText().IsEmpty());

	// Update.
	Fixture.Panel->HandleUpdateClicked();
	TestTrue(TEXT("WaitForIdle (after Update)"), Fixture.Tool->WaitForIdle(10.f));
	TestFalse(TEXT("After Update: not out of date"), Fixture.Panel->IsOutOfDate());
	const TArray<FCharacterTattooBuilderSurfaceOutput> Outputs = Fixture.Tool->GetOutputs();
	TestTrue(TEXT("After Update: the maps show the working revision"),
		!Outputs.IsEmpty() && Outputs[0].Revision == Fixture.Tool->GetRevision());
	TestFalse(TEXT("Updated status is available"), Fixture.Panel->GetStatusText().IsEmpty());
	return true;
}

/**
 * While the tool is active the panel is at least Viewport.PanelMinWidth wide in the left
 * panel (a narrower host scrolls it), the minimum follows the config, and "Selected layer" is a collapsible area.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderUIPanelMinWidthTest, "CharacterCreationTools.TattooBuilder.UI.PanelMinWidth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderUIPanelMinWidthTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Tests::PanelTests;

	FPanelFixture Fixture;
	TestEqual(TEXT("Default Viewport.PanelMinWidth"), FCharacterTattooBuilderViewportSettings().PanelMinWidth, 380.f);
	for (const float MinWidth : { 380.f, 640.f })
	{
		Fixture.Config->Viewport.PanelMinWidth = MinWidth;
		Fixture.MakePanel(SNew(STextBlock).Text(FText::FromString(TEXT("Details"))));
		Fixture.Panel->SlatePrepass(1.f);
		const float Desired = Fixture.Panel->GetDesiredSize().X;
		TestTrue(FString::Printf(TEXT("PanelMinWidth %.0f: the panel asks for at least that width (%.1f)"), MinWidth, Desired), Desired + 0.5f >= MinWidth);
		const TSharedPtr<SExpandableArea> Area = Fixture.Panel->GetSelectedLayerArea();
		if (TestTrue(TEXT("Selected layer is a collapsible area"), Area.IsValid()))
		{
			TestTrue(TEXT("Selected layer starts expanded"), Area->IsExpanded());
			Area->SetExpanded(false);
			TestFalse(TEXT("Selected layer collapses"), Area->IsExpanded());
		}
		// The UV map, the layers and the tattoo library are collapsible sections too.
		const TSharedPtr<SExpandableArea> SectionAreas[] =
		{
			Fixture.Panel->GetUVMapArea(),
			Fixture.Panel->GetLayerStack().IsValid() ? Fixture.Panel->GetLayerStack()->GetExpandableArea() : nullptr,
			Fixture.Panel->GetGallery().IsValid() ? Fixture.Panel->GetGallery()->GetExpandableArea() : nullptr,
		};
		for (const TSharedPtr<SExpandableArea>& Section : SectionAreas)
		{
			if (TestTrue(TEXT("Section is a collapsible area"), Section.IsValid()))
			{
				TestTrue(TEXT("Section starts expanded"), Section->IsExpanded());
				Section->SetExpanded(false);
				Fixture.Panel->SlatePrepass(1.f);
				TestFalse(TEXT("Section collapses"), Section->IsExpanded());
				Section->SetExpanded(true);
				TestTrue(TEXT("Section expands again"), Section->IsExpanded());
			}
		}
	}
	// 0 = the host's width: no minimum is imposed (the panel's own content decides; a much larger minimum must not leak into it).
	Fixture.Config->Viewport.PanelMinWidth = 4000.f;
	Fixture.MakePanel();
	Fixture.Panel->SlatePrepass(1.f);
	const float WithLargeMinimum = Fixture.Panel->GetDesiredSize().X;
	Fixture.Config->Viewport.PanelMinWidth = 0.f;
	Fixture.MakePanel();
	Fixture.Panel->SlatePrepass(1.f);
	AddInfo(FString::Printf(TEXT("Panel desired width: %.1f with PanelMinWidth 0 (its content), %.1f with 4000"), Fixture.Panel->GetDesiredSize().X, WithLargeMinimum));
	TestTrue(TEXT("PanelMinWidth 4000 is honoured"), WithLargeMinimum + 0.5f >= 4000.f);
	TestTrue(TEXT("PanelMinWidth 0 imposes no minimum"), Fixture.Panel->GetDesiredSize().X < 4000.f);
	TestFalse(TEXT("Without a details widget there is no Selected layer area"), Fixture.Panel->GetSelectedLayerArea().IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
