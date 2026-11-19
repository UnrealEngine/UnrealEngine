// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTagsEditorSubsystem.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Components/ActorComponent.h"
#include "Containers/Set.h"
#include "Containers/VersePath.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Internationalization/Internationalization.h"
#include "IVerseTagsModule.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/ComponentEditorUtils.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "ScopedTransaction.h"
#include "SubobjectData.h"
#include "SubobjectDataHandle.h"
#include "SubobjectDataSubsystem.h"
#include "Tag.h"
#include "TagRegistrationHandler.h"
#include "Templates/SharedPointer.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "VerseTagMarkupComponent.h"
#include "VerseTagPickerUtils.h"
#include "VerseTagTypeInfo.h"
#include "VerseTagTypeInfoContainer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTagsEditorSubsystem)

#define LOCTEXT_NAMESPACE "VerseTagsEditorSubsystem"

namespace UE::VerseTagsEditorSubsystem::Private
{
	const UWorld* GetEditorWorld()
	{
		const UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		if (!EditorWorld)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No editor level is open."));
		}
		return EditorWorld;
	}

	UTagRegistrationHandler* GetTagRegistrationHandler()
	{
		UTagRegistrationHandler* TagRegistrationHandler = IVerseTagsModule::Get().GetTagRegistrationHandler();
		if (!TagRegistrationHandler)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The Verse tag registry is unavailable."));
		}
		return TagRegistrationHandler;
	}

	// The tag picker's roots for a tag edited on Referencer.
	bool GetSelectableRootTags(const UObject* Referencer, TArray<TSharedRef<FVerseTagNode>>& OutRootTags)
	{
		OutRootTags.Reset();
		if (!GetTagRegistrationHandler())
		{
			return false;
		}

		FAssetReferenceFilterContext AssetReferenceFilterContext;
		AssetReferenceFilterContext.AddReferencingAsset(Referencer);
		OutRootTags = UE::VerseTagsEditor::GetSelectableRootTags(AssetReferenceFilterContext);
		return true;
	}

	bool RequireTags(const TArray<FString>& VersePaths)
	{
		if (VersePaths.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Tags must not be empty."));
			return false;
		}
		return true;
	}

	// Includes the tags the picker hides.
	TSharedPtr<FVerseTagNode> FindRegisteredTagNode(UTagRegistrationHandler& TagRegistrationHandler, const FString& VersePath)
	{
		TSharedPtr<FVerseTagNode> TagNode =
			UE::VerseTagsEditor::FindTagNodeByVersePath(TagRegistrationHandler.GetRootTags(), VersePath);
		if (!TagNode.IsValid())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a registered Verse tag. ListTags returns the available tags."), *VersePath));
		}
		return TagNode;
	}

	// Scope says where the tag was looked for, e.g. "in the current level".
	TSharedPtr<FVerseTagNode> FindSelectableTagNode(
		const TArray<TSharedRef<FVerseTagNode>>& SelectableRootTags,
		const FString& VersePath,
		const FString& Scope)
	{
		if (SelectableRootTags.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No Verse tags are available. Verse tags are classes defined in "
				"Verse code; new ones appear on the next editor tick after a Verse build."));
			return nullptr;
		}

		TSharedPtr<FVerseTagNode> TagNode = UE::VerseTagsEditor::FindTagNodeByVersePath(SelectableRootTags, VersePath);
		if (!TagNode.IsValid())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a Verse tag available %s. ListTags returns the available tags."), *VersePath, *Scope));
		}
		return TagNode;
	}

	// A tag the picker would let a user check on Actor.
	TSharedPtr<FVerseTagNode> FindCheckableTagNode(
		const AActor& Actor,
		const TArray<TSharedRef<FVerseTagNode>>& SelectableRootTags,
		const FString& VersePath)
	{
		const TSharedPtr<FVerseTagNode> TagNode =
			FindSelectableTagNode(SelectableRootTags, VersePath, FString::Printf(TEXT("to %s"), *Actor.GetActorNameOrLabel()));
		if (!TagNode.IsValid())
		{
			return nullptr;
		}
		if (!TagNode->GetCompleteTag().IsInstantiable())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is abstract or not castable; use its descendant castable tags instead."), *VersePath));
			return nullptr;
		}
		return TagNode;
	}

	bool RequireEditableActor(const AActor* Actor)
	{
		if (!Actor)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
			return false;
		}

		const UWorld* World = Actor->GetWorld();
		if (Actor->IsTemplate() || !World || World->IsGameWorld())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s is not an actor placed in an editor level."), *Actor->GetActorNameOrLabel()));
			return false;
		}

		if (const ULevelInstanceSubsystem* LevelInstanceSubsystem = World->GetSubsystem<ULevelInstanceSubsystem>())
		{
			const ILevelInstanceInterface* OwningLevelInstance = LevelInstanceSubsystem->GetOwningLevelInstance(Actor->GetLevel());
			if (OwningLevelInstance && !LevelInstanceSubsystem->IsEditingLevelInstance(OwningLevelInstance))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("%s is inside a level instance that is not being edited."), *Actor->GetActorNameOrLabel()));
				return false;
			}
		}
		return true;
	}

	bool IsLockedByBlueprint(const UActorComponent& Component)
	{
		const UActorComponent* Archetype = Cast<UActorComponent>(Component.GetArchetype());
		while (Archetype
			&& (Archetype->GetOuter()->IsA<UBlueprintGeneratedClass>()
				|| Archetype->GetOuter()->GetClass()->HasAllClassFlags(CLASS_CompiledFromBlueprint)))
		{
			if (!Archetype->bEditableWhenInherited)
			{
				return true;
			}
			Archetype = Cast<UActorComponent>(Archetype->GetArchetype());
		}
		return false;
	}

	// As the Details panel decides. Editing a construction-script component would rebuild it and drop the edit.
	bool IsEditable(const UVerseTagMarkupComponent& MarkupComponent)
	{
		return FComponentEditorUtils::CanEditComponentInstance(&MarkupComponent, nullptr, /*bAllowUserContructionScript=*/ false)
			&& !IsLockedByBlueprint(MarkupComponent);
	}

	UVerseTagMarkupComponent* AddMarkupComponent(AActor& Actor)
	{
		USubobjectDataSubsystem* SubobjectDataSubsystem = USubobjectDataSubsystem::Get();
		TArray<FSubobjectDataHandle> SubobjectHandles;
		SubobjectDataSubsystem->K2_GatherSubobjectDataForInstance(&Actor, SubobjectHandles);
		const FSubobjectDataHandle* ActorHandle = SubobjectHandles.FindByPredicate([](const FSubobjectDataHandle& Handle)
		{
			const FSubobjectData* Data = Handle.GetData();
			return Data && Data->IsActor();
		});

		UVerseTagMarkupComponent* MarkupComponent = nullptr;
		if (ActorHandle)
		{
			FAddNewSubobjectParams AddParams;
			AddParams.ParentHandle = *ActorHandle;
			AddParams.NewClass = UVerseTagMarkupComponent::StaticClass();
			FText FailReason;
			const FSubobjectDataHandle NewHandle = SubobjectDataSubsystem->AddNewSubobject(AddParams, FailReason);
			if (!FailReason.IsEmpty())
			{
				UKismetSystemLibrary::RaiseScriptError(FailReason.ToString());
				return nullptr;
			}
			const FSubobjectData* NewData = NewHandle.GetData();
			MarkupComponent = NewData ? const_cast<UVerseTagMarkupComponent*>(NewData->GetObject<UVerseTagMarkupComponent>()) : nullptr;
		}
		if (!MarkupComponent)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Could not add a Verse Tag Markup component to %s."), *Actor.GetActorNameOrLabel()));
		}
		return MarkupComponent;
	}

	// The component has no tag setter, so tags are written through reflection with the Details panel's notifications.
	FStructProperty* FindTagsProperty()
	{
		FStructProperty* TagsProperty =
			FindFProperty<FStructProperty>(UVerseTagMarkupComponent::StaticClass(), TEXT("InternalTags"));
		if (!ensure(TagsProperty && TagsProperty->Struct == FVerseTagTypeInfoContainer::StaticStruct()))
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("UVerseTagMarkupComponent no longer stores its tags in InternalTags."));
			return nullptr;
		}
		return TagsProperty;
	}

	void SetTags(UVerseTagMarkupComponent& MarkupComponent, FStructProperty& TagsProperty, const FVerseTagTypeInfoContainer& NewTags)
	{
		MarkupComponent.SetFlags(RF_Transactional);
		MarkupComponent.Modify();
		MarkupComponent.PreEditChange(&TagsProperty);
		*TagsProperty.ContainerPtrToValuePtr<FVerseTagTypeInfoContainer>(&MarkupComponent) = NewTags;
		FPropertyChangedEvent PropertyChangedEvent(&TagsProperty, EPropertyChangeType::Unspecified);
		MarkupComponent.PostEditChangeProperty(PropertyChangedEvent);
	}

	FVerseTagTypeInfoContainer GetComponentTags(const UVerseTagMarkupComponent* MarkupComponent)
	{
		FVerseTagTypeInfoContainer Tags;
		if (MarkupComponent)
		{
			MarkupComponent->GetTagTypeInfos(Tags);
		}
		return Tags;
	}

	// Verse tag queries match the tags of every markup component on the actor.
	FVerseTagTypeInfoContainer GetActorTags(const AActor& Actor)
	{
		TArray<UVerseTagMarkupComponent*> MarkupComponents;
		Actor.GetComponents(MarkupComponents);
		FVerseTagTypeInfoContainer ActorTags;
		for (const UVerseTagMarkupComponent* MarkupComponent : MarkupComponents)
		{
			const FVerseTagTypeInfoContainer ComponentTags = GetComponentTags(MarkupComponent);
			for (TArray<FVerseTagTypeInfo>::TConstIterator It = ComponentTags.CreateTypeInfoIterator(); It; ++It)
			{
				if (It->IsValid() && !ActorTags.HasExact(*It))
				{
					ActorTags.AddTag(*It);
				}
			}
		}
		return ActorTags;
	}

	TArray<FString> ToVersePaths(const FVerseTagTypeInfoContainer& Tags)
	{
		TArray<FString> VersePaths;
		for (TArray<FVerseTagTypeInfo>::TConstIterator It = Tags.CreateTypeInfoIterator(); It; ++It)
		{
			VersePaths.Add(It->GetTagVersePath().ToString());
		}
		return VersePaths;
	}

	struct FMarkupComponentEdit
	{
		// Null to add a new component.
		UVerseTagMarkupComponent* MarkupComponent = nullptr;
		FVerseTagTypeInfoContainer NewTags;
	};

	// Applies only the edits that change something, in one transaction, so a no-op leaves the actor and undo untouched.
	TArray<FString> CommitEdits(AActor& Actor, const FText& TransactionDescription, TArray<FMarkupComponentEdit> Edits)
	{
		FStructProperty* TagsProperty = FindTagsProperty();
		if (!TagsProperty)
		{
			return {};
		}

		Edits.RemoveAll([](const FMarkupComponentEdit& Edit)
		{
			return Edit.MarkupComponent
				? FVerseTagTypeInfoContainer::Equals(GetComponentTags(Edit.MarkupComponent), Edit.NewTags)
				: Edit.NewTags.Num() == 0;
		});
		if (!Edits.IsEmpty())
		{
			FScopedTransaction Transaction(TransactionDescription);
			for (FMarkupComponentEdit& Edit : Edits)
			{
				if (!Edit.MarkupComponent)
				{
					Edit.MarkupComponent = AddMarkupComponent(Actor);
					if (!Edit.MarkupComponent)
					{
						return {};
					}
				}
				SetTags(*Edit.MarkupComponent, *TagsProperty, Edit.NewTags);
			}
		}
		return ToVersePaths(GetActorTags(Actor));
	}

	void RemoveTagAndDescendants(FVerseTagTypeInfoContainer& Tags, const FVerseTagNode& TagNode)
	{
		Tags.RemoveTag(TagNode.GetCompleteTag());
		for (const TSharedRef<FVerseTagNode>& ChildNode : TagNode.GetChildTagNodes())
		{
			RemoveTagAndDescendants(Tags, *ChildNode);
		}
	}

	void AppendTagInfos(
		const TArray<TSharedRef<FVerseTagNode>>& TagNodes,
		const FString& NameFilter,
		TArray<FVerseTagInfo>& OutTagInfos)
	{
		TArray<TSharedRef<FVerseTagNode>> SortedTagNodes = TagNodes;
		UE::VerseTagsEditor::SortTagNodes(SortedTagNodes);
		for (const TSharedRef<FVerseTagNode>& TagNode : SortedTagNodes)
		{
			FVerseTagInfo TagInfo;
			TagInfo.VersePath = TagNode->GetTagVersePath().ToString();
			TagInfo.DisplayName = TagNode->GetTagDisplayName().ToString();
			if (const TSharedPtr<FVerseTagNode> ParentNode = TagNode->GetParentTagNode())
			{
				TagInfo.ParentVersePath = ParentNode->GetTagVersePath().ToString();
			}
			TagInfo.bCanBeAdded = TagNode->GetCompleteTag().IsInstantiable();

			if (NameFilter.IsEmpty()
				|| TagInfo.VersePath.Contains(NameFilter, ESearchCase::IgnoreCase)
				|| TagInfo.DisplayName.Contains(NameFilter, ESearchCase::IgnoreCase))
			{
				OutTagInfos.Add(MoveTemp(TagInfo));
			}
			AppendTagInfos(TagNode->GetChildTagNodes(), NameFilter, OutTagInfos);
		}
	}
}

