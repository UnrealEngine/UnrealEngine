// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagPickerUtils.h"

#include "AssetRegistry/AssetData.h"
#include "Containers/VersePath.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "Editor/EditorEngine.h"
#include "HAL/IConsoleManager.h"
#include "IVerseTagsModule.h"
#include "SolarisEditorUtils.h"
#include "Tag.h" // UVerseTagBase
#include "TagRegistrationHandler.h"
#include "VerseTagTypeInfo.h"

namespace UE::VerseTagsEditor::Private
{
#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	static bool GShowEpicInternalTags = false;
	static FAutoConsoleVariableRef CVarShowEpicInternalTags(
		TEXT("Verse.TagWidget.ShowEpicInternalTags"),
		GShowEpicInternalTags,
		TEXT("If true epic internal tags are shown in the tag widget UI.\n"),
		ECVF_Default);
#else
	static constexpr bool GShowEpicInternalTags = false;
#endif
}

namespace UE::VerseTagsEditor
{
	bool ShouldShowEpicInternalTags()
	{
		return FSolarisEditorUtils::ShouldShowEpicDeveloperModeForCurrentProject() || Private::GShowEpicInternalTags;
	}

	TArray<TSharedRef<FVerseTagNode>> GetSelectableRootTags(const FAssetReferenceFilterContext& Context)
	{
		TArray<TSharedRef<FVerseTagNode>> RootTags;

		UTagRegistrationHandler* TagRegistrationHandler = IVerseTagsModule::Get().GetTagRegistrationHandler();
		const TSharedPtr<IAssetReferenceFilter> AssetReferenceFilter = GEditor ? GEditor->MakeAssetReferenceFilter(Context) : nullptr;
		if (!TagRegistrationHandler || !AssetReferenceFilter.IsValid())
		{
			return RootTags;
		}

		const bool bShowEpicInternalTags = ShouldShowEpicInternalTags();
		for (const TSharedRef<FVerseTagNode>& RootTag : TagRegistrationHandler->GetRootTags())
		{
			const FVerseTagTypeInfo& Tag = RootTag->GetCompleteTag();
			if ((bShowEpicInternalTags || !Tag.IsEpicInternal())
				&& AssetReferenceFilter->PassesFilter(FAssetData(Tag.GetInternalType())))
			{
				RootTags.Add(RootTag);
			}
		}
		return RootTags;
	}

	TSharedPtr<FVerseTagNode> FindTagNodeByVersePath(TConstArrayView<TSharedRef<FVerseTagNode>> Roots, FStringView VersePath)
	{
		for (const TSharedRef<FVerseTagNode>& Node : Roots)
		{
			if (VersePath.Equals(Node->GetTagVersePath().ToString(), ESearchCase::CaseSensitive))
			{
				return Node;
			}
			if (TSharedPtr<FVerseTagNode> Found = FindTagNodeByVersePath(Node->GetChildTagNodes(), VersePath))
			{
				return Found;
			}
		}
		return nullptr;
	}

	void SortTagNodes(TArray<TSharedRef<FVerseTagNode>>& TagNodes)
	{
		TagNodes.Sort([](const TSharedRef<FVerseTagNode>& Left, const TSharedRef<FVerseTagNode>& Right)
		{
			const int32 DisplayNameOrder = Left->GetTagDisplayName().CompareToCaseIgnored(Right->GetTagDisplayName());
			if (DisplayNameOrder != 0)
			{
				return DisplayNameOrder < 0;
			}
			return Left->GetTagVersePath().Compare(Right->GetTagVersePath()) < 0;
		});
	}
}
