// Copyright Epic Games, Inc. All Rights Reserved.

#include "ActorToolset.h"

#include "BlueprintEditorLibrary.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Dom/JsonValue.h"
#include "EditorToolsetHelpers.h"
#include "Engine/Blueprint.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "SubobjectData.h"
#include "SubobjectDataBlueprintFunctionLibrary.h"
#include "SubobjectDataHandle.h"
#include "SubobjectDataSubsystem.h"
#include "ToolsetRegistry/AssetHelpers.h"

namespace
{
	ETeleportType TeleportType(bool bTeleport)
	{
		return bTeleport ? ETeleportType::TeleportPhysics : ETeleportType::None;
	}
}

FString UActorToolset::GetLabel(AActor* Actor)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return FString();
	}
	return Actor->GetActorLabel();
}

bool UActorToolset::SetLabel(AActor* Actor, const FString& Label)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return false;
	}
	if (!UE::EditorToolset::RequireEditable(Actor))
	{
		return false;
	}
	Actor->SetActorLabel(Label);
	return Actor->GetActorLabel() == Label;
}

TArray<FString> UActorToolset::GetTags(AActor* Actor)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return {};
	}
	TArray<FString> Result;
	Result.Reserve(Actor->Tags.Num());
	for (const FName& Tag : Actor->Tags)
	{
		Result.Add(Tag.ToString());
	}
	return Result;
}

bool UActorToolset::HasTag(AActor* Actor, const FString& Tag)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return false;
	}
	return Actor->ActorHasTag(FName(*Tag));
}

void UActorToolset::AddTag(AActor* Actor, const FString& Tag)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return;
	}
	if (!UE::EditorToolset::RequireEditable(Actor))
	{
		return;
	}
	const FName TagName(*Tag);
	if (Actor->ActorHasTag(TagName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Actor \"%s\" already has tag \"%s\"."), *Actor->GetActorLabel(), *Tag));
		return;
	}
	Actor->Modify();
	Actor->Tags.Add(TagName);
}

void UActorToolset::RemoveTag(AActor* Actor, const FString& Tag)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return;
	}
	if (!UE::EditorToolset::RequireEditable(Actor))
	{
		return;
	}
	const FName TagName(*Tag);
	if (!Actor->ActorHasTag(TagName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Actor \"%s\" does not have tag \"%s\"."), *Actor->GetActorLabel(), *Tag));
		return;
	}
	Actor->Modify();
	Actor->Tags.Remove(TagName);
}

FTransform UActorToolset::GetActorTransform(AActor* Actor)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return FTransform();
	}
	if (UBlueprintEditorLibrary::GetBlueprintAsset(Actor->GetOuter()))
	{
		USceneComponent* Root = GetRootComponent(Actor);
		return Root ? Root->GetRelativeTransform() : FTransform();
	}
	return Actor->GetActorTransform();
}

namespace
{
	// Returns Current with whichever of Translation, Rotation and Scale are set replacing its parts.
	FTransform WithOverrides(
		const FTransform& Current, const TOptional<FVector>& Translation, const TOptional<FRotator>& Rotation,
		const TOptional<FVector>& Scale)
	{
		FTransform Result = Current;
		if (Translation.IsSet())
		{
			Result.SetTranslation(Translation.GetValue());
		}
		if (Rotation.IsSet())
		{
			Result.SetRotation(Rotation.GetValue().Quaternion());
		}
		if (Scale.IsSet())
		{
			Result.SetScale3D(Scale.GetValue());
		}
		return Result;
	}
}

void UActorToolset::SetActorTransform(
	AActor* Actor, TOptional<FVector> Translation, TOptional<FRotator> Rotation, TOptional<FVector> Scale,
	bool bWorldSpace)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return;
	}
	// Read the current transform in the space it's written in. GetActorTransform is already the root's
	// relative transform for a blueprint actor, which only has that.
	FTransform Current = GetActorTransform(Actor);
	if (!bWorldSpace && !UBlueprintEditorLibrary::GetBlueprintAsset(Actor->GetOuter()))
	{
		const USceneComponent* Root = Actor->GetRootComponent();
		Current = Root ? Root->GetRelativeTransform() : FTransform::Identity;
	}
	UE::EditorToolset::SetActorTransform(Actor, WithOverrides(Current, Translation, Rotation, Scale), bWorldSpace);
}

