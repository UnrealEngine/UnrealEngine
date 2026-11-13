// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationEditorSubsystem.h"

#include "Components/PrimitiveComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "ScopedTransaction.h"

#include "UnrealCanvasGBufferCapture.h"
#include "UnrealCanvasSpatialAnnotationActor.h"
#include "UnrealCanvasSpatialAnnotationComponent.h"
#include "UnrealCanvasSpatialAnnotationLabels.h"
#include "UnrealCanvasSpatialAnnotationOps.h"
#include "SceneCaptureService.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UnrealCanvasSpatialAnnotationEditorSubsystem)

#define LOCTEXT_NAMESPACE "UnrealCanvasSpatialAnnotationEditorSubsystem"

namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private
{
	void Raise(const FString& Message)
	{
		UKismetSystemLibrary::RaiseScriptError(Message);
	}

	bool IsGroupNumber(int32 Group)
	{
		return Group >= 1 && Group <= UnrealCanvasAnnotationGroups::Count;
	}

	// Scripts count groups 1-8; the enum is 0-based.
	EUnrealCanvasAnnotationGroup ToGroup(int32 GroupNumber)
	{
		return static_cast<EUnrealCanvasAnnotationGroup>(GroupNumber - 1);
	}

	int32 ToGroupNumber(EUnrealCanvasAnnotationGroup Group)
	{
		return static_cast<int32>(Group) + 1;
	}

	bool CheckGroupNumber(int32 Group)
	{
		if (!IsGroupNumber(Group))
		{
			Raise(FString::Printf(TEXT("Group %d is out of range: colour groups are 1-%d."), Group, UnrealCanvasAnnotationGroups::Count));
			return false;
		}
		return true;
	}

	// 0 means "the active group", which the creation ops already apply when no group is set.
	bool ResolveNewGroup(int32 Group, TOptional<EUnrealCanvasAnnotationGroup>& OutGroup)
	{
		if (Group == 0)
		{
			OutGroup.Reset();
			return true;
		}
		if (!CheckGroupNumber(Group))
		{
			return false;
		}
		OutGroup = ToGroup(Group);
		return true;
	}

	UWorld* GetEditorWorld()
	{
		UWorld* World = UnrealCanvasSpatialAnnotation::GetEditorWorld();
		if (!World)
		{
			Raise(TEXT("No editor level is open."));
		}
		return World;
	}

	// A handle kept from a level that has since closed points into another world.
	bool CheckAnnotation(const UUnrealCanvasSpatialAnnotationComponent* Annotation)
	{
		if (!IsValid(Annotation))
		{
			Raise(TEXT("Annotation is null or has been removed."));
			return false;
		}
		const UWorld* World = UnrealCanvasSpatialAnnotation::GetEditorWorld();
		if (!World || Annotation->GetWorld() != World)
		{
			Raise(FString::Printf(TEXT("Annotation '%s' is not in the open editor level."), *Annotation->GetPathName()));
			return false;
		}
		return true;
	}

	FUnrealCanvasSpatialAnnotationInfo MakeInfo(UUnrealCanvasSpatialAnnotationComponent* Annotation)
	{
		FUnrealCanvasSpatialAnnotationInfo Info;
		Info.Annotation = Annotation;
		Info.Id = Annotation->Id;
		Info.ObjectId = Annotation->ObjectId;
		Info.Prompt = Annotation->Prompt;
		Info.Group = ToGroupNumber(Annotation->Group);
		Info.Owner = Annotation->GetOwner();
		Info.bIsProxy = Annotation->GetOwner() && Annotation->GetOwner()->IsA<AUnrealCanvasSpatialAnnotationActor>();
		Info.bPersisted = !UnrealCanvasSpatialAnnotation::IsAnnotationTransient(Annotation);
		return Info;
	}
}

UObject* UUnrealCanvasSpatialAnnotationEditorSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UUnrealCanvasSpatialAnnotationEditorSubsystem>() : nullptr;
}

