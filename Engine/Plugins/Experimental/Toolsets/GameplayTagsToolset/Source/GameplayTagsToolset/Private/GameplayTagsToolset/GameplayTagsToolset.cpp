// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameplayTagsToolset/GameplayTagsToolset.h"

#include "GameplayTagsToolset/GameplayTagsToolsetSettings.h"

#include "GameplayTagsEditorModule.h"
#include "GameplayTagsManager.h"
#include "GameplayTagsSettings.h"
#include "Kismet/KismetSystemLibrary.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Modules/ModuleManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameplayTagsToolset)

namespace
{
	TArray<FString> CollectDescendantTagNames(const TSharedPtr<FGameplayTagNode>& ParentNode)
	{
		TArray<FString> TagNames;
		TArray<TSharedPtr<FGameplayTagNode>> NodesToTraverse = ParentNode->GetChildTagNodes();
		while (NodesToTraverse.Num() > 0)
		{
			TSharedPtr<FGameplayTagNode> Node = NodesToTraverse.Pop(EAllowShrinking::No);
			if (Node.IsValid())
			{
				TagNames.Add(Node->GetCompleteTagName().ToString());
				NodesToTraverse.Append(Node->GetChildTagNodes());
			}
		}
		return TagNames;
	}

	IGameplayTagsEditorModule& GetModule()
	{
		return FModuleManager::LoadModuleChecked<IGameplayTagsEditorModule>(
			TEXT("GameplayTagsEditor"));
	}

	void RaiseScriptErrorFromModule(const TArray<FText>& Errors, const FString& Summary)
	{
		TArray<FString> Parts;
		Parts.Reserve(Errors.Num() + 1);
		Parts.Add(Summary);
		for (const FText& Error : Errors)
		{
			Parts.Add(Error.ToString());
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Join(Parts, TEXT("\n")));
	}
}

TArray<FString> UGameplayTagsToolset::ListTags(const FString& ParentTag)
{
	UGameplayTagsManager& TagManager = UGameplayTagsManager::Get();
	TArray<FString> TagNames;

	if (ParentTag.IsEmpty())
	{
		FGameplayTagContainer AllTags;
		TagManager.RequestAllGameplayTags(AllTags, false);
		for (const FGameplayTag& Tag : AllTags)
		{
			TagNames.Add(Tag.GetTagName().ToString());
		}
	}
	else
	{
		TSharedPtr<FGameplayTagNode> ParentNode = TagManager.FindTagNode(FName(*ParentTag));
		if (ParentNode.IsValid())
		{
			TagNames = CollectDescendantTagNames(ParentNode);
		}
	}

	TagNames.Sort();
	return TagNames;
}

FGameplayTagInfo UGameplayTagsToolset::GetTagInfo(const FString& TagName)
{
	TSharedPtr<FGameplayTagNode> TagNode =
		UGameplayTagsManager::Get().FindTagNode(FName(*TagName));

	if (!TagNode.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Gameplay tag '%s' does not exist."), *TagName));
		return FGameplayTagInfo();
	}

	FGameplayTagInfo Info;
#if WITH_EDITORONLY_DATA
	Info.Comment = TagNode->GetDevComment();
	Info.Source = TagNode->GetFirstSourceName().ToString();
#endif

	for (const TSharedPtr<FGameplayTagNode>& Child : TagNode->GetChildTagNodes())
	{
		if (Child.IsValid())
		{
			Info.Children.Add(Child->GetCompleteTagName().ToString());
		}
	}
	return Info;
}

void UGameplayTagsToolset::AddTag(
	const FString& TagName, const FString& DevComment, const FString& TagSource)
{
	if (TagName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Tag name cannot be empty."));
		return;
	}

	FName SourceName = NAME_None;
	if (TagSource.IsEmpty())
	{
		const UGameplayTagsToolsetSettings* Settings = GetDefault<UGameplayTagsToolsetSettings>();
		if (Settings && Settings->EmptySourcePolicy ==
			EGameplayTagsToolsetEmptySourcePolicy::RequireNonEmptySource)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT(
				"TagSource is required by the Gameplay Tags Toolset project settings "
				"(EmptySourcePolicy = RequireNonEmptySource)."));
			return;
		}
	}
	else
	{
		SourceName = FName(*TagSource);
	}

	TArray<FText> Errors;
	if (!GetModule().AddNewGameplayTagToINI(TagName, DevComment, SourceName, false, true, &Errors))
	{
		RaiseScriptErrorFromModule(Errors,
			FString::Printf(TEXT("Failed to add gameplay tag '%s'."), *TagName));
	}
}