UObject* UVerseTagsEditorSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UVerseTagsEditorSubsystem>() : nullptr;
}

TArray<FVerseTagInfo> UVerseTagsEditorSubsystem::ListTags(const FString& NameFilter) const
{
	using namespace UE::VerseTagsEditorSubsystem::Private;

	const UWorld* EditorWorld = GetEditorWorld();
	TArray<TSharedRef<FVerseTagNode>> RootTags;
	if (!EditorWorld || !GetSelectableRootTags(EditorWorld, RootTags))
	{
		return {};
	}

	TArray<FVerseTagInfo> TagInfos;
	AppendTagInfos(RootTags, NameFilter, TagInfos);
	return TagInfos;
}

TArray<FString> UVerseTagsEditorSubsystem::GetActorTags(AActor* Actor) const
{
	using namespace UE::VerseTagsEditorSubsystem::Private;

	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return {};
	}
	return ToVersePaths(UE::VerseTagsEditorSubsystem::Private::GetActorTags(*Actor));
}

TArray<AActor*> UVerseTagsEditorSubsystem::FindActorsWithTags(const TArray<FString>& Tags, bool bMatchAll) const
{
	using namespace UE::VerseTagsEditorSubsystem::Private;

	const UWorld* EditorWorld = GetEditorWorld();
	TArray<TSharedRef<FVerseTagNode>> SelectableRootTags;
	if (!EditorWorld || !RequireTags(Tags) || !GetSelectableRootTags(EditorWorld, SelectableRootTags))
	{
		return {};
	}

	TArray<FVerseTagTypeInfo> QueryTags;
	for (const FString& VersePath : Tags)
	{
		const TSharedPtr<FVerseTagNode> TagNode =
			FindSelectableTagNode(SelectableRootTags, VersePath, TEXT("in the current level"));
		if (!TagNode.IsValid())
		{
			return {};
		}
		QueryTags.Add(TagNode->GetCompleteTag());
	}

	TSet<AActor*> TaggedActors;
	for (const UVerseTagMarkupComponent* MarkupComponent : TObjectRange<UVerseTagMarkupComponent>())
	{
		AActor* Owner = IsValid(MarkupComponent) ? MarkupComponent->GetOwner() : nullptr;
		if (IsValid(Owner) && !Owner->IsTemplate() && Owner->GetWorld() == EditorWorld)
		{
			TaggedActors.Add(Owner);
		}
	}

	TArray<AActor*> Matches;
	for (AActor* Actor : TaggedActors)
	{
		const FVerseTagTypeInfoContainer ActorTags = UE::VerseTagsEditorSubsystem::Private::GetActorTags(*Actor);
		const auto HasTag = [&ActorTags](const FVerseTagTypeInfo& Tag)
		{
			return ActorTags.Has(Tag);
		};
		if (bMatchAll ? Algo::AllOf(QueryTags, HasTag) : Algo::AnyOf(QueryTags, HasTag))
		{
			Matches.Add(Actor);
		}
	}
	Matches.Sort([](const AActor& Left, const AActor& Right)
	{
		return Left.GetActorNameOrLabel() < Right.GetActorNameOrLabel();
	});
	return Matches;
}