FUnrealCanvasSpatialAnnotationInfo UUnrealCanvasSpatialAnnotationEditorSubsystem::PlaceAnnotation(
	const FString& Prompt,
	const FTransform& Transform,
	int32 Group,
	EUnrealCanvasAnnotationShape Shape)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	TOptional<EUnrealCanvasAnnotationGroup> NewGroup;
	if (!ResolveNewGroup(Group, NewGroup))
	{
		return {};
	}
	UWorld* World = GetEditorWorld();
	if (!World)
	{
		return {};
	}
	UUnrealCanvasSpatialAnnotationComponent* Annotation = UnrealCanvasSpatialAnnotation::PlaceAnnotation(World, Transform, Prompt, NewGroup, Shape);
	if (!Annotation)
	{
		Raise(TEXT("The annotation proxy could not be spawned."));
		return {};
	}
	return MakeInfo(Annotation);
}

FUnrealCanvasSpatialAnnotationInfo UUnrealCanvasSpatialAnnotationEditorSubsystem::AnnotateActor(
	AActor* Actor, const FString& Prompt, int32 Group, bool bShowLabel)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	TOptional<EUnrealCanvasAnnotationGroup> NewGroup;
	if (!ResolveNewGroup(Group, NewGroup))
	{
		return {};
	}
	UWorld* World = GetEditorWorld();
	if (!World)
	{
		return {};
	}
	if (!IsValid(Actor))
	{
		Raise(TEXT("Actor is null."));
		return {};
	}
	if (Actor->IsA<AUnrealCanvasSpatialAnnotationActor>())
	{
		Raise(FString::Printf(TEXT("'%s' is a proxy region, which is an annotation already: edit it with SetAnnotationPrompt and SetAnnotationGroup."),
			*Actor->GetActorLabel()));
		return {};
	}
	if (Actor->GetWorld() != World)
	{
		Raise(FString::Printf(TEXT("'%s' is not in the open editor level."), *Actor->GetActorLabel()));
		return {};
	}
	TInlineComponentArray<UPrimitiveComponent*> Primitives(Actor);
	if (Primitives.IsEmpty())
	{
		Raise(FString::Printf(TEXT("'%s' has no primitive component, so nothing of it can be marked in the matte."), *Actor->GetActorLabel()));
		return {};
	}

	// One undo step for the component, its prompt and its group.
	const FScopedTransaction Transaction(LOCTEXT("AnnotateActor", "Annotate Actor"));
	UUnrealCanvasSpatialAnnotationComponent* Annotation =
		UnrealCanvasSpatialAnnotation::AnnotateExistingActor(Actor, Prompt, FLinearColor::White, bShowLabel);
	if (!Annotation)
	{
		Raise(FString::Printf(TEXT("'%s' could not be annotated."), *Actor->GetActorLabel()));
		return {};
	}
	if (NewGroup.IsSet())
	{
		UnrealCanvasSpatialAnnotation::ApplyGroup(Annotation, NewGroup.GetValue());
	}
	return MakeInfo(Annotation);
}

TArray<FUnrealCanvasSpatialAnnotationInfo> UUnrealCanvasSpatialAnnotationEditorSubsystem::GetAnnotations() const
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	TArray<FUnrealCanvasSpatialAnnotationInfo> Out;
	UWorld* World = GetEditorWorld();
	if (!World)
	{
		return Out;
	}
	TArray<UUnrealCanvasSpatialAnnotationComponent*> All;
	UnrealCanvasSpatialAnnotation::CollectAnnotations(World, All);
	Out.Reserve(All.Num());
	for (UUnrealCanvasSpatialAnnotationComponent* Annotation : All)
	{
		if (Annotation)
		{
			Out.Add(MakeInfo(Annotation));
		}
	}
	return Out;
}

