// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataflowEditorTools/DataflowPropertyGizmoManager.h"

#include "BaseGizmos/CombinedTransformGizmo.h"
#include "BaseGizmos/TransformGizmoUtil.h"
#include "BaseGizmos/TransformProxy.h"
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowNode.h"
#include "InteractiveGizmoManager.h"
#include "InteractiveToolManager.h"
//#include "EditConditionEvaluator.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowPropertyGizmoManager)

//------------------------------------------------------------------------------
// Setup / Teardown
//------------------------------------------------------------------------------

void UDataflowPropertyGizmoManager::Setup(UInteractiveToolManager* InToolManager, UDataflowEdNode* InEdNode)
{
	if (!ensure(InToolManager) || !ensure(InEdNode))
	{
		return;
	}

	TrackedEdNode = InEdNode;

	TSharedPtr<FDataflowNode> DataflowNode = InEdNode->GetDataflowNode();
	if (!DataflowNode.IsValid())
	{
		return;
	}

	const UScriptStruct* ScriptStruct = DataflowNode->TypedScriptStruct();
	if (!ScriptStruct)
	{
		return;
	}

	void* const NodeMemory = DataflowNode.Get();

	for (TFieldIterator<FProperty> PropIt(ScriptStruct, EFieldIteratorFlags::IncludeSuper); PropIt; ++PropIt)
	{
		FProperty* Property = *PropIt;
		if (!Property->HasMetaData(TEXT("GizmoType")))
		{
			continue;
		}

		if (!IsPropertyEditable(Property, ScriptStruct, NodeMemory))
		{
			continue;
		}

		const FString GizmoTypeStr = Property->GetMetaData(TEXT("GizmoType"));
		const ETransformGizmoSubElements SubElements = GizmoTypeStringToSubElements(GizmoTypeStr);
		if (SubElements == ETransformGizmoSubElements::None)
		{
			continue;
		}

		const FTransform InitialTransform = ReadPropertyAsTransform(Property, NodeMemory);
		const int32 EntryIndex = TransformProxies.Num();

		UTransformProxy* Proxy = NewObject<UTransformProxy>(this);
		Proxy->SetTransform(InitialTransform);
		Proxy->OnEndTransformEdit.AddUObject(this, &UDataflowPropertyGizmoManager::OnEndTransformEdit);
		TransformProxies.Add(Proxy);

		UCombinedTransformGizmo* Gizmo = UE::TransformGizmoUtil::CreateCustomTransformGizmo(InToolManager, SubElements, this);
		Gizmo->SetActiveTarget(Proxy, InToolManager->GetPairedGizmoManager());
		Gizmo->ReinitializeGizmoTransform(InitialTransform, /*bKeepGizmoUnscaled=*/true);
		Gizmo->SetVisibility(true);
		Gizmo->ActiveGizmoMode = EToolContextTransformGizmoMode::Combined;
		Gizmo->bUseContextCoordinateSystem = false;
		Gizmo->bUseContextGizmoMode = false;
		Gizmo->CurrentCoordinateSystem = EToolContextCoordinateSystem::Local;
		TransformGizmos.Add(Gizmo);

		PropertyEntries.Add({ Property, EntryIndex });
	}
}

void UDataflowPropertyGizmoManager::Teardown(UInteractiveToolManager* InToolManager)
{
	for (UTransformProxy* Proxy : TransformProxies)
	{
		if (Proxy)
		{
			Proxy->OnEndTransformEdit.RemoveAll(this);
		}
	}

	if (ensure(InToolManager))
	{
		InToolManager->GetPairedGizmoManager()->DestroyAllGizmosByOwner(this);
	}

	TransformGizmos.Reset();
	TransformProxies.Reset();
	PropertyEntries.Reset();
	TrackedEdNode.Reset();
}

//------------------------------------------------------------------------------
// Sync from external property changes
//------------------------------------------------------------------------------