FTransform UActorToolset::GetComponentTransform(USceneComponent* Component)
{
	if (!Component)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null."));
		return FTransform();
	}
	const FBlueprintActorContext Context = GetBlueprintActorContext(Component);
	if (Context.Blueprint)
	{
		return ComponentTransformRelativeToActor(Component);
	}
	return Component->GetComponentToWorld();
}

void UActorToolset::SetComponentTransform(
	USceneComponent* Component, TOptional<FVector> Translation, TOptional<FRotator> Rotation,
	TOptional<FVector> Scale, bool bWorldSpace)
{
	if (!Component)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null."));
		return;
	}
	// Read the current transform in the space it's written in.
	const FTransform Xform = WithOverrides(
		bWorldSpace ? GetComponentTransform(Component) : Component->GetRelativeTransform(),
		Translation, Rotation, Scale);
	if (!UE::EditorToolset::RequireEditable(Component))
	{
		return;
	}
	const FBlueprintActorContext Context = GetBlueprintActorContext(Component);
	Component->Modify();
	if (Context.Blueprint)
	{
		FTransform NewRelative = Xform;
		if (bWorldSpace)
		{
			if (USceneComponent* Parent = GetParentComponent(Component))
			{
				NewRelative = UKismetMathLibrary::MakeRelativeTransform(
					Xform, ComponentTransformRelativeToActor(Parent));
			}
		}
		Component->SetRelativeTransform(NewRelative, false, nullptr, TeleportType(true));
		RequireBlueprintCompiles(Context.Blueprint);
		return;
	}
	if (bWorldSpace)
	{
		Component->SetWorldTransform(Xform, false, nullptr, TeleportType(true));
	}
	else
	{
		Component->SetRelativeTransform(Xform, false, nullptr, TeleportType(true));
	}
}

void UActorToolset::LookAt(AActor* Actor, const FVector& Target)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return;
	}
	if (!UE::EditorToolset::RequireEditable(Actor))
	{
		return;
	}
	UBlueprint* Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(Actor->GetOuter());
	if (Blueprint)
	{
		USceneComponent* Root = GetRootComponent(Actor);
		if (!Root)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Cannot look_at blueprint actor \"%s\" because it has no root component. ")
				TEXT("Add a SceneComponent first."), *Actor->GetActorLabel()));
			return;
		}
		const FRotator Rotation = UKismetMathLibrary::FindLookAtRotation(Root->GetRelativeLocation(), Target);
		Root->Modify();
		Root->SetRelativeRotation(Rotation, false, nullptr, TeleportType(true));
		RequireBlueprintCompiles(Blueprint);
		return;
	}
	const FRotator Rotation = UKismetMathLibrary::FindLookAtRotation(Actor->GetActorLocation(), Target);
	if (USceneComponent* Root = Actor->GetRootComponent())
	{
		Root->Modify();
	}
	Actor->SetActorRotation(Rotation, TeleportType(true));
}

USceneComponent* UActorToolset::GetRootComponent(AActor* Actor)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return nullptr;
	}
	if (USceneComponent* Root = Actor->GetRootComponent())
	{
		return Root;
	}
	TArray<FSubobjectDataHandle> Handles;
	GetSubobjectHandles(Actor, Handles);
	for (const FSubobjectDataHandle& Handle : Handles)
	{
		const FSubobjectData* Data = Handle.GetData();
		if (Data && Data->IsRootComponent())
		{
			return const_cast<USceneComponent*>(
				Cast<USceneComponent>(USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*Data)));
		}
	}
	return nullptr;
}

