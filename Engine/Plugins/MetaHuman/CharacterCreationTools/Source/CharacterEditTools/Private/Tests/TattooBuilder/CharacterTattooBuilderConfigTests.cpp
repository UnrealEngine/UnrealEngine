// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CharacterTattooBuilderTestUtils.h"
#include "Engine/Texture2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

/**
 * UCharacterTattooBuilderConfig::IsDataValid, one case per error rule. Each case starts from a valid config (MakeTestConfig
 * with a preset and a Face/Body seam), breaks one rule and expects Invalid with that rule's message. The
 * preset virtual-texture rule is checked on a loaded texture and through the asset registry, where IsDataValid must not load the texture.
 * Keys are named (FKey("...")), not taken from the engine key constants, as everywhere in tattoo code outside the commands and the config defaults.
 */
namespace UE::CharacterEditTools::Tattoo::Tests::ConfigTests
{
	struct FValidation
	{
		EDataValidationResult Result = EDataValidationResult::NotValidated;
		TArray<FString> Errors;
		TArray<FString> Warnings;
	};

	FValidation Validate(TNotNull<const UCharacterTattooBuilderConfig*> InConfig)
	{
		FDataValidationContext Context;
		FValidation Out;
		Out.Result = InConfig->IsDataValid(Context);
		for (const FDataValidationContext::FIssue& Issue : Context.GetIssues())
		{
			(Issue.Severity == EMessageSeverity::Error ? Out.Errors : Out.Warnings).Add(Issue.Message.ToString());
		}
		return Out;
	}

	UCharacterTattooBuilderConfig* MakeValidConfig(UTexture2D* InPresetTexture)
	{
		return MakeTestConfig(InPresetTexture);
	}

	struct FRuleCase
	{
		const TCHAR* Rule;
		/** Part of the rule's error message. */
		const TCHAR* Message;
		TFunction<void(TNotNull<UCharacterTattooBuilderConfig*>)> Break;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooBuilderConfigValidateTest, "CharacterCreationTools.TattooBuilder.Config.Validate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooBuilderConfigValidateTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Tattoo::Tests;
	using namespace UE::CharacterEditTools::Tattoo::Tests::ConfigTests;

	TStrongObjectPtr<UTexture2D> Art(MakeSolidTexture(FColor::Red, 8));
	// The rule reads only the flag: a bare texture object (no source, so nothing is compiling while the flag changes).
	TStrongObjectPtr<UTexture2D> VirtualArt(NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient));
	VirtualArt->VirtualTextureStreaming = true;

	// The baseline is valid: warnings only (a Transfer surface without surface data, no hover ghost material).
	TStrongObjectPtr<UCharacterTattooBuilderConfig> Baseline(MakeValidConfig(Art.Get()));
	const FValidation Valid = Validate(Baseline.Get());
	if (!TestEqual(FString::Printf(TEXT("The baseline config is valid (errors: %s)"), *FString::Join(Valid.Errors, TEXT(" | "))), Valid.Result, EDataValidationResult::Valid))
	{
		return false;
	}
	AddInfo(FString::Printf(TEXT("Baseline warnings: %s"), *FString::Join(Valid.Warnings, TEXT(" | "))));

