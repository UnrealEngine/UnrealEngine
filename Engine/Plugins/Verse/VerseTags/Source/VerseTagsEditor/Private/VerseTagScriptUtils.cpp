// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagScriptUtils.h"

#include "Containers/VersePath.h"
#include "Editor/EditorEngine.h" // FAssetReferenceFilterContext
#include "IVerseTagsModule.h"
#include "Kismet/KismetSystemLibrary.h"
#include "TagRegistrationHandler.h"
#include "VerseTagPickerUtils.h"
#include "VerseTagTypeInfo.h"

namespace UE::VerseTagsEditor::Script
{
	UTagRegistrationHandler* GetTagRegistrationHandler()
	{
		UTagRegistrationHandler* TagRegistrationHandler = IVerseTagsModule::Get().GetTagRegistrationHandler();
		if (!TagRegistrationHandler)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The Verse tag registry is unavailable."));
		}
		return TagRegistrationHandler;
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

	TSharedPtr<FVerseTagNode> FindRegisteredTag(UTagRegistrationHandler& TagRegistrationHandler, const FString& VersePath)
	{
		TSharedPtr<FVerseTagNode> TagNode = FindTagNodeByVersePath(TagRegistrationHandler.GetRootTags(), VersePath);
		if (!TagNode.IsValid())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a registered Verse tag. VerseTagsEditorSubsystem.ListTags returns the available tags."), *VersePath));
		}
		return TagNode;
	}

	TSharedPtr<FVerseTagNode> FindSelectableTag(TConstArrayView<TSharedRef<FVerseTagNode>> SelectableRootTags,
		const FString& VersePath, const FString& Scope, bool bRequireInstantiable)
	{
		if (SelectableRootTags.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No Verse tags are available. Verse tags are classes defined in "
				"Verse code; new ones appear on the next editor tick after a Verse build."));
			return nullptr;
		}

		TSharedPtr<FVerseTagNode> TagNode = FindTagNodeByVersePath(SelectableRootTags, VersePath);
		if (!TagNode.IsValid())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a Verse tag available %s. VerseTagsEditorSubsystem.ListTags returns the available tags."),
				*VersePath, *Scope));
			return nullptr;
		}
		if (bRequireInstantiable && !TagNode->GetCompleteTag().IsInstantiable())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is abstract or not castable; use its descendant castable tags instead."), *VersePath));
			return nullptr;
		}
		return TagNode;
	}

	bool RequireUncheckableTag(TConstArrayView<TSharedRef<FVerseTagNode>> SelectableRootTags, const FVerseTagNode& TagNode,
		const FString& Owner)
	{
		const FString VersePath = TagNode.GetTagVersePath().ToString();
		if (!TagNode.GetCompleteTag().IsInstantiable())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' cannot be instantiated (it is abstract or parametric) and %s only has it through its descendant tags; remove those instead."), *VersePath, *Owner));
			return false;
		}
		return FindSelectableTag(SelectableRootTags, VersePath, FString::Printf(TEXT("to %s"), *Owner), /*bRequireInstantiable=*/ false).IsValid();
	}
}
