// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debug/CameraDirectorTreeDebugBlock.h"

#include "Core/CameraDirectorEvaluator.h"
#include "Core/CameraEvaluationContext.h"
#include "Core/CameraEvaluationContextStack.h"
#include "Debug/CameraDebugBlockBuilder.h"
#include "Debug/CameraDebugColors.h"
#include "Debug/CameraDebugRenderer.h"
#include "Debug/CameraDirectorDebugBlock.h"
#include "Debug/CameraPoseDebugBlock.h"

#if UE_GAMEPLAY_CAMERAS_DEBUG

namespace UE::Cameras
{

UE_DEFINE_CAMERA_DEBUG_BLOCK(FCameraDirectorTreeDebugBlock)

void FCameraDirectorTreeDebugBlock::Initialize(const FCameraEvaluationContextStack& ContextStack, FCameraDebugBlockBuilder& Builder)
{
	const int32 NumContexts = ContextStack.NumContexts();
	for (int32 Index = 0; Index < NumContexts; ++Index)
	{
		const FCameraEvaluationContextStack::FContextEntry& Entry(ContextStack.Entries[Index]);
		TSharedPtr<FCameraEvaluationContext> Context = Entry.WeakContext.Pin();

		FCameraDirectorDebugBlock& Child = Builder.StartChildDebugBlock<FCameraDirectorDebugBlock>();
		{
			Child.Initialize(Context, Builder);
		}
		Builder.EndChildDebugBlock();
	}
}

void FCameraDirectorTreeDebugBlock::Initialize(TArrayView<const TSharedPtr<FCameraEvaluationContext>> Contexts, FCameraDebugBlockBuilder& Builder)
{
	for (TSharedPtr<FCameraEvaluationContext> Context : Contexts)
	{
		FCameraDirectorDebugBlock& Child = Builder.StartChildDebugBlock<FCameraDirectorDebugBlock>();
		{
			Child.Initialize(Context, Builder);
		}
		Builder.EndChildDebugBlock();
	}
}

void FCameraDirectorTreeDebugBlock::OnDebugDraw(const FCameraDebugBlockDrawParams& Params, FCameraDebugRenderer& Renderer)
{
	const FCameraDebugColors& Colors = FCameraDebugColors::Get();

	// Separate the active director from the inactive ones.
	// The inactive ones are at the beginning (bottom) of the stack.
	Renderer.SetTextColor(Colors.Notice);
	Renderer.AddText("Inactive Directors\n");
	Renderer.SetTextColor(Colors.Default);
	Renderer.AddIndent();

	TArrayView<FCameraDebugBlock*> ChildrenView(GetChildren());

	const int32 NumInactiveDirectors = ChildrenView.Num() - 1;

	for (int32 Index = 0; Index < ChildrenView.Num(); ++Index)
	{
		FLinearColor CameraPoseLineColor(FColorList::SlateBlue);

		// If we reached the top of the stack, display the active director separately,
		// and draw the initial camera pose in SlateBlue color. Otherwise, draw the
		// the initial camera pose somewhere between dark and light grey.
		if (Index == ChildrenView.Num() - 1)
		{
			Renderer.RemoveIndent();

			Renderer.SetTextColor(Colors.Notice);
			Renderer.AddText("Active Director\n");
			Renderer.SetTextColor(Colors.Default);

			Renderer.AddIndent();
		}
		else
		{
			CameraPoseLineColor = LerpLinearColorUsingHSV(
					FColorList::DimGrey, FColorList::LightGrey, Index, NumInactiveDirectors);
		}

		FString PoseLabel(LexToString(Index));
		FScopedGlobalCameraPoseRenderingParams ScopedPoseParams(PoseLabel, CameraPoseLineColor);

		Renderer.AddText(TEXT("{cam_passive}[%d]{cam_default} "), Index + 1);

		if (FCameraDirectorDebugBlock* EntryDebugBlock = ChildrenView[Index]->CastThisChecked<FCameraDirectorDebugBlock>())
		{
			EntryDebugBlock->DebugDraw(Params, Renderer);
		}

		Renderer.NewLine();
	}

	Renderer.RemoveIndent();
	Renderer.SetTextColor(Colors.Default);

	Renderer.SkipAllBlocks();
}

#ifdef WITH_SLATEIM
void FCameraDirectorTreeDebugBlock::OnDebugSlateIMDraw(const FCameraDebugDrawSlateIMParams& Params, const FCameraSlateIMAdapter& Adapter)
{
	const FCameraDebugColors& Colors = FCameraDebugColors::Get();

	Adapter.RawTableRow(TEXT("Camera Director Tree"), TEXT(""), TEXT(""), Colors.Passive);
	if (Adapter.BeginTableRowChildren())
	{
		TArrayView<FCameraDebugBlock*> ChildrenView(GetChildren());
		const int32 NumInactiveDirectors = ChildrenView.Num() - 1;

		for (int32 Index = 0; Index < ChildrenView.Num(); ++Index)
		{
			const FString CameraIndexString = FString::Printf(TEXT("%d"), Index + 1);
			
			const bool bIsActiveDirector = (Index == NumInactiveDirectors);
			if (bIsActiveDirector)
			{
				Adapter.RawTableRow(TEXT("Active Director"), TEXT(""), CameraIndexString, Colors.Notice);
			}			
			else
			{
				Adapter.RawTableRow(TEXT("Inactive Director"), TEXT(""), CameraIndexString, Colors.Default);
			}

			FCameraDebugBlock* Child = ChildrenView[Index];
			if (Adapter.BeginTableRowChildren())
			{
				Child->DebugSlateIMDraw(Params, Adapter);
			}
			Adapter.EndTableRowChildren();
		}
	}
	Adapter.EndTableRowChildren();
}
#endif // #ifdef WITH_SLATEIM

}  // namespace UE::Cameras

#endif  // UE_GAMEPLAY_CAMERAS_DEBUG

