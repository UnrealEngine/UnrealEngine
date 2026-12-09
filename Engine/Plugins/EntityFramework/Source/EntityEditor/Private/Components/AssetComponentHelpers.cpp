// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/AssetComponentHelpers.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Component.h"
#include "ContentBrowserModule.h"
#include "EntityEditorModule.h"
#include "EntityTypeRegistry.h"
#include "IContentBrowserSingleton.h"
#include "Modules/ModuleManager.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "VerseClassTypeRegistry.h"
#include "VerseVM/VVMNames.h"

#define LOCTEXT_NAMESPACE "AssetComponentHelpers"

FTopLevelAssetPath FAssetComponentEditorUtilities::GetAssetPathFromComponentChildClass(const TSubclassOf<verse::component> InComponentClass) const
{
	return GetAssetPathFromComponent(CastChecked<verse::component>(InComponentClass->GetDefaultObject(false)));
}

FAssetComponentHelpers* FAssetComponentHelpers::Instance = nullptr;

void FAssetComponentHelpers::RegisterEditorUtilities(const TSubclassOf<verse::component> InComponentClass, TNotNull<const UClass*> InAssetClass, TSharedRef<IAssetComponentEditorUtilities> InEditorUtilities)
{
	if (ensureMsgf(
		GetDataForAssetClass(InAssetClass) == nullptr,
		TEXT("Asset classes can only be registered once.")))
	{
		const FTopLevelAssetPath AssetClassPath = InAssetClass->GetClassPathName();
		if (FAssetComponentData* ExistingAssetComponentData = GetMutableDataForAssetClassPath(AssetClassPath))
		{
			ExistingAssetComponentData->AssetClassPaths.Add(AssetClassPath);
		}
		else
		{
			FAssetComponentData& AssetComponentData = RegisteredAssetComponentData.AddDefaulted_GetRef();
			AssetComponentData.AssetComponentBaseClassPath = InComponentClass->GetClassPathName();
			AssetComponentData.AssetClassPaths.Add(AssetClassPath);
			AssetComponentData.EditorUtilities = InEditorUtilities;
		}
	}
}

void FAssetComponentHelpers::UnregisterEditorUtilities(const FTopLevelAssetPath& InComponentClassPath)
{
	RegisteredAssetComponentData.RemoveAll([&InComponentClassPath](const FAssetComponentData& AssetComponentData)
		{ return AssetComponentData.AssetComponentBaseClassPath == InComponentClassPath; });
}

void FAssetComponentHelpers::UnregisterEditorUtilities(const FTopLevelAssetPath& InComponentClassPath, const FTopLevelAssetPath& InAssetClassPath)
{
	for (int32 Index = RegisteredAssetComponentData.Num() - 1; Index >= 0; --Index)
	{
		FAssetComponentData& AssetComponentData = RegisteredAssetComponentData[Index];
		if (AssetComponentData.AssetComponentBaseClassPath == InComponentClassPath && AssetComponentData.AssetClassPaths.Remove(InAssetClassPath) > 0 && AssetComponentData.AssetClassPaths.IsEmpty())
		{
			RegisteredAssetComponentData.RemoveAt(Index);
		}
	}
}

TArray<FAssetComponentType> FAssetComponentHelpers::GetAssetComponentTypes()
{
	TArray<FAssetComponentType> Types;
	if (GbEnableAssetComponentSupport == 0)
	{
		return Types;
	}

	// A base class can be registered once per asset class, so registrations sharing one merge into a single entry.
	for (const FAssetComponentData& AssetComponentData : GetInstance().RegisteredAssetComponentData)
	{
		const TSubclassOf<verse::component> BaseClass = AssetComponentData.GetAssetComponentBaseClass();
		if (!BaseClass)
		{
			continue;
		}

		const FSoftClassPath BaseClassPath(BaseClass.Get());
		FAssetComponentType* Type = Types.FindByPredicate([&BaseClassPath](const FAssetComponentType& Existing) { return Existing.BaseComponentClass == BaseClassPath; });
		if (!Type)
		{
			Type = &Types.AddDefaulted_GetRef();
			Type->BaseComponentClass = BaseClassPath;
		}
		for (const UClass* AssetClass : AssetComponentData.GetAssetClasses())
		{
			Type->AssetClasses.AddUnique(FSoftClassPath(AssetClass));
		}
		Type->bIncludesAssetSubclasses |= AssetComponentData.EditorUtilities->SupportsAssetChildClasses();
		for (const UClass* ConvertibleAssetClass : AssetComponentData.EditorUtilities->GetConvertibleAssetClasses())
		{
			Type->ConvertibleAssetClasses.AddUnique(FSoftClassPath(ConvertibleAssetClass));
		}
	}
	return Types;
}

