// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorAssetInfoProvider.h"

#if UE_INSIGHTS_WITH_EDITOR_ASSET_INFO

#include "Styling/SlateIconFinder.h"

// CoreUObject
#include "AssetRegistry/AssetData.h"
#include "UObject/UObjectGlobals.h"

// AssetDefinition
#include "Misc/AssetCategoryPath.h"
#include "AssetDefinitionRegistry.h"

// AssetRegistry
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"

// ContentBrowser
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"

// Editor
#include "UnrealEdGlobals.h"
#include "Editor/EditorEngine.h"
#include "Editor/UnrealEdEngine.h"
extern UNREALED_API class UEditorEngine* GEditor;

// TraceInsights

#include "Insights/ObjectProfiler/Common/ObjectToActorResolver.h"
#include "Insights/ObjectProfiler/ViewModels/AssetInfoNode.h"
#include "Insights/ObjectProfiler/ViewModels/ObjectNode.h"

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
// FEditorAssetInfoCategory
////////////////////////////////////////////////////////////////////////////////////////////////////

FEditorAssetInfoProvider::FEditorAssetInfoCategory::FEditorAssetInfoCategory()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText FEditorAssetInfoProvider::FEditorAssetInfoCategory::GetDisplayName() const
{
	if (Def)
	{
		return Def->GetAssetDisplayName();
	}
	return FText::GetEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FLinearColor FEditorAssetInfoProvider::FEditorAssetInfoCategory::GetColor() const
{
	if (Def)
	{
		return Def->GetAssetColor();
	}
	return FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FSlateBrush* FEditorAssetInfoProvider::FEditorAssetInfoCategory::GetIcon() const
{
	if (Def)
	{
		if (const UClass* Class = FindFirstObject<UClass>(ClassName.ToString()))
		{
			return FSlateIconFinder::FindIconBrushForClass(Class);
		}
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// FEditorAssetInfoProvider
////////////////////////////////////////////////////////////////////////////////////////////////////

FEditorAssetInfoProvider::FEditorAssetInfoProvider()
	: AssetRegistryModule(FModuleManager::Get().LoadModuleChecked<FAssetRegistryModule>("AssetRegistry"))
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FEditorAssetInfoProvider::~FEditorAssetInfoProvider()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const IAssetInfoCategory& FEditorAssetInfoProvider::GetClassCategory(FName InClassName) const
{
	const FEditorAssetInfoCategory* FoundCategory = Categories.Find(InClassName);
	if (FoundCategory)
	{
		return *FoundCategory;
	}

	//if (const UClass* Class = FindObject<UClass>(nullptr, InClassName.ToString()))
	if (const UClass* Class = FindFirstObject<UClass>(InClassName.ToString()))
	{
		if (const UAssetDefinition* Def = UAssetDefinitionRegistry::Get()->GetAssetDefinitionForClass(Class))
		{
			//TConstArrayView<FAssetCategoryPath> CategoryPaths = Def->GetAssetCategories();
			//if (CategoryPaths.Num() > 0)
			//{
				FEditorAssetInfoCategory Category;
				Category.ClassName = InClassName;
				Category.Def = Def;

				// TBD: Use category path (with sub-categories)...
				//Category.Path = CategoryPaths[0]; // TBD: ???
				//Category.DisplayName = CategoryPaths[0].GetCategoryText();

				// TBD: Maybe we should cache these:
				//Category.DisplayName = Def->GetAssetDisplayName()
				//Category.Color = Def->GetAssetColor();
				//Category.Icon = FSlateIconFinder::FindIconBrushForClass(Class);

				return Categories.Add(InClassName, Category);
			//}
		}
	}
	return DefaultCategory;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const IAssetInfoCategory& FEditorAssetInfoProvider::GetObjectCategory(const FName InClassName, const TCHAR* InObjectName, const TCHAR* InObjectPath) const
{
	return GetClassCategory(InClassName);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText FEditorAssetInfoProvider::GetDisplayName(const FAssetData& InAssetData, const FName InClassName) const
{
	return GetClassCategory(InClassName).GetDisplayName();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FLinearColor FEditorAssetInfoProvider::GetColor(const FAssetData& InAssetData, const FName InClassName) const
{
	return GetClassCategory(InClassName).GetColor();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FSlateBrush* FEditorAssetInfoProvider::GetIcon(const FAssetData& InAssetData, const FName InClassName) const
{
	const FEditorAssetInfoCategory& Category = static_cast<const FEditorAssetInfoCategory&>(GetClassCategory(InClassName));
	if (Category.Def)
	{
		return Category.Def->GetIconBrush(InAssetData, InClassName);
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FSlateBrush* FEditorAssetInfoProvider::GetThumbnail(const FAssetData& InAssetData, const FName InClassName) const
{
	const FEditorAssetInfoCategory& Category = static_cast<const FEditorAssetInfoCategory&>(GetClassCategory(InClassName));

	const FSlateBrush* Brush = nullptr;

	if (Category.Def)
	{
		// Try getting the thumbnail brush unique for the given asset data.
		Brush = Category.Def->GetThumbnailBrush(InAssetData, InClassName);
		if (!Brush)
		{
			const FName AssetClassName = InAssetData.AssetClassPath.GetAssetName();
			if (AssetClassName != InClassName)
			{
				Brush = Category.Def->GetThumbnailBrush(InAssetData, AssetClassName);
			}
		}

		if (!Brush)
		{
			// Get the class thumbnail brush.
			Brush = FSlateIconFinder::FindIconBrushForClass(Category.Def->GetClass());
		}
	}

	if (!Brush)
	{
		// Get the class thumbnail brush.
		if (const UClass* Class = FindFirstObject<UClass>(InClassName.ToString()))
		{
			Brush = FSlateIconFinder::FindIconBrushForClass(Class);
		}
	}

	return Brush;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FEditorAssetInfoProvider::GetAssetData(const FObjectNode& InObjectNode, FAssetData& OutAsset) const
{
	FString Path;

	auto Package = InObjectNode.GetPackage();
	if (Package)
	{
		Path = Package->GetObjectPath();
		Path += ".";
		Path += InObjectNode.GetObjectName();
	}
	else
	{
		Path = InObjectNode.GetObjectPath();
	}

	auto Outer = InObjectNode.GetOuter();
	bool Result = false;
	do
	{
		FSoftObjectPath SoftObjectPath(Path);

		OutAsset = AssetRegistryModule.Get().GetAssetByObjectPath(SoftObjectPath, false, false);
		if (OutAsset.IsValid())
		{
			return true;
		}
		if (Outer.IsValid())
		{
			auto PackageOuter = Outer->GetPackage();
			if (PackageOuter)
			{
				Path = PackageOuter->GetObjectPath();
			}
			else
			{
				Path = Outer->GetObjectPath();
			}
			Outer = Outer->GetOuter();
		}
		else
		{
			break;
		}
	}
	while (!OutAsset.IsValid());

	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FEditorAssetInfoProvider::FindMatchedAsset(const TArray<FTableTreeNodePtr>& InSelectedNodes, FAssetData& OutAsset) const
{
	for (const FTableTreeNodePtr& SelectedNode : InSelectedNodes)
	{
		if (SelectedNode->Is<FObjectNode>())
		{
			const FObjectNode& ObjectNode = SelectedNode->As<FObjectNode>();
			if (GetAssetData(ObjectNode, OutAsset))
			{
				return true;
			}
		}
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

#if 0
bool FEditorAssetInfoProvider::GetActors(const FAssetData& InAssetData, TArray<FSoftObjectPath>& OutActors) const
{
	TArray<FName> Names;
	Names.Add(InAssetData.PackageName);

	FBuildPackageDependencyMapBuilder Builder(GEditor->GetEditorWorldContext().World(), Names);

	auto Map = Builder.Execute();
	for (auto& Entry : Map)
	{
		for (auto& Actor : Entry.Value)
		{
			OutActors.Add(Actor.Path);
		}
	}

	return !OutActors.IsEmpty();
}
#endif

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FEditorAssetInfoProvider::BrowseToAsset(const FAssetInfoNode& InAssetInfo) const
{
	if (InAssetInfo.AssetData.IsValid())
	{
		if (FContentBrowserModule* ContentBrowserModule = FModuleManager::GetModulePtr<FContentBrowserModule>("ContentBrowser"))
		{
			ContentBrowserModule->Get().SyncBrowserToAssets({ InAssetInfo.AssetData });
			return true;
		}
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FEditorAssetInfoProvider::BrowseToActor(const FAssetInfoNode& InAssetInfo) const
{
	if (InAssetInfo.Actor.Path.IsValid())
	{
		UObject* Obj = InAssetInfo.Actor.Path.ResolveObject();
		if (!Obj)
		{
			Obj = InAssetInfo.Actor.Path.TryLoad();
		}
		if (AActor* AsActor = Cast<AActor>(Obj))
		{
			GEditor->SelectNone(false, true);
			GEditor->SelectActor(AsActor, /*InSelected=*/true, /*bNotify=*/false, /*bSelectEvenIfHidden=*/true);
			GEditor->NoteSelectionChange();
			GEditor->MoveViewportCamerasToActor(*AsActor, false);
			GUnrealEd->ShowActorProperties();
			GUnrealEd->UpdateFloatingPropertyWindows();
			return true;
		}
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TMap<FName, TSet<FActorInfo>> FEditorAssetInfoProvider::MatchNamesToActors(const TArray<FName>& PackageNames) const
{
	TMap<FName, TSet<FActorInfo>> ActorMap;
	FBuildPackageDependencyMapBuilder Builder(GEditor->GetEditorWorldContext().World(), PackageNames);
	return Builder.Execute();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#endif // UE_INSIGHTS_WITH_EDITOR_ASSET_INFO
