// Copyright Epic Games, Inc. All Rights Reserved.

#include "Snapping/EditorSnappingManager.h"

#include "ContextObjectStore.h"
#include "GridSnapping.h"
#include "InteractiveToolsContext.h"
#include "PolicySnapping.h"
#include "SceneQueries/SceneSnappingManager.h"
#include "ToolContextInterfaces.h"
#include "VectorUtil.h"
#include "ViewportSnappingModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EditorSnappingManager)

namespace UE::Editor::Gizmos
{
	namespace EditorSnappingManagerLocals
	{
		// This assumes the provided AxisList only specifies a single axis
		EAxis::Type GetAxisFromAxisList(EAxisList::Type InAxisList)
		{
			if (InAxisList == EAxisList::X)
            {
                return EAxis::X;
            }

			if (InAxisList == EAxisList::Y)
			{
				return EAxis::Y;
			}

			if (InAxisList == EAxisList::Z)
			{
				return EAxis::Z;
			}

			ensureMsgf(true, TEXT("Invalid AxisList, it must specify either X, Y or Z"));

			return EAxis::None;
		}
	}

	bool RegisterSceneSnappingManager(UInteractiveToolsContext* InToolsContext)
	{
		if (!ensure(InToolsContext))
		{
			return false;
		}

		// Check for existing registration, and return true if found
		const UEditorSceneSnappingManager* FoundRegisteredSnappingManager = InToolsContext->ContextObjectStore->FindContext<UEditorSceneSnappingManager>();
		if (FoundRegisteredSnappingManager)
		{
			return true;
		}

		UEditorSceneSnappingManager* SelectionManager = NewObject<UEditorSceneSnappingManager>(InToolsContext->ToolManager);
		if (!ensure(SelectionManager))
		{
			return false;
		}

		SelectionManager->Initialize(InToolsContext);
		InToolsContext->ContextObjectStore->AddContextObject(SelectionManager);

		return true;
	}

	bool DeregisterSceneSnappingManager(const UInteractiveToolsContext* InToolsContext)
	{
		if (!ensure(InToolsContext))
		{
			return false;
		}

		if (UEditorSceneSnappingManager* FoundRegisteredSnappingManager = InToolsContext->ContextObjectStore->FindContext<UEditorSceneSnappingManager>())
		{
			FoundRegisteredSnappingManager->Shutdown();
			InToolsContext->ContextObjectStore->RemoveContextObject(FoundRegisteredSnappingManager);
		}

		return true;
	}

	UEditorSceneSnappingManager* FindSceneSnappingManager(const UInteractiveToolManager* InToolManager)
	{
		if (!ensure(InToolManager))
		{
			return nullptr;
		}

		if (UEditorSceneSnappingManager* FoundRegisteredSnappingManager = InToolManager->GetContextObjectStore()->FindContext<UEditorSceneSnappingManager>())
		{
			return FoundRegisteredSnappingManager;
		}

		return nullptr;
	}
}

void UEditorSceneSnappingManager::Initialize(const TObjectPtr<UInteractiveToolsContext>& InToolsContext)
{
	UInteractiveToolManager* ToolManager = InToolsContext ? InToolsContext->ToolManager : nullptr;
	QueriesAPI = ToolManager ? ToolManager->GetContextQueriesAPI() : nullptr;

	RegisterSnapQueryTargetHandler(MakeUnique<UE::Editor::Gizmos::FGizmoGridSnapper>(InToolsContext));

	if (const TSharedPtr<ISnappingPolicy>& MergedSnappingPolicy = IViewportSnappingModule::GetSnapManager())
	{
		RegisterSnapQueryTargetHandler(MakeUnique<UE::Editor::Gizmos::FGizmoPolicySnapper>(MergedSnappingPolicy));
	}
}

void UEditorSceneSnappingManager::Shutdown()
{
	QueryTargetHandlers.Reset();

	QueriesAPI = nullptr;
}

bool UEditorSceneSnappingManager::ExecuteSceneHitQuery(const FSceneHitQueryRequest& InRequest, FSceneHitQueryResult& OutResult) const
{
	// @todo: implement when needed/supported
	return false;
}

bool UEditorSceneSnappingManager::ExecuteSceneSnapQuery(const FSceneSnapQueryRequest& InRequest, TArray<FSceneSnapQueryResult>& OutResults) const
{
	switch (InRequest.RequestType)
	{
	case ESceneSnapQueryType::Position:
		return ExecuteSceneSnapQueryPosition(InRequest, OutResults);
	case ESceneSnapQueryType::Rotation:
		return ExecuteSceneSnapQueryRotation(InRequest, OutResults);
	case ESceneSnapQueryType::RotationAngle:
		return ExecuteSceneSnapQueryRotationAngle(InRequest, OutResults);
	case ESceneSnapQueryType::Scale:
		return ExecuteSceneSnapQueryScale(InRequest, OutResults);
	default:
		ensureMsgf(false, TEXT("Only Position, Rotation and Scale Snap Queries are supported"));
	}

	return false;
}