TArray<FString> UVerseTagsEditorSubsystem::AddActorTags(AActor* Actor, const TArray<FString>& Tags)
{
	using namespace UE::VerseTagsEditorSubsystem::Private;

	TArray<TSharedRef<FVerseTagNode>> SelectableRootTags;
	if (!RequireEditableActor(Actor) || !RequireTags(Tags) || !GetSelectableRootTags(Actor, SelectableRootTags))
	{
		return {};
	}

	TArray<FVerseTagTypeInfo> TagsToAdd;
	for (const FString& VersePath : Tags)
	{
		const TSharedPtr<FVerseTagNode> TagNode = FindCheckableTagNode(*Actor, SelectableRootTags, VersePath);
		if (!TagNode.IsValid())
		{
			return {};
		}
		TagsToAdd.Add(TagNode->GetCompleteTag());
	}

	TArray<UVerseTagMarkupComponent*> MarkupComponents;
	Actor->GetComponents(MarkupComponents);
	UVerseTagMarkupComponent* const* EditableComponent = MarkupComponents.FindByPredicate(
		[](const UVerseTagMarkupComponent* MarkupComponent)
		{
			return IsEditable(*MarkupComponent);
		});

	FMarkupComponentEdit Edit;
	Edit.MarkupComponent = EditableComponent ? *EditableComponent : nullptr;
	Edit.NewTags = GetComponentTags(Edit.MarkupComponent);
	FVerseTagTypeInfoContainer ActorTags = UE::VerseTagsEditorSubsystem::Private::GetActorTags(*Actor);
	for (const FVerseTagTypeInfo& Tag : TagsToAdd)
	{
		// Has() also matches descendants, which the picker shows as already checking this tag.
		if (ActorTags.Has(Tag))
		{
			continue;
		}

		TArray<FVerseTagTypeInfo> AncestorTags;
		Tag.GetParentTagTypes(AncestorTags);
		for (const FVerseTagTypeInfo& AncestorTag : AncestorTags)
		{
			Edit.NewTags.RemoveTag(AncestorTag);
		}
		Edit.NewTags.AddTag(Tag);
		ActorTags.AddTag(Tag);
	}
	return CommitEdits(*Actor, LOCTEXT("AddTag_Transaction", "Add Verse Tag"), { Edit });
}