void UGameplayTagsToolset::RemoveTag(const FString& TagName)
{
	TSharedPtr<FGameplayTagNode> TagNode =
		UGameplayTagsManager::Get().FindTagNode(FName(*TagName));
	if (!TagNode.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Gameplay tag '%s' does not exist."), *TagName));
		return;
	}
	TArray<FText> Errors;
	if (!GetModule().DeleteTagFromINI(TagNode, &Errors))
	{
		RaiseScriptErrorFromModule(Errors,
			FString::Printf(TEXT("Failed to remove gameplay tag '%s'."), *TagName));
	}
}

void UGameplayTagsToolset::RenameTag(const FString& OldTagName, const FString& NewTagName)
{
	if (OldTagName.IsEmpty() || NewTagName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Tag names cannot be empty."));
		return;
	}

	if (!UGameplayTagsManager::Get().FindTagNode(FName(*OldTagName)).IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Gameplay tag '%s' does not exist."), *OldTagName));
		return;
	}

	TArray<FText> Errors;
	if (!GetModule().RenameTagInINI(OldTagName, NewTagName, true, &Errors))
	{
		RaiseScriptErrorFromModule(Errors, FString::Printf(
			TEXT("Failed to rename gameplay tag '%s' to '%s'."), *OldTagName, *NewTagName));
	}
}

FGameplayTagsMoveResult UGameplayTagsToolset::MoveTags(
	const TArray<FString>& TagsToMove, const FString& TargetTagSource)
{
	FGameplayTagsMoveResult Result;

	if (TagsToMove.Num() == 0)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("TagsToMove cannot be empty."));
		return Result;
	}

	if (TargetTagSource.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("TargetTagSource cannot be empty."));
		return Result;
	}

	TArray<FText> Errors;
	GetModule().MoveTagsBetweenINI(
		TagsToMove, FName(*TargetTagSource), Result.TagsMoved, Result.FailedToMoveTags, &Errors);

	if (Errors.Num() > 0)
	{
		RaiseScriptErrorFromModule(Errors, FString::Printf(
			TEXT("Failed to move one or more gameplay tags to '%s'."), *TargetTagSource));
	}
	return Result;
}

TArray<FString> UGameplayTagsToolset::ListTagsInSource(const FString& TagSource)
{
	if (TagSource.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("TagSource cannot be empty."));
		return TArray<FString>();
	}

	UGameplayTagsManager& TagManager = UGameplayTagsManager::Get();
	const FName SourceName(*TagSource);

	const FGameplayTagSource* Source = TagManager.FindTagSource(SourceName);
	if (!Source)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Tag source '%s' does not exist."), *TagSource));
		return TArray<FString>();
	}

	TArray<FString> Result;
	if (Source->SourceTagList)
	{
		for (const FGameplayTagTableRow& Row : Source->SourceTagList->GameplayTagList)
		{
			Result.Add(Row.Tag.ToString());
		}
	}

	Result.Sort();
	return Result;
}

TArray<FString> UGameplayTagsToolset::FindReferencersByTag(const FString& TagName)
{
	if (TagName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Tag name cannot be empty."));
		return TArray<FString>();
	}

	const FGameplayTag Tag = UGameplayTagsManager::Get().RequestGameplayTag(FName(*TagName), false);
	if (!Tag.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Gameplay tag '%s' does not exist."), *TagName));
		return TArray<FString>();
	}

	const FAssetIdentifier TagIdentifier(FGameplayTag::StaticStruct(), Tag.GetTagName());

	IAssetRegistry& AssetRegistry = *IAssetRegistry::Get();
	TArray<FAssetIdentifier> Referencers;
	AssetRegistry.GetReferencers(TagIdentifier, Referencers,
		UE::AssetRegistry::EDependencyCategory::SearchableName);

	// Expand each referencer's package name to the full object path of every asset
	// in that package. FAssetIdentifier doesn't carry an asset name, so we have to
	// look up the asset data per referencer. Referencers whose packages aren't in
	// the registry are skipped — the canonical-form contract has no meaningful
	// bare-path fallback.
	TArray<FString> Result;
	Result.Reserve(Referencers.Num());
	for (const FAssetIdentifier& Id : Referencers)
	{
		TArray<FAssetData> Assets;
		AssetRegistry.GetAssetsByPackageName(Id.PackageName, Assets);
		for (const FAssetData& Asset : Assets)
		{
			Result.Add(Asset.GetSoftObjectPath().ToString());
		}
	}
	return Result;
}

TArray<FName> UGameplayTagsToolset::GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	if (Provider->IsRestricted())
	{
		// Each tag mutator rewrites a project tag-source INI, which is outside the content a restricted
		// host lets its user author. The reads stay available.
		return {
			GET_FUNCTION_NAME_CHECKED(UGameplayTagsToolset, AddTag),
			GET_FUNCTION_NAME_CHECKED(UGameplayTagsToolset, RemoveTag),
			GET_FUNCTION_NAME_CHECKED(UGameplayTagsToolset, RenameTag),
			GET_FUNCTION_NAME_CHECKED(UGameplayTagsToolset, MoveTags)
		};
	}

	return {};
}