AActor* UActorToolset::GetComponentActor(UActorComponent* Component)
{
	if (!Component)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null."));
		return nullptr;
	}
	const FBlueprintActorContext Context = GetBlueprintActorContext(Component);
	if (!Context.Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not determine owning actor for %s."), *Component->GetName()));
		return nullptr;
	}
	return Context.Actor;
}

USceneComponent* UActorToolset::GetParentComponent(USceneComponent* Component)
{
	if (!Component)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null."));
		return nullptr;
	}
	const FBlueprintActorContext Context = GetBlueprintActorContext(Component);
	if (!Context.Blueprint)
	{
		return Component->GetAttachParent();
	}
	TArray<FSubobjectDataHandle> Handles;
	GetSubobjectHandles(Context.Actor, Handles);
	for (const FSubobjectDataHandle& Handle : Handles)
	{
		FSubobjectData* Data = Handle.GetData();
		if (!Data || USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*Data) != Component)
		{
			continue;
		}
		const FSubobjectDataHandle ParentHandle = Data->GetParentHandle();
		if (!ParentHandle.IsValid())
		{
			return nullptr;
		}
		const FSubobjectData* ParentData = ParentHandle.GetData();
		if (!ParentData || ParentData->IsActor())
		{
			return nullptr;
		}
		return const_cast<USceneComponent*>(
			Cast<USceneComponent>(USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*ParentData)));
	}
	return nullptr;
}

bool UActorToolset::SetParentComponent(USceneComponent* Component, USceneComponent* Parent)
{
	if (!Component)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null."));
		return false;
	}
	if (!UE::EditorToolset::RequireEditable(Component))
	{
		return false;
	}
	const FBlueprintActorContext Context = GetBlueprintActorContext(Component);
	if (!Context.Blueprint)
	{
		// Attaching our root to another actor's component is valid (actor attachment).
		// Reparenting root to a component within the same actor is not supported.
		if (Parent && Context.Actor && Context.Actor->GetRootComponent() == Component
			&& Parent->GetOuter() == Context.Actor)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT(
				"Cannot reparent the root component of a scene instance actor. "
				"To change the root component, use a blueprint actor."));
			return false;
		}
		Component->Modify();
		if (!Parent)
		{
			Component->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
			return true;
		}
		return Component->AttachToComponent(Parent, FAttachmentTransformRules::KeepWorldTransform);
	}

	// Component is in a blueprint.
	if (!Parent)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s is in a blueprint and cannot be parented to the world."), *Component->GetName()));
		return false;
	}
	if (Component == Parent)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Cannot parent %s to itself."), *Component->GetName()));
		return false;
	}

	FSubobjectDataHandle ActorHandle;
	FSubobjectDataHandle ComponentHandle;
	bool bComponentIsRoot = false;
	FSubobjectDataHandle ParentHandle;
	FSubobjectData* ParentData = nullptr;
	TArray<FSubobjectDataHandle> Handles;
	GetSubobjectHandles(Context.Actor, Handles);
	for (const FSubobjectDataHandle& Handle : Handles)
	{
		FSubobjectData* Data = Handle.GetData();
		if (!Data)
		{
			continue;
		}
		if (Data->IsActor())
		{
			ActorHandle = Handle;
			continue;
		}
		const UObject* Obj = USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*Data);
		if (Obj == Component)
		{
			ComponentHandle = Handle;
			bComponentIsRoot = Data->IsRootComponent();
		}
		else if (Obj == Parent)
		{
			ParentHandle = Handle;
			ParentData = Data;
		}
	}
	if (!ActorHandle.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not find actor handle for %s."), *Context.Actor->GetName()));
		return false;
	}
	if (!ComponentHandle.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not find subobject handle for %s."), *Component->GetName()));
		return false;
	}
	if (!ParentHandle.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s is not a component of the same blueprint. Blueprint components can only be ")
			TEXT("parented within the same blueprint."), *Parent->GetName()));
		return false;
	}

	// MakeNewSceneRoot only promotes a component to be the new scene root; it cannot reparent
	// arbitrary components. Dispatch by which side is moving.
	if (bComponentIsRoot)
	{
		if (!ParentData->CanReparent())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s cannot be promoted to the scene root because it is an inherited or ")
				TEXT("otherwise non-reparentable component."), *Parent->GetName()));
			return false;
		}
		return Sds()->MakeNewSceneRoot(ActorHandle, ParentHandle, Context.Blueprint);
	}
	FReparentSubobjectParams Params;
	Params.NewParentHandle = ParentHandle;
	Params.BlueprintContext = Context.Blueprint;
	Params.ActorPreviewContext = Context.Actor;
	return Sds()->ReparentSubobject(Params, ComponentHandle);
}