	const TArray<FRuleCase> Cases =
	{
		// Surfaces.
		{ TEXT("NoSurfaces"), TEXT("has no surfaces"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig)
			{
				InConfig->Surfaces.Reset();
			} },
		{ TEXT("BadSurfaceName"), TEXT("needs a unique name"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Surfaces[1].Name = InConfig->Surfaces[0].Name; } },
		{ TEXT("NoMeshName"), TEXT("has no mesh name"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Surfaces[0].MeshName = NAME_None; } },
		{ TEXT("CanvasLabel"), TEXT("must lie inside [0,1]x[0,1]"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig)
			{
				FCharacterTattooBuilderCanvasLabel& Label = InConfig->Surfaces[0].CanvasLabels.AddDefaulted_GetRef();
				Label.UV = FVector2f(1.5f, 0.5f);
			} },
		{ TEXT("SeamTolerance"), TEXT("SeamEndpointToleranceCm must be 0 or greater"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Limits.SeamEndpointToleranceCm = -1.f; } },
		// Tags and presets.
		{ TEXT("BadTag"), TEXT("Tag 'Tattoo' needs a unique, non-empty name"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig)
			{
				const FCharacterTattooBuilderTag Copy = InConfig->Tags[0];
				InConfig->Tags.Add(Copy);
			} },
		{ TEXT("BadPresetId"), TEXT("needs a unique, non-empty name"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Presets[0].Name = NAME_None; } },
		{ TEXT("UnknownTag"), TEXT("which Tags does not list"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Presets[0].Tags.Add(TEXT("NoSuchTag")); } },
		{ TEXT("NoPresetTexture"), TEXT("has no texture"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Presets[0].Texture.Reset(); } },
		{ TEXT("PresetVirtualTexture (loaded)"), TEXT("is a virtual texture"), [&VirtualArt](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Presets[0].Texture = VirtualArt.Get(); } },
		{ TEXT("PresetWidth"), TEXT("default UV width"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Presets[0].DefaultUVWidth = InConfig->Limits.MaxUVSize * 2.f; } },
		// Limits and quality.
		{ TEXT("MaxLayers"), TEXT("Limits.MaxLayers must be greater than 0"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Limits.MaxLayers = 0; } },
		{ TEXT("UVSizeRange"), TEXT("Limits.MinUVSize must be greater than 0"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Limits.MinUVSize = 0.f; } },
		{ TEXT("HandleRange"), TEXT("Limits.HandleUVSizeRange"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Limits.HandleUVSizeRange = FVector2f(1.f, 0.5f); } },
		{ TEXT("StampProjection"), TEXT("Quality.StampProjection 'Fast' is unknown"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Quality.StampProjection = TEXT("Fast"); } },
		{ TEXT("MaxStampTriangles"), TEXT("Limits.MaxStampTriangles must be at least 100"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Limits.MaxStampTriangles = 99; } },
		{ TEXT("ProjectionCache"), TEXT("Quality.ProjectionCacheEntries"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Quality.ProjectionCacheTriangles = -1; } },
		{ TEXT("SnapshotWaitSeconds"), TEXT("Quality.SnapshotWaitSeconds"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Quality.SnapshotWaitSeconds = 31.f; } },
		// Viewport.
		{ TEXT("HandleStampRange"), TEXT("Limits.HandleStampSizeRangeCm"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Limits.HandleStampSizeRangeCm.X = 0.f; } },
		{ TEXT("MaxFootprintTriangles"), TEXT("Limits.MaxFootprintTriangles"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Limits.MaxFootprintTriangles = 0; } },
		{ TEXT("HoverGhostMode"), TEXT("Quality.HoverGhostMode 'Decal' is unknown"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Quality.HoverGhostMode = TEXT("Decal"); } },
		{ TEXT("KeyboardSteps"), TEXT("Viewport.KeyboardResizeFactor"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Viewport.KeyboardResizeFactor = 1.f; } },
		{ TEXT("GhostOpacity"), TEXT("Viewport.HoverGhostOpacity"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Viewport.HoverGhostOpacity = 1.5f; } },
		{ TEXT("SurfaceOffsets"), TEXT("Viewport.GhostSurfaceOffsetCm"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Viewport.GizmoSurfaceOffsetCm = -1.f; } },
		{ TEXT("GizmoSizes"), TEXT("Viewport gizmo pick radius"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Viewport.GizmoLineThickness = 0.f; } },
		{ TEXT("GestureThresholds"), TEXT("Viewport.ClickMoveTolerancePixels"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Viewport.DragStartPixels = -1.f; } },
		// Input.
		{ TEXT("SelectButton"), TEXT("Input.SelectButton"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Input.SelectButton = FKey(TEXT("A")); } },
		{ TEXT("PanButton"), TEXT("Input.PanButton"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Input.PanButton = InConfig->Input.SelectButton; } },
		{ TEXT("PanHoldKey"), TEXT("Input.PanHoldKey"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Input.PanHoldKey = FKey(TEXT("LeftShift")); } },
		{ TEXT("RotateSnap"), TEXT("Input.RotateSnapDegrees"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Input.RotateSnapDegrees = 0.f; } },
		{ TEXT("ZoomRange"), TEXT("Input.CanvasZoomRange"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Input.CanvasZoomRange = FVector2f(2.f, 16.f); } },
		{ TEXT("ZoomStep"), TEXT("Input.CanvasZoomStep"), [](TNotNull<UCharacterTattooBuilderConfig*> InConfig) { InConfig->Input.CanvasZoomStep = 1.f; } },
	};