bool FAssetComponentHelpers::IsAssetComponentBaseClass(TNotNull<const UClass*> InClass)
{
	return GetInstance().GetDataForAssetComponentBaseClassPath(InClass->GetClassPathName()) != nullptr;
}

bool FAssetComponentHelpers::IsAssetComponentChildClass(const TSubclassOf<verse::component> InComponentClass)
{
	return IsAssetComponentBaseClass(InComponentClass) == false && GetAssetComponentBaseClass(InComponentClass) != nullptr;
}

bool FAssetComponentHelpers::IsAssetComponentAssetClass(TNotNull<const UClass*> InAssetClass)
{
	return GetInstance().GetDataForAssetClass(InAssetClass) != nullptr;
}

bool FAssetComponentHelpers::IsAssetComponentAssetClassPath(const FTopLevelAssetPath& InAssetClassPath)
{
	return GetInstance().GetDataForAssetClassPath(InAssetClassPath) != nullptr;
}

bool FAssetComponentHelpers::IsAssetComponent(TNotNull<const verse::component*> InComponent)
{
	return IsAssetComponentChildClass(InComponent->GetClass());
}

bool FAssetComponentHelpers::ShouldAssetComponentBaseClassShowThumbnail(const TSubclassOf<verse::component> InComponentClass)
{
	const FAssetComponentData* AssetComponentData = GetInstance().GetDataForAssetComponentBaseClass(InComponentClass);
	return AssetComponentData != nullptr && AssetComponentData->EditorUtilities->ShouldDisplayThumbnail();
}

UClass* FAssetComponentHelpers::GetAssetComponentBaseClass(const TSubclassOf<verse::component> InComponentClass)
{
	UClass* AssetComponentBaseClass = nullptr;
	UClass* ParentClass = InComponentClass->GetSuperClass();
	while (ParentClass != nullptr && AssetComponentBaseClass == nullptr)
	{
		if (IsAssetComponentBaseClass(ParentClass))
		{
			AssetComponentBaseClass = ParentClass;
		}
		else
		{
			ParentClass = ParentClass->GetSuperClass();
		}
	}
	return AssetComponentBaseClass;
}

UClass* FAssetComponentHelpers::GetAssetComponentBaseClass(TNotNull<const verse::component*> InComponent)
{
	return GetAssetComponentBaseClass(InComponent->GetClass());
}

TArray<UClass*> FAssetComponentHelpers::GetAssetClassesForAssetComponentBaseClass(const TSubclassOf<verse::component> InAssetComponentBaseClass)
{
	const FAssetComponentData* AssetComponentData = GetInstance().GetDataForAssetComponentBaseClass(InAssetComponentBaseClass);
	return AssetComponentData != nullptr ? AssetComponentData->GetAssetClasses() : TArray<UClass*>();
}

UClass* FAssetComponentHelpers::GetFirstAssetClassForAssetComponentBaseClass(const TSubclassOf<verse::component> InAssetComponentBaseClass)
{
	const FAssetComponentData* AssetComponentData = GetInstance().GetDataForAssetComponentBaseClass(InAssetComponentBaseClass);
	if (AssetComponentData != nullptr)
	{
		TArray<UClass*> Classes = AssetComponentData->GetAssetClasses();
		if (Classes.Num() > 0)
		{
			return Classes[0];
		}
	}
	return nullptr;
}

FName FAssetComponentHelpers::GetAssetPropertyNameFromAssetComponentBaseClass(const TSubclassOf<verse::component> InAssetComponentBaseClass)
{
	const FAssetComponentData* AssetComponentData = GetInstance().GetDataForAssetComponentBaseClass(InAssetComponentBaseClass);
	FName PropertyName = AssetComponentData != nullptr ? AssetComponentData->EditorUtilities->GetAssetPropertyName() : NAME_None;
	if (PropertyName != NAME_None)
	{
		return Verse::Names::VersePropToUEFName(*PropertyName.ToString());
	}
	return NAME_None;
}