FBox UActorToolset::GetActorBounds(AActor* Actor)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return FBox(EForceInit::ForceInit);
	}
	FVector Origin;
	FVector Extent;
	Actor->GetActorBounds(false, Origin, Extent);
	return FBox(Origin - Extent, Origin + Extent);
}

TArray<UActorComponent*> UActorToolset::GetComponents(AActor* Actor, UClass* ComponentType)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return {};
	}
	UClass* FilterClass = ComponentType ? ComponentType : UActorComponent::StaticClass();
	UBlueprint* Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(Actor->GetOuter());
	if (!Blueprint)
	{
		return Actor->K2_GetComponentsByClass(FilterClass);
	}

	// For blueprint actors, K2_GetComponentsByClass returns nothing, so we must enumerate
	// subobjects via the SubobjectDataSubsystem instead.
	TArray<FSubobjectDataHandle> Handles;
	GetSubobjectHandles(Actor, Handles);
	TArray<UActorComponent*> Result;
	TSet<UActorComponent*> Seen;
	for (const FSubobjectDataHandle& Handle : Handles)
	{
		const FSubobjectData* Data = Handle.GetData();
		if (!Data || Data->IsActor())
		{
			continue;
		}
		UActorComponent* Obj = const_cast<UActorComponent*>(
			Cast<UActorComponent>(USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*Data)));
		if (Obj && Obj->GetClass()->IsChildOf(FilterClass) && !Seen.Contains(Obj))
		{
			Seen.Add(Obj);
			Result.Add(Obj);
		}
	}
	return Result;
}

UActorComponent* UActorToolset::AddComponent(UObject* Owner, UClass* ComponentType, const FString& Name)
{
	return UE::EditorToolset::AddComponent(Owner, ComponentType, Name);
}

bool UActorToolset::RemoveComponent(UActorComponent* Component)
{
	if (!Component)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Component must not be null."));
		return false;
	}
	if (!UE::EditorToolset::RequireEditable(Component))
	{
		return false;
	}

	UObject* Outer = Component->GetOuter();
	UBlueprint* Blueprint = nullptr;
	AActor* Actor = nullptr;
	if (AActor* OuterActor = Cast<AActor>(Outer))
	{
		Actor = OuterActor;
		Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(Actor->GetOuter());
	}
	else
	{
		Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(Outer);
		if (!Blueprint)
		{
			UKismetSystemLibrary::RaiseScriptError(
				FString::Printf(TEXT("%s is not owned by an Actor or Blueprint."), *Component->GetName()));
			return false;
		}
		Actor = Cast<AActor>(GetDefaultObjectForBlueprint(Blueprint));
		if (!Actor)
		{
			UKismetSystemLibrary::RaiseScriptError(
				FString::Printf(TEXT("%s is not owned by an Actor Blueprint."), *Component->GetName()));
			return false;
		}
	}

	FSubobjectDataHandle ActorHandle;
	FSubobjectDataHandle ComponentHandle;
	TArray<FSubobjectDataHandle> Handles;
	GetSubobjectHandles(Actor, Handles);
	for (const FSubobjectDataHandle& Handle : Handles)
	{
		FSubobjectData* Data = Handle.GetData();
		if (!Data)
		{
			continue;
		}
		if (Data->IsActor())
		{
			ActorHandle = Handle;
		}
		else if (USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*Data) == Component)
		{
			ComponentHandle = Handle;
		}
		if (ActorHandle.IsValid() && ComponentHandle.IsValid())
		{
			break;
		}
	}

	if (!ActorHandle.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not find actor handle for %s."), *Actor->GetName()));
		return false;
	}
	if (!ComponentHandle.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not find subobject handle for %s."), *Component->GetName()));
		return false;
	}

	const int32 Deleted = Blueprint
		? Sds()->DeleteSubobject(ActorHandle, ComponentHandle, Blueprint)
		: Sds()->K2_DeleteSubobjectFromInstance(ActorHandle, ComponentHandle);
	if (Deleted <= 0)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to remove component %s."), *Component->GetName()));
		return false;
	}

	if (Blueprint)
	{
		RequireBlueprintCompiles(Blueprint);
	}
	return true;
}

