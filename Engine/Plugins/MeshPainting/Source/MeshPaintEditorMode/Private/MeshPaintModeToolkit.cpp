// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintModeToolkit.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "MeshPaintMode.h"
#include "MeshPaintModeCommands.h"
#include "MeshPaintTargetBackend.h"
#include "InteractiveToolManager.h"

#define LOCTEXT_NAMESPACE "MeshPaintModeToolkit"

FMeshPaintModeToolkit::~FMeshPaintModeToolkit()
{
	GetScriptableEditorMode()->GetInteractiveToolsContext()->OnToolNotificationMessage.RemoveAll(this);
}

void FMeshPaintModeToolkit::Init(const TSharedPtr<IToolkitHost>& InitToolkitHost, TWeakObjectPtr<UEdMode> InOwningMode)
{
	FModeToolkit::Init(InitToolkitHost, InOwningMode);

	GetScriptableEditorMode()->GetInteractiveToolsContext()->OnToolNotificationMessage.AddSP(this, &FMeshPaintModeToolkit::SetActiveToolMessage);
}

FName FMeshPaintModeToolkit::GetToolkitFName() const
{
	return FName( "MeshPaintMode" );
}

FText FMeshPaintModeToolkit::GetBaseToolkitName() const
{
	return LOCTEXT( "ToolkitName", "Mesh Paint Mode" );
}

void FMeshPaintModeToolkit::GetToolPaletteNames(TArray<FName>& PaletteNames) const
{
	PaletteNames.Add(UMeshPaintMode::MeshPaintMode_VertexColor);
	PaletteNames.Add(UMeshPaintMode::MeshPaintMode_VertexWeights);
	PaletteNames.Add(UMeshPaintMode::MeshPaintMode_TextureColor);
	PaletteNames.Add(UMeshPaintMode::MeshPaintMode_TextureColorV2);
	PaletteNames.Add(UMeshPaintMode::MeshPaintMode_TextureAsset);
	PaletteNames.Add(UMeshPaintMode::MeshPaintMode_TextureAssetV2);
}


FText FMeshPaintModeToolkit::GetToolPaletteDisplayName(FName Palette) const
{
	if (Palette == UMeshPaintMode::MeshPaintMode_VertexColor)
	{
		return LOCTEXT("MeshPaintMode_VertexColor", "Vertex\nColor");
	}
	if (Palette == UMeshPaintMode::MeshPaintMode_VertexWeights)
	{
		return LOCTEXT("MeshPaintMode_VertexWeights", "Vertex\nWeights");
	}
	if (Palette == UMeshPaintMode::MeshPaintMode_TextureColor)
	{
		return LOCTEXT("MeshPaintMode_TextureColor", "Texture\nColor");
	}
	if (Palette == UMeshPaintMode::MeshPaintMode_TextureColorV2)
	{
		return LOCTEXT("MeshPaintMode_TextureColorV2", "Texture\nColor V2");
	}
	if (Palette == UMeshPaintMode::MeshPaintMode_TextureAsset)
	{
		return LOCTEXT("MeshPaintMode_TextureAsset", "Textures");
	}
	if (Palette == UMeshPaintMode::MeshPaintMode_TextureAssetV2)
	{
		return LOCTEXT("MeshPaintMode_TextureAssetV2", "Textures V2");
	}
	return FText();
}

void FMeshPaintModeToolkit::BuildToolPalette(FName Palette, FToolBarBuilder& ToolbarBuilder)
{
	TWeakObjectPtr<UEdMode> const Mode = GetScriptableEditorMode();
	const bool bTextureColorV2 = Palette == UMeshPaintMode::MeshPaintMode_TextureColorV2;
	const bool bTextureAssetV2 = Palette == UMeshPaintMode::MeshPaintMode_TextureAssetV2;
	if ((!bTextureColorV2 && !bTextureAssetV2) || !Mode.IsValid())
	{
		FModeToolkit::BuildToolPalette(Palette, ToolbarBuilder);
		return;
	}

	TMap<FName, TArray<TSharedPtr<FUICommandInfo>>> const ModeCommands = Mode->GetModeCommands();
	TArray<TSharedPtr<FUICommandInfo>> const* PaletteCommands = ModeCommands.Find(Palette);
	if (PaletteCommands == nullptr)
	{
		return;
	}

	// The paint button is disabled without a GPU backend, the tooltip says why.
	FMeshPaintEditorModeCommands const& Commands = FMeshPaintEditorModeCommands::Get();
	TSharedPtr<FUICommandInfo> const PaintCommand = bTextureAssetV2 ? Commands.PaintTextureAssetV2 : Commands.PaintTextureColorV2;
	const EMeshPaintStrokeTarget Target = bTextureAssetV2 ? EMeshPaintStrokeTarget::TextureAsset : EMeshPaintStrokeTarget::MeshPaintTexture;
	for (TSharedPtr<FUICommandInfo> const& Command : *PaletteCommands)
	{
		if (Command != PaintCommand)
		{
			ToolbarBuilder.AddToolBarButton(Command);
			continue;
		}

		TAttribute<FText> const ToolTip = TAttribute<FText>::CreateLambda([PaintCommand, Target]()
		{
			if (!UE::MeshPaintingCore::IsRegisteredBackendAvailable(Target))
			{
				return LOCTEXT("PaintTextureColorV2_NeedsGpu", "Needs a GPU that can run the paint shaders.");
			}
			return PaintCommand->GetDescription();
		});
		ToolbarBuilder.AddToolBarButton(Command, NAME_None, TAttribute<FText>(), ToolTip);
	}
}

FText FMeshPaintModeToolkit::GetActiveToolDisplayName() const 
{ 
	if (UInteractiveTool* ActiveTool = GetScriptableEditorMode()->GetToolManager()->GetActiveTool(EToolSide::Left))
	{
		return ActiveTool->GetClass()->GetDisplayNameText();
	}

	return LOCTEXT("MeshPaintNoActiveTool", "Mesh Paint");
}

FText FMeshPaintModeToolkit::GetActiveToolMessage() const 
{ 
	if (UInteractiveTool* ActiveTool = GetScriptableEditorMode()->GetToolManager()->GetActiveTool(EToolSide::Left))
	{
		return ActiveToolMessageCache;
	}
	return LOCTEXT("MeshPaintDefaultMessage", "Select a mesh.");
}

void FMeshPaintModeToolkit::SetActiveToolMessage(const FText& Message)
{
	ActiveToolMessageCache = Message;	
}

#undef LOCTEXT_NAMESPACE