FUnrealCanvasSpatialAnnotationInfo UUnrealCanvasSpatialAnnotationEditorSubsystem::FindAnnotation(const FGuid& Id) const
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	UWorld* World = GetEditorWorld();
	if (!World)
	{
		return {};
	}
	UUnrealCanvasSpatialAnnotationComponent* Annotation = UnrealCanvasSpatialAnnotation::FindAnnotationById(World, Id);
	if (!Annotation)
	{
		Raise(FString::Printf(TEXT("No annotation has id %s."), *Id.ToString(EGuidFormats::DigitsWithHyphens)));
		return {};
	}
	return MakeInfo(Annotation);
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetAnnotationPrompt(UUnrealCanvasSpatialAnnotationComponent* Annotation, const FString& Prompt)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	if (CheckAnnotation(Annotation))
	{
		UnrealCanvasSpatialAnnotation::UpdateAnnotation(Annotation, Prompt, {});
	}
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetAnnotationGroup(UUnrealCanvasSpatialAnnotationComponent* Annotation, int32 Group)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	if (CheckGroupNumber(Group) && CheckAnnotation(Annotation))
	{
		UnrealCanvasSpatialAnnotation::UpdateAnnotation(Annotation, {}, ToGroup(Group));
	}
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetAnnotationShape(UUnrealCanvasSpatialAnnotationComponent* Annotation, EUnrealCanvasAnnotationShape Shape)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	if (!CheckAnnotation(Annotation))
	{
		return;
	}
	if (!UnrealCanvasSpatialAnnotation::SetAnnotationShape(Annotation, Shape))
	{
		const AActor* Owner = Annotation->GetOwner();
		Raise(FString::Printf(TEXT("Only a proxy region has a shape; this annotation marks '%s', which keeps its own."),
			Owner ? *Owner->GetActorLabel() : TEXT("an actor")));
	}
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::RemoveAnnotation(UUnrealCanvasSpatialAnnotationComponent* Annotation)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	if (!CheckAnnotation(Annotation))
	{
		return;
	}
	const FScopedTransaction Transaction(LOCTEXT("RemoveAnnotation", "Remove Unreal Canvas Annotation"));
	if (!UnrealCanvasSpatialAnnotation::RemoveAnnotation(Annotation))
	{
		Raise(TEXT("The annotation's proxy actor could not be destroyed."));
		return;
	}
	// RemoveAnnotation deselects without notifying.
	if (GEditor)
	{
		GEditor->NoteSelectionChange();
	}
}

int32 UUnrealCanvasSpatialAnnotationEditorSubsystem::RemoveAnnotationsFromActors(const TArray<AActor*>& Actors)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	UWorld* World = GetEditorWorld();
	if (!World)
	{
		return 0;
	}
	// The op skips actors outside the level; a script naming one has made a mistake worth hearing about.
	for (const AActor* Actor : Actors)
	{
		if (!IsValid(Actor))
		{
			Raise(TEXT("Actors contains a null actor."));
			return 0;
		}
		if (Actor->GetWorld() != World)
		{
			Raise(FString::Printf(TEXT("'%s' is not in the open editor level."), *Actor->GetActorLabel()));
			return 0;
		}
	}
	return UnrealCanvasSpatialAnnotation::RemoveAnnotationsFromActors(World, Actors);
}

int32 UUnrealCanvasSpatialAnnotationEditorSubsystem::RemoveAllAnnotations()
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	UWorld* World = GetEditorWorld();
	return World ? UnrealCanvasSpatialAnnotation::DestroyAllAnnotations(World) : 0;
}