TSubclassOf<verse::component> FAssetComponentHelpers::GetAssetComponentBaseClassForAssetClassPath(const FTopLevelAssetPath& InAssetClassPath)
{
	const FAssetComponentData* AssetComponentData = GetInstance().GetDataForAssetClassPath(InAssetClassPath);
	return AssetComponentData != nullptr ? AssetComponentData->GetAssetComponentBaseClass() : nullptr;
}

UClass* FAssetComponentHelpers::ResolveAssetComponentBaseClass(TNotNull<const verse::component*> InComponent)
{
	if (IsAssetComponentBaseClass(InComponent->GetClass()))
	{
		return InComponent->GetClass();
	}
	return GetAssetComponentBaseClass(InComponent);
}

FTopLevelAssetPath FAssetComponentHelpers::GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent)
{
	UClass* AssetComponentBaseClass = ResolveAssetComponentBaseClass(InComponent);
	if (AssetComponentBaseClass == nullptr)
	{
		return FTopLevelAssetPath();
	}

	const FAssetComponentData* AssetComponentData = GetInstance().GetDataForAssetComponentBaseClass(AssetComponentBaseClass);
	return AssetComponentData != nullptr ? AssetComponentData->EditorUtilities->GetAssetPathFromComponent(InComponent) : FTopLevelAssetPath();
}

UObject* FAssetComponentHelpers::GetAssetObjectFromComponent(TNotNull<const verse::component*> InComponent)
{
	UClass* AssetComponentBaseClass = ResolveAssetComponentBaseClass(InComponent);
	if (AssetComponentBaseClass == nullptr)
	{
		return nullptr;
	}

	const FAssetComponentData* AssetComponentData = GetInstance().GetDataForAssetComponentBaseClass(AssetComponentBaseClass);
	return AssetComponentData != nullptr ? AssetComponentData->EditorUtilities->GetAssetObjectFromComponent(InComponent) : nullptr;
}

TSubclassOf<verse::component> FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(const FAssetData& InAssetData)
{
	FTopLevelAssetPath AssetPath(InAssetData.PackageName, InAssetData.AssetName);
	TSubclassOf<verse::component> AssetComponentClass = GetInstance().GetAssetComponentChildClassForAssetPathFromCache(AssetPath);
	if (AssetComponentClass.Get() == nullptr)
	{
		AssetComponentClass = GetInstance().FindAndCacheAssetComponentChildClassForAssetData(InAssetData);
	}
	return AssetComponentClass;
}

TSubclassOf<verse::component> FAssetComponentHelpers::FindAssetComponentChildClassForAssetPath(const FTopLevelAssetPath& InAssetPath)
{
	TSubclassOf<verse::component> AssetComponentClass = GetInstance().GetAssetComponentChildClassForAssetPathFromCache(InAssetPath);
	if (AssetComponentClass.Get() == nullptr)
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		FSoftObjectPath AssetSoftObjectPath(InAssetPath);
		FAssetData AssetData = AssetRegistry.GetAssetByObjectPath(AssetSoftObjectPath);

		AssetComponentClass = GetInstance().FindAndCacheAssetComponentChildClassForAssetData(AssetData);
	}
	return AssetComponentClass;
}

TSubclassOf<verse::component> FAssetComponentHelpers::FindAssetComponentBaseClassForConvertibleAssets(TConstArrayView<FAssetData> InAssets)
{
	if (GbEnableAssetComponentSupport == 0)
	{
		return nullptr;
	}

	// Assets an asset component already handles directly (e.g. MetaSound sources, which derive from USoundWave) drop without conversion.
	if (Algo::AnyOf(InAssets, [](const FAssetData& InAsset) { return IsAssetComponentAssetClassPath(InAsset.AssetClassPath); }))
	{
		return nullptr;
	}

	const auto CanConvertAssets = [&InAssets](const FAssetComponentData& InAssetComponentData)
	{
		return InAssetComponentData.EditorUtilities->CanConvertDroppedAssets(InAssets);
	};

	const FAssetComponentData* const AssetComponentData = GetInstance().RegisteredAssetComponentData.FindByPredicate(CanConvertAssets);

	return AssetComponentData != nullptr ? AssetComponentData->GetAssetComponentBaseClass() : nullptr;
}