void UEditorSceneSnappingManager::RegisterSnapQueryTargetHandler(TUniquePtr<FSceneSnapQueryTargetHandler>&& InHandler)
{
	QueryTargetHandlers.Emplace(MoveTemp(InHandler));
}

void UEditorSceneSnappingManager::DeregisterSnapQueryTargetHandler(const FName InHandlerName)
{
	const int32 HandlerIdx = QueryTargetHandlers.IndexOfByPredicate(
			[InHandlerName](const TUniquePtr<FSceneSnapQueryTargetHandler>& InHandler)
			{
				return InHandler->TargetName == InHandlerName;
			});
	
	if (HandlerIdx != INDEX_NONE)
	{
		QueryTargetHandlers.RemoveAt(HandlerIdx);
	}
}

bool UEditorSceneSnappingManager::ExecuteSceneSnapQueryPosition(const FSceneSnapQueryRequest& InRequest, TArray<FSceneSnapQueryResult>& OutResults) const
{
	using namespace UE::Editor::Gizmos;

	if (!QueriesAPI)
	{
		return false;
	}

	for (const TUniquePtr<FSceneSnapQueryTargetHandler>& Handler : QueryTargetHandlers)
	{
		if (Handler->IsQueryTypeSupported(ESceneSnapQueryType::Position))
		{
			FVector SnappedPosition;
			if (Handler->SnapPosition(InRequest.Position, SnappedPosition) == ESceneSnapQueryTargetResult::Snapped)
			{
				FSceneSnapQueryResult SnapResult;
				SnapResult.TargetType = Handler->GetTargetType();
				SnapResult.Position = SnappedPosition;

				OutResults.Emplace(SnapResult);

				return true;
			}
		}
	}

	return false;
}

bool UEditorSceneSnappingManager::ExecuteSceneSnapQueryRotation(const FSceneSnapQueryRequest& InRequest, TArray<FSceneSnapQueryResult>& OutResults) const
{
	using namespace UE::Editor::Gizmos;

	if (!QueriesAPI)
	{
		return false;
	}

	for (const TUniquePtr<FSceneSnapQueryTargetHandler>& Handler : QueryTargetHandlers)
	{
		if (Handler->IsQueryTypeSupported(ESceneSnapQueryType::Rotation))
		{
			FQuat SnappedRotation;
			if (Handler->SnapRotation(InRequest.DeltaRotation, SnappedRotation) == ESceneSnapQueryTargetResult::Snapped)
			{
				FSceneSnapQueryResult SnapResult;
				SnapResult.TargetType = Handler->GetTargetType();
				SnapResult.DeltaRotation = SnappedRotation;

				OutResults.Emplace(SnapResult);

				return true;
			}
		}
	}

	return false;
}

bool UEditorSceneSnappingManager::ExecuteSceneSnapQueryRotationAngle(const FSceneSnapQueryRequest& InRequest, TArray<FSceneSnapQueryResult>& OutResults) const
{
	using namespace UE::Editor::Gizmos;

	if (!QueriesAPI)
	{
		return false;
	}
	
	// It's assumed the input AxisList only has a single active axis
	const EAxis::Type Axis = EditorSnappingManagerLocals::GetAxisFromAxisList(InRequest.AxisList);
	if (Axis == EAxis::None)
	{
		return false;
	}

	for (const TUniquePtr<FSceneSnapQueryTargetHandler>& Handler : QueryTargetHandlers)
	{
		if (Handler->IsQueryTypeSupported(ESceneSnapQueryType::RotationAngle))
		{
			double SnappedAngle;
			if (Handler->SnapRotationAxisAngle(InRequest.RotationAngle, SnappedAngle, Axis) == ESceneSnapQueryTargetResult::Snapped)
			{
				FSceneSnapQueryResult SnapResult;
				SnapResult.TargetType = Handler->GetTargetType();
				SnapResult.RotationAngle = SnappedAngle;

				OutResults.Emplace(SnapResult);

				return true;
			}
		}
	}

	return false;
}

bool UEditorSceneSnappingManager::ExecuteSceneSnapQueryScale(const FSceneSnapQueryRequest& InRequest, TArray<FSceneSnapQueryResult>& OutResults) const
{
	using namespace UE::Editor::Gizmos;

	if (!QueriesAPI)
	{
		return false;
	}

	for (const TUniquePtr<FSceneSnapQueryTargetHandler>& Handler : QueryTargetHandlers)
	{
		if (Handler->IsQueryTypeSupported(ESceneSnapQueryType::Scale))
		{
			FVector SnappedScale;
			if (Handler->SnapScale(InRequest.Scale, SnappedScale) == ESceneSnapQueryTargetResult::Snapped)
			{
				FSceneSnapQueryResult SnapResult;
				SnapResult.TargetType = Handler->GetTargetType();
				SnapResult.Scale = SnappedScale;

				OutResults.Emplace(SnapResult);

				return true;
			}
		}
	}

	return false;
}
