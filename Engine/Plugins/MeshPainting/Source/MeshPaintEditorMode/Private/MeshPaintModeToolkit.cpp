// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintModeToolkit.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "MeshPaintMode.h"
#include "MeshPaintModeCommands.h"
#include "MeshPaintTargetBackend.h"
#include "IDetailsView.h"
#include "InteractiveTool.h"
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
	PaletteNames.Add(UMeshPaintMode::MeshPaintMode_TextureAsset);
	PaletteNames.Add(UMeshPaintMode::MeshPaintMode_WorldChannel);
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
	if (Palette == UMeshPaintMode::MeshPaintMode_TextureAsset)
	{
		return LOCTEXT("MeshPaintMode_TextureAsset", "Textures");
	}
	if (Palette == UMeshPaintMode::MeshPaintMode_WorldChannel)
	{
		return LOCTEXT("MeshPaintMode_WorldChannel", "World\nChannels");
	}
	return FText();
}

void FMeshPaintModeToolkit::BuildToolPalette(FName Palette, FToolBarBuilder& ToolbarBuilder)
{
	TWeakObjectPtr<UEdMode> const Mode = GetScriptableEditorMode();
	const bool bTextureColor = Palette == UMeshPaintMode::MeshPaintMode_TextureColor;
	const bool bTextureAsset = Palette == UMeshPaintMode::MeshPaintMode_TextureAsset;
	if ((!bTextureColor && !bTextureAsset) || !Mode.IsValid())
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
	TSharedPtr<FUICommandInfo> const PaintCommand = bTextureAsset ? Commands.PaintTextureAsset : Commands.PaintTextureColor;
	const EMeshPaintStrokeTarget Target = bTextureAsset ? EMeshPaintStrokeTarget::TextureAsset : EMeshPaintStrokeTarget::MeshPaintTexture;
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

void FMeshPaintModeToolkit::OnToolStarted(UInteractiveToolManager* Manager, UInteractiveTool* Tool)
{
	FModeToolkit::OnToolStarted(Manager, Tool);
	if (Tool != nullptr)
	{
		Tool->OnPropertySetsModified.AddSP(this, &FMeshPaintModeToolkit::OnToolPropertySetsModified);
	}
}

void FMeshPaintModeToolkit::OnToolEnded(UInteractiveToolManager* Manager, UInteractiveTool* Tool)
{
	if (Tool != nullptr)
	{
		Tool->OnPropertySetsModified.RemoveAll(this);
	}
	FModeToolkit::OnToolEnded(Manager, Tool);
}

void FMeshPaintModeToolkit::OnToolPropertySetsModified()
{
	if (DetailsView.IsValid())
	{
		DetailsView->ForceRefresh();
	}
}

#undef LOCTEXT_NAMESPACE