TArray<UClass*> FAssetComponentHelpers::GetConvertibleAssetClassesForAssetComponentBaseClass(TNotNull<const UClass*> InAssetComponentBaseClass)
{
	const FAssetComponentData* const AssetComponentData = GetInstance().GetDataForAssetComponentBaseClassPath(InAssetComponentBaseClass->GetClassPathName());

	return AssetComponentData != nullptr ? AssetComponentData->EditorUtilities->GetConvertibleAssetClasses() : TArray<UClass*>();
}

TArray<FAssetData> FAssetComponentHelpers::GetConvertibleAssetsFromContentBrowserSelection(TNotNull<const UClass*> InAssetComponentBaseClass)
{
	const TArray<UClass*> ConvertibleAssetClasses = GetConvertibleAssetClassesForAssetComponentBaseClass(InAssetComponentBaseClass);
	if (ConvertibleAssetClasses.IsEmpty())
	{
		return {};
	}

	TArray<FAssetData> SelectedAssets;
	FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().GetSelectedAssets(SelectedAssets);

	// Assets an asset component handles directly are added as components without conversion, so they don't count as conversion sources.
	SelectedAssets.RemoveAll([&ConvertibleAssetClasses](const FAssetData& InAsset)
	{
		const bool bConvertibleClass = Algo::AnyOf(ConvertibleAssetClasses, [&InAsset](const UClass* InConvertibleClass) { return InAsset.AssetClassPath == InConvertibleClass->GetClassPathName(); });

		return !bConvertibleClass || IsAssetComponentAssetClassPath(InAsset.AssetClassPath);
	});

	if (SelectedAssets.IsEmpty() || FindAssetComponentBaseClassForConvertibleAssets(SelectedAssets).Get() != InAssetComponentBaseClass)
	{
		return {};
	}

	return SelectedAssets;
}

void FAssetComponentHelpers::ConvertDroppedAssets(const TSubclassOf<verse::component> InAssetComponentBaseClass, TConstArrayView<FAssetData> InAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData& InConvertedAsset, TSubclassOf<verse::component> InAssetComponentClass)> InOnConverted)
{
	const FAssetComponentData* const AssetComponentData = GetInstance().GetDataForAssetComponentBaseClass(InAssetComponentBaseClass);
	if (AssetComponentData == nullptr)
	{
		return;
	}

	AssetComponentData->EditorUtilities->ConvertDroppedAssets(InAssets, InDefaultPackagePath, MakeClassResolvingOnConverted(InAssetComponentBaseClass, MoveTemp(InOnConverted)));
}

void FAssetComponentHelpers::ConvertPickedAssets(const TSubclassOf<verse::component> InAssetComponentBaseClass, TFunction<TArray<FAssetData>()> InPickAssets, const FString& InDefaultPackagePath, TFunction<void(const FAssetData& InConvertedAsset, TSubclassOf<verse::component> InAssetComponentClass)> InOnConverted)
{
	const FAssetComponentData* const AssetComponentData = GetInstance().GetDataForAssetComponentBaseClass(InAssetComponentBaseClass);
	if (AssetComponentData == nullptr)
	{
		return;
	}

	AssetComponentData->EditorUtilities->ConvertPickedAssets(MoveTemp(InPickAssets), InDefaultPackagePath, MakeClassResolvingOnConverted(InAssetComponentBaseClass, MoveTemp(InOnConverted)));
}