void UDataflowPropertyGizmoManager::SyncGizmosFromNodeProperties()
{
	const UDataflowEdNode* EdNode = TrackedEdNode.Get();
	if (!EdNode)
	{
		return;
	}

	TSharedPtr<const FDataflowNode> DataflowNode = EdNode->GetDataflowNode();
	if (!DataflowNode.IsValid())
	{
		return;
	}

	const void* NodeMemory = DataflowNode.Get();

	for (const FPropertyGizmoEntry& Entry : PropertyEntries)
	{
		if (TransformGizmos.IsValidIndex(Entry.ArrayIndex) && TransformGizmos[Entry.ArrayIndex]
			&& TransformProxies.IsValidIndex(Entry.ArrayIndex) && TransformProxies[Entry.ArrayIndex])
		{
			const FTransform NewTransform = ReadPropertyAsTransform(Entry.Property, NodeMemory);
			TransformProxies[Entry.ArrayIndex]->SetTransform(NewTransform);
			TransformGizmos[Entry.ArrayIndex]->SetVisibility(true);
			TransformGizmos[Entry.ArrayIndex]->ActiveGizmoMode = EToolContextTransformGizmoMode::Combined;
			TransformGizmos[Entry.ArrayIndex]->ReinitializeGizmoTransform(NewTransform, /*bKeepGizmoUnscaled=*/true);
		}
	}
}

//------------------------------------------------------------------------------
// Gizmo delegates
//------------------------------------------------------------------------------
void UDataflowPropertyGizmoManager::OnEndTransformEdit(UTransformProxy* Proxy)
{
	UDataflowEdNode* EdNode = TrackedEdNode.Get();
	if (!EdNode)
	{
		return;
	}

	TSharedPtr<FDataflowNode> DataflowNode = EdNode->GetDataflowNode();
	if (!DataflowNode.IsValid())
	{
		return;
	}

	for (const FPropertyGizmoEntry& Entry : PropertyEntries)
	{
		if (TransformProxies.IsValidIndex(Entry.ArrayIndex) && TransformProxies[Entry.ArrayIndex] == Proxy)
		{
			EdNode->Modify();
			WriteTransformToProperty(Entry.Property, DataflowNode.Get(), Proxy->GetTransform());
			DataflowNode->Invalidate();
			break;
		}
	}
}

//------------------------------------------------------------------------------
// Property ↔ FTransform conversion helpers
//------------------------------------------------------------------------------

FTransform UDataflowPropertyGizmoManager::ReadPropertyAsTransform(const FProperty* Property, const void* NodeMemory) const
{
	if (const FStructProperty* StructProp = CastField<const FStructProperty>(Property))
	{
		const void* PropAddr = StructProp->ContainerPtrToValuePtr<void>(NodeMemory);

		if (StructProp->Struct == TBaseStructure<FTransform>::Get())
		{
			return *static_cast<const FTransform*>(PropAddr);
		}
		if (StructProp->Struct == TBaseStructure<FVector>::Get())
		{
			return FTransform(*static_cast<const FVector*>(PropAddr));
		}
		if (StructProp->Struct == TVariantStructure<FVector3f>::Get())
		{
			const FVector3f V = *static_cast<const FVector3f*>(PropAddr);
			return FTransform(FVector(V.X, V.Y, V.Z));
		}
		if (StructProp->Struct == TBaseStructure<FQuat>::Get())
		{
			return FTransform(*static_cast<const FQuat*>(PropAddr));
		}
		if (StructProp->Struct == TBaseStructure<FRotator>::Get())
		{
			return FTransform(static_cast<const FRotator*>(PropAddr)->Quaternion());
		}
	}
	else if (const FFloatProperty* FloatProp = CastField<const FFloatProperty>(Property))
	{
		const float Scale = *FloatProp->ContainerPtrToValuePtr<float>(NodeMemory);
		return FTransform(FQuat::Identity, FVector::ZeroVector, FVector(Scale));
	}
	else if (const FDoubleProperty* DoubleProp = CastField<const FDoubleProperty>(Property))
	{
		const double Scale = *DoubleProp->ContainerPtrToValuePtr<double>(NodeMemory);
		return FTransform(FQuat::Identity, FVector::ZeroVector, FVector(Scale));
	}

	return FTransform::Identity;
}