TArray<FString> UVerseTagsEditorSubsystem::RemoveActorTags(AActor* Actor, const TArray<FString>& Tags)
{
	using namespace UE::VerseTagsEditorSubsystem::Private;

	if (!RequireEditableActor(Actor) || !RequireTags(Tags))
	{
		return {};
	}
	UTagRegistrationHandler* TagRegistrationHandler = GetTagRegistrationHandler();
	TArray<TSharedRef<FVerseTagNode>> SelectableRootTags;
	if (!TagRegistrationHandler || !GetSelectableRootTags(Actor, SelectableRootTags))
	{
		return {};
	}

	// A held tag can always be removed, even one since made abstract or hidden; one only implied by a descendant must
	// be one the picker would let a user uncheck.
	const FVerseTagTypeInfoContainer ActorTags = UE::VerseTagsEditorSubsystem::Private::GetActorTags(*Actor);
	TArray<TSharedRef<FVerseTagNode>> TagNodes;
	for (const FString& VersePath : Tags)
	{
		TSharedPtr<FVerseTagNode> TagNode = FindRegisteredTagNode(*TagRegistrationHandler, VersePath);
		if (!TagNode.IsValid())
		{
			return {};
		}
		if (!ActorTags.Has(TagNode->GetCompleteTag()))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("%s does not have the Verse tag '%s'."), *Actor->GetActorNameOrLabel(), *VersePath));
			return {};
		}
		if (!ActorTags.HasExact(TagNode->GetCompleteTag()))
		{
			if (!TagNode->GetCompleteTag().IsInstantiable())
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("'%s' cannot be instantiated (it is abstract or parametric) and %s only has it through its descendant tags; remove those instead."),
					*VersePath, *Actor->GetActorNameOrLabel()));
				return {};
			}
			TagNode = FindCheckableTagNode(*Actor, SelectableRootTags, VersePath);
			if (!TagNode.IsValid())
			{
				return {};
			}
		}
		TagNodes.Add(TagNode.ToSharedRef());
	}

	TArray<UVerseTagMarkupComponent*> MarkupComponents;
	Actor->GetComponents(MarkupComponents);
	TArray<FMarkupComponentEdit> Edits;
	FVerseTagTypeInfoContainer LockedTags;
	for (UVerseTagMarkupComponent* MarkupComponent : MarkupComponents)
	{
		FVerseTagTypeInfoContainer ComponentTags = GetComponentTags(MarkupComponent);
		if (!IsEditable(*MarkupComponent))
		{
			LockedTags.AppendTags(ComponentTags);
			continue;
		}

		for (const TSharedRef<FVerseTagNode>& TagNode : TagNodes)
		{
			const FVerseTagTypeInfo& Tag = TagNode->GetCompleteTag();
			// Also skips a tag an earlier one in this call removed as a descendant.
			if (!ComponentTags.Has(Tag))
			{
				continue;
			}

			ComponentTags.RemoveTag(Tag);

			// The picker decides on the parent before it removes the descendants.
			if (const TSharedPtr<FVerseTagNode> ParentNode = TagNode->GetParentTagNode())
			{
				const FVerseTagTypeInfo& ParentTag = ParentNode->GetCompleteTag();
				if (ParentTag.IsInstantiable() && !ComponentTags.Has(ParentTag))
				{
					ComponentTags.AddTag(ParentTag);
				}
			}

			for (const TSharedRef<FVerseTagNode>& ChildNode : TagNode->GetChildTagNodes())
			{
				RemoveTagAndDescendants(ComponentTags, *ChildNode);
			}
		}
		Edits.Add({ MarkupComponent, MoveTemp(ComponentTags) });
	}

	for (int32 TagIndex = 0; TagIndex < TagNodes.Num(); ++TagIndex)
	{
		if (LockedTags.Has(TagNodes[TagIndex]->GetCompleteTag()))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is on a Verse Tag Markup component of %s that cannot be edited on this actor."),
				*Tags[TagIndex], *Actor->GetActorNameOrLabel()));
			return {};
		}
	}
	return CommitEdits(*Actor, LOCTEXT("RemoveTag_Transaction", "Remove Verse Tag"), MoveTemp(Edits));
}

#undef LOCTEXT_NAMESPACE