	for (const FRuleCase& Case : Cases)
	{
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(DuplicateObject<UCharacterTattooBuilderConfig>(Baseline.Get(), GetTransientPackage()));
		Case.Break(Config.Get());
		const FValidation Broken = Validate(Config.Get());
		const FString Joined = FString::Join(Broken.Errors, TEXT(" | "));
		TestEqual(FString::Printf(TEXT("%s: IsDataValid is Invalid"), Case.Rule), Broken.Result, EDataValidationResult::Invalid);
		TestTrue(FString::Printf(TEXT("%s: the error names the rule ('%s' in '%s')"), Case.Rule, Case.Message, *Joined), Joined.Contains(Case.Message));
	}

	// Preset virtual-texture rule through the asset registry: an on-disk texture that isn't loaded is answered from its
	// VirtualTextureStreaming tag and stays unloaded (no LoadSynchronous of every preset on save/validate).
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	TArray<FAssetData> Textures;
	Registry.GetAssetsByClass(UTexture2D::StaticClass()->GetClassPathName(), Textures);
	const FAssetData* Unloaded[2] = { nullptr, nullptr };
	for (const FAssetData& Asset : Textures)
	{
		FString Value;
		if (Asset.IsAssetLoaded() || !Asset.GetTagValue(GET_MEMBER_NAME_CHECKED(UTexture, VirtualTextureStreaming), Value))
		{
			continue;
		}
		const int32 Slot = Value.ToBool() ? 1 : 0;
		if (!Unloaded[Slot])
		{
			Unloaded[Slot] = &Asset;
		}
		if (Unloaded[0] && Unloaded[1])
		{
			break;
		}
	}
	for (int32 Slot = 0; Slot < 2; ++Slot)
	{
		if (!Unloaded[Slot])
		{
			AddInfo(FString::Printf(TEXT("No unloaded %s texture with registry metadata is available; skipping that registry-backed case."),
				Slot == 1 ? TEXT("virtual") : TEXT("non-virtual")));
			continue;
		}
		const FSoftObjectPath Path = Unloaded[Slot]->GetSoftObjectPath();
		TStrongObjectPtr<UCharacterTattooBuilderConfig> Config(DuplicateObject<UCharacterTattooBuilderConfig>(Baseline.Get(), GetTransientPackage()));
		Config->Presets[0].Texture = TSoftObjectPtr<UTexture2D>(Path);
		const FValidation Result = Validate(Config.Get());
		const bool bVirtual = Slot == 1;
		const FString Joined = FString::Join(Result.Errors, TEXT(" | "));
		TestEqual(FString::Printf(TEXT("Registry, %s texture %s: IsDataValid (errors '%s')"), bVirtual ? TEXT("virtual") : TEXT("non-virtual"), *Path.ToString(), *Joined),
			Result.Result, bVirtual ? EDataValidationResult::Invalid : EDataValidationResult::Valid);
		TestEqual(FString::Printf(TEXT("Registry, %s texture: the virtual-texture error"), bVirtual ? TEXT("virtual") : TEXT("non-virtual")), Joined.Contains(TEXT("is a virtual texture")), bVirtual);
		TestNull(FString::Printf(TEXT("Registry, %s texture %s: IsDataValid did not load it"), bVirtual ? TEXT("virtual") : TEXT("non-virtual"), *Path.ToString()),
			FindObject<UTexture2D>(nullptr, *Path.ToString()));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
