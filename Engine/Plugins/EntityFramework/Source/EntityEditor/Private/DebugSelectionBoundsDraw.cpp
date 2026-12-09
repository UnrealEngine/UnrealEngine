// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Bounded.h"
#include "Containers/Ticker.h"
#include "DrawDebugHelpers.h"
#include "Editor.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Entity.h"
#include "EntityTypedElementSupport.h"
#include "HAL/IConsoleManager.h"
#include "Selection.h"
#include "TransformEntityComponent.h"

namespace UE::DebugSelectionBoundsDraw
{
	/** Draws a box given in an entity's own space where the entity is, as an oriented box under the entity's global transform. */
	static void DrawEntitySpaceBox(const UWorld* World, const FBox& Box, const FTransform& EntityGlobalTransform, const FColor& Color, const float Thickness)
	{
		// FTransform scales in the entity's frame before rotating, so the scaled box stays a box aligned with the entity's axes
		const FVector Center = EntityGlobalTransform.TransformPosition(Box.GetCenter());
		const FVector Extent = Box.GetExtent() * EntityGlobalTransform.GetScale3D().GetAbs();
		DrawDebugBox(World, Center, Extent, EntityGlobalTransform.GetRotation(), Color, false, -1.0f, SDPG_Foreground, Thickness);
	}

	static void DrawSelfLocalBoundsRecursive(const UWorld* World, const verse::entity* Entity)
	{
		const FBox SelfLocalBounds = UE::SceneGraphAPI::GetSelfLocalBounds(Entity);
		if (SelfLocalBounds.IsValid)
		{
			DrawEntitySpaceBox(World, SelfLocalBounds, UE::SceneGraphAPI::GetGlobalFTransform(Entity), FColor::Blue, 1.0f);
		}

		FForEachEntityHelper::ForEachEntity(Entity, [World](const verse::entity* OwnedEntity)
		{
			DrawSelfLocalBoundsRecursive(World, OwnedEntity);
			return true;
		});
	}

	static bool Tick(float DeltaTime)
	{
		USelection* Selection = GEditor ? GEditor->GetSelectedActors() : nullptr;
		const UTypedElementSelectionSet* SelectionSet = Selection ? Selection->GetElementSelectionSet() : nullptr;
		if (!SelectionSet)
		{
			return true;
		}

		SelectionSet->ForEachSelectedElementHandle([](const FTypedElementHandle& Handle)
		{
			const verse::entity* Entity = UE::EntityTypedElementSupport::IsEntityHandle(Handle) ? UE::EntityTypedElementSupport::GetEntity(Handle) : nullptr;
			const UWorld* World = Entity ? Entity->GetWorld() : nullptr;
			if (World)
			{
				DrawSelfLocalBoundsRecursive(World, Entity);

				const FBox LocalBounds = UE::SceneGraphAPI::GetLocalBounds(Entity);
				if (LocalBounds.IsValid)
				{
					DrawEntitySpaceBox(World, LocalBounds, UE::SceneGraphAPI::GetGlobalFTransform(Entity), FColor::Yellow, 1.5f);
				}
			}
			return true;
		});

		return true;
	}

	/** Registered while SceneGraph.Debug.DrawSelectionBounds is set, so nothing runs otherwise and no module code needs to change. */
	struct FTickerRegistration
	{
		void Update(const bool bInEnabled)
		{
			if (bInEnabled && !Handle.IsValid())
			{
				Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick));
			}
			else if (!bInEnabled && Handle.IsValid())
			{
				FTSTicker::RemoveTicker(Handle);
				Handle.Reset();
			}
		}

		~FTickerRegistration()
		{
			Update(false);
		}

		FTSTicker::FDelegateHandle Handle;
	};

	static FTickerRegistration TickerRegistration;

	static bool bEnabled = false;
	static FAutoConsoleVariableRef CVarEnabled(
		TEXT("SceneGraph.Debug.DrawSelectionBounds"),
		bEnabled,
		TEXT("Draw the self local bounds of the selected entities' subtrees (blue) and the selected entities' local bounds (yellow)."),
		FConsoleVariableDelegate::CreateLambda([](IConsoleVariable* Variable)
		{
			TickerRegistration.Update(Variable->GetBool());
		}));
}