TArray<int32> UUnrealCanvasSpatialAnnotationEditorSubsystem::GetVisibleGroups() const
{
	const UnrealCanvasSpatialAnnotation::FGroupState& State = UnrealCanvasSpatialAnnotation::GroupState();
	TArray<int32> Groups;
	for (int32 Index = 0; Index < UnrealCanvasAnnotationGroups::Count; ++Index)
	{
		if (State.Visible[Index])
		{
			Groups.Add(Index + 1);
		}
	}
	return Groups;
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetVisibleGroups(const TArray<int32>& Groups)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	// An MCP call that omits the argument arrives as an empty array, which would blank every annotation.
	if (Groups.IsEmpty())
	{
		Raise(TEXT("Groups is empty: list the groups to show (1-8). ShowAllGroups shows every group, and SetOverlayVisible(false) hides the overlay."));
		return;
	}
	for (const int32 Group : Groups)
	{
		if (!CheckGroupNumber(Group))
		{
			return;
		}
	}
	UnrealCanvasSpatialAnnotation::SetVisibleAnnotationGroups(Groups);
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::ShowAllGroups()
{
	UnrealCanvasSpatialAnnotation::SetAllAnnotationGroupsVisible(true);
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::IsolateGroup(int32 Group)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	if (CheckGroupNumber(Group))
	{
		UnrealCanvasSpatialAnnotation::IsolateAnnotationGroup(Group);
	}
}

int32 UUnrealCanvasSpatialAnnotationEditorSubsystem::GetActiveGroup() const
{
	return UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private::ToGroupNumber(UnrealCanvasSpatialAnnotation::GroupState().ActiveGroup);
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetActiveGroup(int32 Group)
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	if (!CheckGroupNumber(Group))
	{
		return;
	}
	UnrealCanvasSpatialAnnotation::FGroupState& State = UnrealCanvasSpatialAnnotation::GroupState();
	if (!State.Visible[Group - 1])
	{
		Raise(FString::Printf(TEXT("Group %d is hidden, so annotations created in it would not show. Show it first with SetVisibleGroups or ShowAllGroups."), Group));
		return;
	}
	State.ActiveGroup = ToGroup(Group);
}

bool UUnrealCanvasSpatialAnnotationEditorSubsystem::AreLabelsVisible() const
{
	return UnrealCanvasSpatialAnnotation::AreLabelsVisible();
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetLabelsVisible(bool bVisible)
{
	UnrealCanvasSpatialAnnotation::SetLabelsVisible(bVisible);
}

bool UUnrealCanvasSpatialAnnotationEditorSubsystem::IsOverlayVisible() const
{
	return FSceneCaptureService::Get().IsShowAnnotationsInViewport();
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetOverlayVisible(bool bVisible)
{
	FSceneCaptureService::Get().SetShowAnnotationsInViewport(bVisible);
}

int32 UUnrealCanvasSpatialAnnotationEditorSubsystem::PersistAnnotations()
{
	using namespace UE::UnrealCanvasSpatialAnnotationEditorSubsystem::Private;

	UWorld* World = GetEditorWorld();
	return World ? UnrealCanvasSpatialAnnotation::PersistAnnotations(World) : 0;
}

bool UUnrealCanvasSpatialAnnotationEditorSubsystem::ShouldPersistNewAnnotations() const
{
	return UnrealCanvasSpatialAnnotation::ShouldPersistNewAnnotations();
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetPersistNewAnnotations(bool bPersist)
{
	GetMutableDefault<UUnrealCanvasSpatialAnnotationsSettings>()->bPersistNewAnnotationsToLevel = bPersist;
}

bool UUnrealCanvasSpatialAnnotationEditorSubsystem::AreAnnotatedActorsAlwaysOnTop() const
{
	return GetDefault<UUnrealCanvasSpatialAnnotationsSettings>()->bAnnotatedAlwaysOnTop;
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetAnnotatedActorsAlwaysOnTop(bool bAlwaysOnTop)
{
	GetMutableDefault<UUnrealCanvasSpatialAnnotationsSettings>()->bAnnotatedAlwaysOnTop = bAlwaysOnTop;
}

EUnrealCanvasAnnotationCaptureStage UUnrealCanvasSpatialAnnotationEditorSubsystem::GetCaptureStage() const
{
	return GetDefault<UUnrealCanvasSpatialAnnotationsSettings>()->CaptureStage;
}

void UUnrealCanvasSpatialAnnotationEditorSubsystem::SetCaptureStage(EUnrealCanvasAnnotationCaptureStage Stage)
{
	GetMutableDefault<UUnrealCanvasSpatialAnnotationsSettings>()->CaptureStage = Stage;
	// The gather tick reapplies the setting every tick; pushing it now covers a capture in this same frame.
	FSceneCaptureService::Get().SetCaptureStage(static_cast<EUnrealCanvasCaptureStage>(Stage));
}

#undef LOCTEXT_NAMESPACE
