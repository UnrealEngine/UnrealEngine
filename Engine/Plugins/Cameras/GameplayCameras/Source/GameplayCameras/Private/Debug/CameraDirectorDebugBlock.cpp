// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debug/CameraDirectorDebugBlock.h"

#include "Core/CameraAsset.h"
#include "Core/CameraDirector.h"
#include "Core/CameraDirectorEvaluator.h"
#include "Core/CameraEvaluationContext.h"
#include "Debug/CameraDebugBlockBuilder.h"
#include "Debug/CameraDebugRenderer.h"
#include "Debug/CameraDirectorTreeDebugBlock.h"
#include "Debug/CameraNodeEvaluationResultDebugBlock.h"
#include "Debug/CameraPoseDebugBlock.h"
#include "Debug/ContextDataTableDebugBlock.h"
#include "Debug/VariableTableDebugBlock.h"
#include "HAL/IConsoleManager.h"

#if UE_GAMEPLAY_CAMERAS_DEBUG

namespace UE::Cameras
{

bool GGameplayCamerasDebugContextInitialResultShowUnchanged = false;
static FAutoConsoleVariableRef CVarGameplayCamerasDebugContextInitialResultShowUnchanged(
	TEXT("GameplayCameras.Debug.ContextInitialResult.ShowUnchanged"),
	GGameplayCamerasDebugContextInitialResultShowUnchanged,
	TEXT(""));

bool GGameplayCamerasDebugContextInitialResultShowVariableIDs = false;
static FAutoConsoleVariableRef CVarGameplayCamerasDebugContextInitialResultShowVariableIDs(
	TEXT("GameplayCameras.Debug.ContextInitialResult.ShowVariableIDs"),
	GGameplayCamerasDebugContextInitialResultShowVariableIDs,
	TEXT(""));

bool GGameplayCamerasDebugContextInitialResultShowDataIDs = false;
static FAutoConsoleVariableRef CVarGameplayCamerasDebugContextInitialResultShowDataIDs(
	TEXT("GameplayCameras.Debug.ContextInitialResult.ShowDataIDs"),
	GGameplayCamerasDebugContextInitialResultShowDataIDs,
	TEXT(""));

bool GGameplayCamerasDebugContextInitialResultShowCoordinateSystem = true;
static FAutoConsoleVariableRef CVarGameplayCamerasDebugContextInitialResultShowCoordinateSystem(
	TEXT("GameplayCameras.Debug.ContextInitialResult.ShowCoordinateSystem"),
	GGameplayCamerasDebugContextInitialResultShowCoordinateSystem,
	TEXT(""));

UE_DEFINE_CAMERA_DEBUG_BLOCK(FCameraDirectorDebugBlock)

void FCameraDirectorDebugBlock::Initialize(TSharedPtr<FCameraEvaluationContext> Context, FCameraDebugBlockBuilder& Builder)
{
	if (Context)
	{
		const FCameraObjectTypeRegistry& TypeRegistry = FCameraObjectTypeRegistry::Get();
		const FName ContextTypeName = TypeRegistry.GetTypeNameSafe(Context->GetTypeID());

		const UObject* ContextOwner = Context->GetOwner();
		const FCameraDirectorEvaluator* DirectorEvaluator = Context->GetDirectorEvaluator();
		const UCameraDirector* CameraDirector = DirectorEvaluator->GetCameraDirector();

		ContextClassName = ContextTypeName;
		OwnerName = *GetPathNameSafe(ContextOwner);
		OwnerClassName = ContextOwner ? ContextOwner->GetClass()->GetFName() : NAME_None;
		CameraAssetName = GetNameSafe(Context->GetCameraAsset());
		CameraDirectorClassName = GetFNameSafe(CameraDirector);
		InitialContextTransform = Context->GetInitialResult().CameraPose.GetTransform();
		bIsValid = true;

		const FCameraNodeEvaluationResult& InitialResult = Context->GetInitialResult();
		FCameraNodeEvaluationResultDebugBlock& ResultBlock = Builder.BuildDebugBlock<FCameraNodeEvaluationResultDebugBlock>();
		ResultBlock.Initialize(InitialResult, Builder);
		AddChild(&ResultBlock);
		{
			ResultBlock.GetCameraPoseDebugBlock()
				->WithShowUnchangedCVar(TEXT("GameplayCameras.Debug.ContextInitialResult.ShowUnchanged"));
			ResultBlock.GetVariableTableDebugBlock()
				->WithShowVariableIDsCVar(TEXT("GameplayCameras.Debug.ContextInitialResult.ShowVariableIDs"));
			ResultBlock.GetContextDataTableDebugBlock()
				->WithShowDataIDsCVar(TEXT("GameplayCameras.Debug.ContextInitialResult.ShowDataIDs"));
		}

		TArrayView<const TSharedPtr<FCameraEvaluationContext>> ChildrenContexts = Context->GetChildrenContexts();
		if (ChildrenContexts.Num() > 0)
		{
			FCameraDirectorTreeDebugBlock& ChildBlock = Builder.StartChildDebugBlock<FCameraDirectorTreeDebugBlock>();
			{
				ChildBlock.Initialize(ChildrenContexts, Builder);
			}
			Builder.EndChildDebugBlock();
		}
	}
	else
	{
		bIsValid = false;
	}
}

void FCameraDirectorDebugBlock::OnDebugDraw(const FCameraDebugBlockDrawParams& Params, FCameraDebugRenderer& Renderer)
{
	// Basic debug info.
	if (bIsValid)
	{
		Renderer.AddText(TEXT("{cam_passive}[%s]{cam_default}"), *CameraDirectorClassName.ToString());
		Renderer.AddIndent();
		{
			Renderer.AddText(TEXT("Context {cam_passive}[%s]{cam_default}\n"), *ContextClassName.ToString());

			Renderer.AddText(TEXT("Owned by {cam_passive}[%s]{cam_default}\n"), *OwnerClassName.ToString());
			Renderer.AddIndent();
			{
				Renderer.AddText(*OwnerName);
			}
			Renderer.RemoveIndent();

			Renderer.AddText(TEXT("{cam_passive}From camera asset {cam_notice}%s{cam_default}\n"), *CameraAssetName);
		}
		Renderer.RemoveIndent();

		if (Renderer.IsExternalRendering() && GGameplayCamerasDebugContextInitialResultShowCoordinateSystem)
		{
			Renderer.DrawCoordinateSystem(InitialContextTransform);
		}
	}
	else
	{
		Renderer.AddText(TEXT("{cam_error}Invalid context!{cam_default}\n"));
	}
}

#ifdef WITH_SLATEIM
void FCameraDirectorDebugBlock::OnDebugSlateIMDraw(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter)
{
	const FCameraDebugColors& Colors = FCameraDebugColors::Get();

	Adapter.RawTableRow(TEXT("Camera Director"), TEXT(""), TEXT(""), Colors.Passive);
	if (Adapter.BeginTableRowChildren())
	{
		if (bIsValid)
		{
			Adapter.RawTableRow(TEXT("Context"), TEXT("class"), ContextClassName.ToString(), Colors.Passive);
			Adapter.RawTableRow(TEXT("Owner"), TEXT("class"), OwnerClassName.ToString(), Colors.Passive);
			Adapter.RawTableRow(TEXT("OwnerName"), TEXT("string"), OwnerName, Colors.Passive);
			Adapter.RawTableRow(TEXT("Camera Asset"), TEXT("cameraasset"), CameraAssetName, Colors.Passive);
		}
		else
		{
			Adapter.RawTableRow(TEXT("Context Invalid"), TEXT(""), TEXT(""), Colors.Error);
		}

		DebugSlateIMDrawChildren(Params, Adapter);
	}
	Adapter.EndTableRowChildren();
	
}
#endif // #ifdef WITH_SLATEIM

void FCameraDirectorDebugBlock::OnSerialize(FArchive& Ar)
{
	Ar << ContextClassName;
	Ar << OwnerClassName;
	Ar << OwnerName;
	Ar << CameraAssetName;
	Ar << CameraDirectorClassName;
	Ar << InitialContextTransform;
	Ar << bIsValid;
}
	
}  // namespace UE::Cameras

#endif  // UE_GAMEPLAY_CAMERAS_DEBUG