TFunction<void(const FAssetData&)> FAssetComponentHelpers::MakeClassResolvingOnConverted(const TSubclassOf<verse::component> InAssetComponentBaseClass, TFunction<void(const FAssetData& InConvertedAsset, TSubclassOf<verse::component> InAssetComponentClass)> InOnConverted)
{
	return [InAssetComponentBaseClass, OnConverted = MoveTemp(InOnConverted)](const FAssetData& InConvertedAsset)
	{
		const TSubclassOf<verse::component> AssetComponentClass = FindAssetComponentChildClassForAssetData(InConvertedAsset);
		if (AssetComponentClass.Get() != nullptr)
		{
			OnConverted(InConvertedAsset, AssetComponentClass);

			return;
		}

		// A conversion that rebuilt Verse leaves the generated component class unlisted until FVerseClassTypeRegistry rebuilds its list, which it
		// does after every completed build, so the next list-changed broadcast either contains the class or the class was never generated.
		const TSharedRef<FDelegateHandle> SubscriptionHandle = MakeShared<FDelegateHandle>();
		*SubscriptionHandle = FEntityComponentTypeRegistry::Get().GetOnVerseClassTypeListChanged().AddLambda([InAssetComponentBaseClass, OnConverted, InConvertedAsset, SubscriptionHandle]()
		{
			// Remove() unbinds this lambda and destroys its captures immediately, so everything used afterwards is copied to locals first.
			const FAssetData ConvertedAsset = InConvertedAsset;
			const TSubclassOf<verse::component> AssetComponentBaseClass = InAssetComponentBaseClass;
			const TFunction<void(const FAssetData&, TSubclassOf<verse::component>)> OnConvertedCopy = OnConverted;

			FEntityComponentTypeRegistry::Get().GetOnVerseClassTypeListChanged().Remove(*SubscriptionHandle);

			const TSubclassOf<verse::component> RefreshedAssetComponentClass = FindAssetComponentChildClassForAssetData(ConvertedAsset);
			if (RefreshedAssetComponentClass.Get() == nullptr)
			{
				const FText ComponentName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass);
				UE::SceneGraphEditorUIUtil::ShowFailureNotification(FText::Format(LOCTEXT("ConvertedAssetComponentClassMissing", "No {1} class was generated for '{0}'. Build Verse Code, then add '{0}' as a {1}."), FText::FromName(ConvertedAsset.AssetName), ComponentName));
			}
			else
			{
				OnConvertedCopy(ConvertedAsset, RefreshedAssetComponentClass);
			}
		});
	};
}

TSubclassOf<verse::component> FAssetComponentHelpers::GetAssetComponentChildClassForAssetPathFromCache(const FTopLevelAssetPath& InAssetPath) const
{
	TSubclassOf<verse::component> AssetComponentClass;
	FTopLevelAssetPath* CachedComponentClassPath = AssetPathToClassPathCache.Find(InAssetPath);
	if (CachedComponentClassPath != nullptr)
	{
		AssetComponentClass = FindObject<UClass>(*CachedComponentClassPath);
	}
	return AssetComponentClass;
}

TSubclassOf<verse::component> FAssetComponentHelpers::FindAndCacheAssetComponentChildClassForAssetData(const FAssetData& InAssetData) const
{
	FAssetData ResolvedAssetData;
	if (InAssetData.IsValid() && InAssetData.IsRedirector())
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();
		FSoftObjectPath AssetSoftObjectPath(FTopLevelAssetPath(InAssetData.PackageName, InAssetData.AssetName));
		ResolvedAssetData = AssetRegistry.GetAssetByObjectPath(AssetRegistry.GetRedirectedObjectPath(AssetSoftObjectPath));
	}
	else
	{
		ResolvedAssetData = InAssetData;
	}

	if (ResolvedAssetData.IsValid() == false)
	{
		return TSubclassOf<verse::component>();
	}

	FTopLevelAssetPath AssetPath(ResolvedAssetData.PackageName, ResolvedAssetData.AssetName);

	TSubclassOf<verse::component> AssetComponentClass;
	const FAssetComponentData* AssetComponentData = GetDataForAssetClassPath(ResolvedAssetData.AssetClassPath);
	const UClass* AssetComponentBaseClass = AssetComponentData != nullptr ? *AssetComponentData->GetAssetComponentBaseClass() : nullptr;
	if (AssetComponentData != nullptr && AssetComponentBaseClass != nullptr)
	{
		for (const FVerseClassTypeEntry& VerseClassEntry : GetVerseClassList())
		{
			UClass* VerseClass = VerseClassEntry.VerseClass.Get();
			if (VerseClass != nullptr && VerseClass != AssetComponentBaseClass && VerseClass->IsChildOf(AssetComponentBaseClass))
			{
				FTopLevelAssetPath AssetPathFromComponent = AssetComponentData->EditorUtilities->GetAssetPathFromComponentChildClass(VerseClass);
				if (AssetPathFromComponent == AssetPath)
				{
					AssetComponentClass = VerseClass;
					break;
				}
			}
		}
	}

	AssetPathToClassPathCache.Add(AssetPath, AssetComponentClass.Get() != nullptr ? AssetComponentClass->GetClassPathName() : FTopLevelAssetPath());
	return AssetComponentClass;
}

FAssetComponentHelpers& FAssetComponentHelpers::GetInstance()
{
	if (Instance == nullptr)
	{
		FEntityEditorModule& EntityEditorModule = FModuleManager::LoadModuleChecked<FEntityEditorModule>("EntityEditor");
		Instance = &EntityEditorModule.GetAssetComponentHelpers();
	}
	return *Instance;
}