void UDataflowPropertyGizmoManager::WriteTransformToProperty(const FProperty* Property, void* NodeMemory, const FTransform& NewTransform) const
{
	if (const FStructProperty* StructProp = CastField<const FStructProperty>(Property))
	{
		void* PropAddr = StructProp->ContainerPtrToValuePtr<void>(NodeMemory);

		if (StructProp->Struct == TBaseStructure<FTransform>::Get())
		{
			*static_cast<FTransform*>(PropAddr) = NewTransform;
		}
		else if (StructProp->Struct == TBaseStructure<FVector>::Get())
		{
			*static_cast<FVector*>(PropAddr) = NewTransform.GetTranslation();
		}
		else if (StructProp->Struct == TVariantStructure<FVector3f>::Get())
		{
			const FVector T = NewTransform.GetTranslation();
			*static_cast<FVector3f*>(PropAddr) = FVector3f(T.X, T.Y, T.Z);
		}
		else if (StructProp->Struct == TBaseStructure<FQuat>::Get())
		{
			*static_cast<FQuat*>(PropAddr) = NewTransform.GetRotation();
		}
		else if (StructProp->Struct == TBaseStructure<FRotator>::Get())
		{
			*static_cast<FRotator*>(PropAddr) = NewTransform.GetRotation().Rotator();
		}
	}
	else if (const FFloatProperty* FloatProp = CastField<const FFloatProperty>(Property))
	{
		*FloatProp->ContainerPtrToValuePtr<float>(NodeMemory) = (float)NewTransform.GetScale3D().X;
	}
	else if (const FDoubleProperty* DoubleProp = CastField<const FDoubleProperty>(Property))
	{
		*DoubleProp->ContainerPtrToValuePtr<double>(NodeMemory) = NewTransform.GetScale3D().X;
	}
}

//------------------------------------------------------------------------------
// Sub-element mapping
//------------------------------------------------------------------------------

bool UDataflowPropertyGizmoManager::IsPropertyEditable(
	const FProperty* Property,
	const UScriptStruct* ScriptStruct,
	const void* NodeMemory)
{
	// Todo(Dataflow) add support for reading EditCondition
	return true; //  return EditConditionEvaluator::IsPropertyEditable(Property, ScriptStruct, NodeMemory);
}

ETransformGizmoSubElements UDataflowPropertyGizmoManager::GizmoTypeStringToSubElements(const FString& GizmoTypeStr)
{
	if (GizmoTypeStr == TEXT("Translate"))
	{
		return ETransformGizmoSubElements::TranslateAllAxes | ETransformGizmoSubElements::TranslateAllPlanes;
	}
	//if (GizmoTypeStr == TEXT("Rotate"))
	//{
	//	return ETransformGizmoSubElements::RotateAllAxes | ETransformGizmoSubElements::FreeRotate;
	//}
	//if (GizmoTypeStr == TEXT("Scale"))
	//{
	//	return ETransformGizmoSubElements::ScaleAllAxes | ETransformGizmoSubElements::ScaleAllPlanes | ETransformGizmoSubElements::ScaleUniform;
	//}
	if (GizmoTypeStr == TEXT("Transform"))
	{
		return ETransformGizmoSubElements::TranslateAllAxes | ETransformGizmoSubElements::TranslateAllPlanes
			| ETransformGizmoSubElements::RotateAllAxes
			| ETransformGizmoSubElements::ScaleAllAxes | ETransformGizmoSubElements::ScaleAllPlanes | ETransformGizmoSubElements::ScaleUniform;
	}

	return ETransformGizmoSubElements::None;
}