FString UActorToolset::Diff(AActor* OldActor, AActor* NewActor)
{
	return UE::EditorToolset::DiffActors(OldActor, NewActor);
}

FString UActorToolset::GetCanonicalActorState(AActor* Actor)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return FString();
	}
	return UE::ToolsetRegistry::ToCanonicalJsonString(
		MakeShared<FJsonValueObject>(UE::ToolsetRegistry::CanonicalActorStateJson(Actor)));
}

USubobjectDataSubsystem* UActorToolset::Sds()
{
	return USubobjectDataSubsystem::Get();
}

void UActorToolset::GetSubobjectHandles(AActor* Actor, TArray<FSubobjectDataHandle>& OutHandles)
{
	OutHandles.Reset();
	if (USubobjectDataSubsystem* Subsystem = Sds())
	{
		Subsystem->GatherSubobjectData(Actor, OutHandles);
	}
}

UActorToolset::FBlueprintActorContext UActorToolset::GetBlueprintActorContext(UActorComponent* Component)
{
	if (!Component)
	{
		return {};
	}
	if (AActor* OuterActor = Cast<AActor>(Component->GetOuter()))
	{
		return {UBlueprintEditorLibrary::GetBlueprintAsset(OuterActor->GetOuter()), OuterActor};
	}
	UBlueprint* Blueprint = UBlueprintEditorLibrary::GetBlueprintAsset(Component->GetOuter());
	if (!Blueprint)
	{
		return {};
	}
	AActor* Actor = Cast<AActor>(GetDefaultObjectForBlueprint(Blueprint));
	if (!Actor)
	{
		return {};
	}
	// Verify the component actually belongs to this blueprint via SDS to avoid false positives
	// from GetBlueprintAsset returning stale results.
	TArray<FSubobjectDataHandle> Handles;
	GetSubobjectHandles(Actor, Handles);
	for (const FSubobjectDataHandle& Handle : Handles)
	{
		const FSubobjectData* Data = Handle.GetData();
		if (Data && USubobjectDataBlueprintFunctionLibrary::GetAssociatedObject(*Data) == Component)
		{
			return {Blueprint, Actor};
		}
	}
	return {};
}

UObject* UActorToolset::GetDefaultObjectForBlueprint(UBlueprint* Blueprint)
{
	return (Blueprint && Blueprint->GeneratedClass) ? Blueprint->GeneratedClass->GetDefaultObject() : nullptr;
}

FTransform UActorToolset::ComponentTransformRelativeToActor(USceneComponent* Component)
{
	FTransform Xform = Component->GetRelativeTransform();
	USceneComponent* Parent = GetParentComponent(Component);
	while (Parent)
	{
		Xform = UKismetMathLibrary::ComposeTransforms(Xform, Parent->GetRelativeTransform());
		Parent = GetParentComponent(Parent);
	}
	return Xform;
}

bool UActorToolset::RequireBlueprintCompiles(UBlueprint* Blueprint)
{
	if (UBlueprintEditorLibrary::CompileBlueprint(Blueprint))
	{
		return true;
	}
	UKismetSystemLibrary::RaiseScriptError(
		FString::Printf(TEXT("Blueprint '%s' failed to compile."), *Blueprint->GetName()));
	return false;
}