const FAssetComponentHelpers::FAssetComponentData* FAssetComponentHelpers::GetDataForAssetComponentBaseClass(const TSubclassOf<verse::component> AssetComponentBaseClass) const
{
	if (GbEnableAssetComponentSupport == 0)
	{
		return nullptr;
	}
	return GetDataForAssetComponentBaseClassPath(AssetComponentBaseClass ? AssetComponentBaseClass->GetClassPathName() : FTopLevelAssetPath());
}

const FAssetComponentHelpers::FAssetComponentData* FAssetComponentHelpers::GetDataForAssetComponentBaseClassPath(const FTopLevelAssetPath& AssetComponentBaseClassPath) const
{
	if (GbEnableAssetComponentSupport == 0)
	{
		return nullptr;
	}
	return RegisteredAssetComponentData.FindByPredicate([&AssetComponentBaseClassPath]
		(const FAssetComponentData& AssetComponentData) { return AssetComponentData.AssetComponentBaseClassPath == AssetComponentBaseClassPath; });
}

const FAssetComponentHelpers::FAssetComponentData* FAssetComponentHelpers::GetDataForAssetClass(TNotNull<const UClass*> AssetClass) const
{
	if (GbEnableAssetComponentSupport == 0)
	{
		return nullptr;
	}
	return GetDataForAssetClassPath(AssetClass->GetClassPathName());
}

const FAssetComponentHelpers::FAssetComponentData* FAssetComponentHelpers::GetDataForAssetClassPath(const FTopLevelAssetPath& AssetClassPath) const
{
	if (GbEnableAssetComponentSupport == 0)
	{
		return nullptr;
	}
	return RegisteredAssetComponentData.FindByPredicate(
		[&AssetClassPath](const FAssetComponentData& AssetComponentData)
		{
			return AssetComponentData.AssetClassPaths.Contains(AssetClassPath) || (AssetComponentData.EditorUtilities->SupportsAssetChildClasses() && AssetComponentData.IsAssetChildClass(AssetClassPath));
		});
}

FAssetComponentHelpers::FAssetComponentData* FAssetComponentHelpers::GetMutableDataForAssetClassPath(const FTopLevelAssetPath& AssetClassPath)
{
	if (GbEnableAssetComponentSupport == 0)
	{
		return nullptr;
	}
	return RegisteredAssetComponentData.FindByPredicate(
		[&AssetClassPath](const FAssetComponentData& AssetComponentData)
		{
			return AssetComponentData.AssetClassPaths.Contains(AssetClassPath) || (AssetComponentData.EditorUtilities->SupportsAssetChildClasses() && AssetComponentData.IsAssetChildClass(AssetClassPath));
		});
}

const TArray<FVerseClassTypeEntry>& FAssetComponentHelpers::GetVerseClassList() const
{
	if (VerseClassListCache == nullptr)
	{
		FEntityComponentTypeRegistry::Get().SubscribeToVerseClassList(VerseClassListCache).AddSP(this, &FAssetComponentHelpers::VerseClassListChanged);
	}
	return *VerseClassListCache;
}

void FAssetComponentHelpers::VerseClassListChanged() const
{
	AssetPathToClassPathCache.Empty();
}

TSubclassOf<verse::component> FAssetComponentHelpers::FAssetComponentData::GetAssetComponentBaseClass() const
{
	return FindObject<UClass>(AssetComponentBaseClassPath);
}

TArray<UClass*> FAssetComponentHelpers::FAssetComponentData::GetAssetClasses() const
{
	TArray<UClass*> Classes;
	for (const FTopLevelAssetPath& AssetClassPath : AssetClassPaths)
	{
		if (UClass* Class = FindObject<UClass>(AssetClassPath))
		{
			Classes.Add(Class);
		}
	}
	return Classes;
}

bool FAssetComponentHelpers::FAssetComponentData::IsAssetChildClass(const FTopLevelAssetPath& InAssetPath) const
{
	const UClass* CandidateChildClass = FindObject<UClass>(InAssetPath);
	for (const UClass* AssetClass : GetAssetClasses())
	{
		if (AssetClass && CandidateChildClass && CandidateChildClass->IsChildOf(AssetClass))
		{
			return true;
		}
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
