// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetCustomizationBase.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Assets/AssetTypes.h"
#include "Assets/VerseMaterialReflection.h"
#include "Containers/UnrealString.h"
#include "DetailBuilderTypes.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorClipboard.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Widgets/Text/STextBlock.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectHash.h"

#define LOCTEXT_NAMESPACE "VerseAssetCustomizationBase"

namespace VerseAssetCustomizationBasePrivate
{
	static int32 GShowVerseAssetParamsInline = 0;
	static FAutoConsoleVariableRef CVarShowVerseAssetParamsInline(
		TEXT("Verse.UI.ShowVerseAssetParamsInline"),
		GShowVerseAssetParamsInline,
		TEXT("Show verse asset parameters inline in editor details panel\n")
		TEXT("0 - Disabled\n")
		TEXT("1 - Enabled for approved types\n")
		TEXT("2 - Enabled")
	);

	static bool GShowVerseAssetAccessorParamsInline = true;
	static FAutoConsoleVariableRef CVarShowVerseAssetAccessorParamsInline(
		TEXT("Verse.UI.ShowVerseAssetAccessorParamsInline"),
		GShowVerseAssetAccessorParamsInline,
		TEXT("Show inline rows for getter/setter (accessor) backed verse asset parameters in the editor details panel")
	);

	static bool ShowVerseAssetParamsInline(const TSharedRef<IPropertyHandle>& PropertyHandle)
	{
		if (GShowVerseAssetParamsInline == 2)
		{
			return true;
		}
		else if (GShowVerseAssetParamsInline == 1)
		{
			FProperty* Property = PropertyHandle->GetProperty();
			if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
			{
				Property = OptionalProperty->GetValueProperty();
			}

			if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
			{
				if (ObjectProperty->PropertyClass && ObjectProperty->PropertyClass->IsChildOf<verse::material>())
				{
					return true;
				}
			}
		}
		return false;
	}

	// Getter/setter reflection generates no FProperty for the public accessor var (its @editable is dropped by codegen); the only FProperty per param
	// is the non-editable backing var. Synthesize rows for those so the params still inline, labeled with the public name.
	static void AddAccessorBackedParamRows(const TSharedRef<IPropertyHandle>& PropertyHandle, IDetailChildrenBuilder& ChildBuilder)
	{
		TArray<void*> RawData;
		PropertyHandle->AccessRawData(RawData);

		TArray<UObject*> AssetInstances;
		AssetInstances.Reserve(RawData.Num());
		for (void* Data : RawData)
		{
			verse::asset** AssetPtrRawData = static_cast<verse::asset**>(Data);
			if (AssetPtrRawData && *AssetPtrRawData)
			{
				AssetInstances.Add(*AssetPtrRawData);
			}
		}

		if (AssetInstances.IsEmpty() || AssetInstances.Num() != RawData.Num())
		{
			return;
		}

		// Ensure same class for multi-selection.
		const UClass* CommonClass = AssetInstances[0]->GetClass();
		// Material rows go under a "Material Parameters" category header.
		bool bUseMaterialGroup = CommonClass->IsChildOf<verse::material>();
		for (const UObject* Instance : AssetInstances)
		{
			bUseMaterialGroup &= Instance->GetClass() == CommonClass;
		}
		IDetailGroup* MaterialGroup = nullptr;
		const FAddPropertyParams RowParams = FAddPropertyParams().ForceShowProperty();

		for (TFieldIterator<FProperty> It(CommonClass); It; ++It)
		{
			const FProperty* Property = *It;
			if (Property->HasAnyPropertyFlags(CPF_Edit) || Property->IsA<FObjectPropertyBase>())
			{
				continue;
			}

			const FName PublicName = verse::MaterialReflection::GetAccessorStoragePublicName(Property);
			if (PublicName.IsNone())
			{
				continue;
			}

			if (bUseMaterialGroup && !MaterialGroup)
			{
				MaterialGroup = &ChildBuilder.AddGroup("MaterialParameters", LOCTEXT("MaterialParametersCategory", "Material Parameters"), /*bStartExpanded*/ true);
				MaterialGroup->SetDisplayMode(EDetailGroupDisplayMode::Category);
			}

			IDetailPropertyRow* Row = MaterialGroup ? &MaterialGroup->AddExternalObjectProperty(AssetInstances, Property->GetFName(), EPropertyLocation::Default, RowParams)
													: ChildBuilder.AddExternalObjectProperty(AssetInstances, Property->GetFName(), RowParams);
			if (Row)
			{
				Row->DisplayName(FText::FromName(PublicName));
			}
		}
	}

	static bool TryParsePickedAsset(const FAssetData& AssetData,
									const TArray<TObjectKey<UClass>>& VerseAssetBaseClasses,
									const TMap<FString, TObjectKey<UClass>>& AssetPathToVerseClassMap,
									UClass*& OutVerseAssetPtrClass)
	{
		// We need to check the class of the selected asset and all its base classes against the accepted Verse types
		const TObjectKey<UClass>* FoundAssetClass = AssetPathToVerseClassMap.Find(AssetData.GetSoftObjectPath().ToString());

		// If there's a subclass of our asset type which matches the selected AssetData's path create an instance of that subclass
		// Otherwise check for our base class types
		OutVerseAssetPtrClass = nullptr;
		if (FoundAssetClass)
		{
			OutVerseAssetPtrClass = FoundAssetClass->ResolveObjectPtr();
		}
		else
		{
			for (const TObjectKey<UClass>& ClassKey : VerseAssetBaseClasses)
			{
				if (UClass* VerseAssetBaseClass = ClassKey.ResolveObjectPtr())
				{
					verse::asset* AssetClassCDO = VerseAssetBaseClass->GetDefaultObject<verse::asset>();
					if (AssetClassCDO->IsAssetDataSupported(AssetData))
					{
						OutVerseAssetPtrClass = VerseAssetBaseClass;
						break;
					}
				}
			}
		}

		return OutVerseAssetPtrClass != nullptr;
	}

	static FSoftObjectPath ConvertFilePathToAssetPath(const FString& FilePath)
	{
		FString PackagePath;
		if (FPackageName::TryConvertFilenameToLongPackageName(FilePath, PackagePath))
		{
			FString AssetName = FPackageName::GetLongPackageAssetName(PackagePath);
			return FSoftObjectPath::ConstructFromAssetPath(FTopLevelAssetPath(FName(PackagePath), FName(AssetName)));
		}

		return {};
	}

	static FSoftObjectPath ConvertPackagePathToAssetPath(const FSoftObjectPath& PackageOnlyPath)
	{
		FName AssetName = FPackageName::GetShortFName(PackageOnlyPath.GetLongPackageFName());
		return FSoftObjectPath::ConstructFromAssetPath(FTopLevelAssetPath(PackageOnlyPath.GetLongPackageFName(), AssetName));
	}

	static bool TryExtractAssetData(const FString& AssetText, FAssetData& OutAssetData)
	{
		FSoftObjectPath AssetPath(AssetText);
		if (AssetPath.GetAssetFName() == NAME_None)
		{
			if (AssetPath.GetLongPackageFName() == NAME_None)
			{
				AssetPath = ConvertFilePathToAssetPath(AssetText);
			}
			else
			{
				AssetPath = ConvertPackagePathToAssetPath(AssetPath);
			}
		}

		if (AssetPath.GetAssetFName() == NAME_None)
		{
			return false;
		}

		OutAssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(AssetPath);
		return OutAssetData.IsValid();
	}

	/**
	 * Reads the asset path off the verse::asset wrapper, bypassing the AssetForEditor child handle.
	 *
	 * @return The shared path, or an empty string when the property holds no asset
	 */
	static FString GetAssetPathFromRawData(const TSharedPtr<IPropertyHandle>& Handle)
	{
		if (!Handle.IsValid() || !Handle->IsValidHandle())
		{
			return FString();
		}

		TArray<void*> RawData;
		Handle->AccessRawData(RawData);
		if (RawData.IsEmpty())
		{
			return FString();
		}
		
		FString AssetPath;
		bool bWasSet = false;
		// Handle multiselection
		for (void* Data : RawData)
		{
			verse::asset** AssetPtrRawData = static_cast<verse::asset**>(Data);
			verse::asset* AssetPtr = AssetPtrRawData ? *AssetPtrRawData : nullptr;
			if (!AssetPtr)
			{
				return FString();
			}
			if (!bWasSet)
			{
				AssetPath = AssetPtr->GetSoftObjectPtr().ToString();
				bWasSet = true;
			}
			else if (AssetPath != AssetPtr->GetSoftObjectPtr().ToString())
			{
				return FString();
			}
		}

		return AssetPath;
	}
} // namespace VerseAssetCustomizationBasePrivate

void VerseAssetCustomizationUtils::ExpandVerseAssetBaseClasses(const TArray<TObjectKey<UClass>>& BaseClasses, TArray<UClass*>& OutAllClasses)
{
	for (const TObjectKey<UClass>& ClassKey : BaseClasses)
	{
		if (UClass* BaseClass = ClassKey.ResolveObjectPtr())
		{
			GetDerivedClasses(BaseClass, OutAllClasses);
			OutAllClasses.Add(BaseClass);
		}
	}
}

void FVerseAssetCustomizationBase::CustomizeHeader(const TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	PropertyHandle = InPropertyHandle;
	AssetPropertyHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(UVerseAssetPtr, AssetForEditor), true);

	bHasCachedClipboardResult = false;

	// Mark this property as handled or we will recurse into it via CustomizeChildren
	if (AssetPropertyHandle.IsValid())
	{
		AssetPropertyHandle->MarkHiddenByCustomization();
	}

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	FProperty* Property = PropertyHandle->GetProperty();
	if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
	{
		Property = OptionalProperty->GetValueProperty();
	}

	FObjectProperty* ObjectProperty = CastFieldChecked<FObjectProperty>(Property);
	TArray<UClass*> VerseAssetClasses;
	VerseAssetBaseClasses.Reset();
	GetSupportedVerseAssetClasses(ObjectProperty, RawData, VerseAssetBaseClasses, VerseAssetClasses);

	TSet<TObjectKey<const UClass>> NativeAssetClasses;
	NativeAssetClasses.Reserve(VerseAssetClasses.Num());

	// One representative verse asset class per native asset class, consulted by the picker filter below.
	// Verse types sharing a native class must implement identical IsAssetDataSupported checks (e.g. sound and sound_wave), since the representative is order-dependent.
	TArray<TObjectKey<const UClass>> FilterVerseAssetClasses;

	// Build a mapping between all subclasses of our asset base class and their owned asset path
	// TODO: Replace with a verse side util that takes an asset path and returns a verse type if possible
	AssetPathToVerseClassMap.Reset();

	for (UClass* VerseAssetClass : VerseAssetClasses)
	{
		verse::asset* AssetClassCDO = VerseAssetClass->GetDefaultObject<verse::asset>();

		// Even if we don't find an asset for this subclass we should store it for filtering against native classes
		bool bNativeClassAlreadyInSet = false;

		const UClass* NativeAssetClass = AssetClassCDO->GetAssetClass();
		NativeAssetClasses.Add(NativeAssetClass, &bNativeClassAlreadyInSet);

		if (!bNativeClassAlreadyInSet)
		{
			FilterVerseAssetClasses.Add(VerseAssetClass);
		}

		FString AssetPath;
		// Workaround for current material behavior not syncing MaterialPath with the lower level verse::asset::AssetForEditor at time of init
		if (verse::material* MaterialClassCDO = Cast<verse::material>(AssetClassCDO))
		{
			AssetPath = VerseStringToFString(MaterialClassCDO->MaterialPath.Get());
		}
		else
		{
			AssetPath = AssetClassCDO->GetSoftObjectPtr().ToString();
		}

		if (AssetPath.IsEmpty())
		{
			continue;
		}

		AssetPathToVerseClassMap.Add(AssetPath, VerseAssetClass);
	}

	for (int32 Index = 0; Index < RawData.Num(); Index++)
	{
		if (verse::asset** AssetPtrRawData = static_cast<verse::asset**>(RawData[Index]))
		{
			if (verse::asset* AssetPtr = *AssetPtrRawData)
			{
				AssetPtr->UpdateAssetForEditor();
			}
		}
	}

	HeaderRow
		.NameContent()
		[
			PropertyHandle->CreatePropertyNameWidget()
		]
		.ValueContent()
		[
			SNew(SObjectPropertyEntryBox)
			// With PropertyHandle the widget is capable of reading the content of the property and display it
			// But the list of assets returned is really small
			.PropertyHandle(AssetPropertyHandle)
			// With AllowedClass we get the full list of assets
			// But if we don't pass PropertyHandle then it can't read the current value so it displays None
			.OnShouldFilterAsset_Lambda([FilterVerseAssetClasses = MoveTemp(FilterVerseAssetClasses)](const FAssetData& AssetData)
			{
				// Check if the AssetData is supported by any of the accepted verse asset types
				for (const TObjectKey<const UClass>& ClassKey : FilterVerseAssetClasses)
				{
					if (const UClass* VerseAssetClass = ClassKey.ResolveObjectPtr())
					{
						if (VerseAssetClass->GetDefaultObject<verse::asset>()->IsAssetDataSupported(AssetData))
						{
							return false;
						}
					}
				}
				return true;
			})
			.AllowClear(false)
			.ThumbnailPool(CustomizationUtils.GetThumbnailPool())
			// Don't allow the default implementation to ever update the data
			.OnShouldSetAsset_Lambda([](const FAssetData&)-> bool { return false; })
			// Instead, using SetPropAsset to apply the value
			.OnObjectChanged(FOnSetObject::CreateSP(this, &FVerseAssetCustomizationBase::OnAssetPicked))
			.ObjectPath(TAttribute<FString>::CreateLambda([WeakPropertyHandle = TWeakPtr<IPropertyHandle>(PropertyHandle)]
			{
				return VerseAssetCustomizationBasePrivate::GetAssetPathFromRawData(WeakPropertyHandle.Pin());
			}))
		]
		.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseAssetCustomizationBase::OnCopy)))
		.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseAssetCustomizationBase::OnPaste),
							   FCanExecuteAction::CreateSP(this, &FVerseAssetCustomizationBase::OnCanPaste)));
}

void FVerseAssetCustomizationBase::OnAssetPicked(const FAssetData& AssetData) const
{
	if (!PropertyHandle->IsValidHandle())
	{
		return;
	}

	TryApplyAsset(AssetData, LOCTEXT("SetAssetTransaction", "Edit asset"));
}

bool FVerseAssetCustomizationBase::TryApplyAsset(const FAssetData& AssetData, const FText& TransactionText) const
{
	if (!PropertyHandle->IsValidHandle())
	{
		return false;
	}

	UClass* VerseAssetPtrClass = nullptr;
	if (VerseAssetCustomizationBasePrivate::TryParsePickedAsset(AssetData, VerseAssetBaseClasses, AssetPathToVerseClassMap, VerseAssetPtrClass))
	{
		FScopedTransaction Transaction(TransactionText);
		SetValueAsNewVerseAsset(PropertyHandle.ToSharedRef(), VerseAssetPtrClass, AssetData);
		return true;
	}

	return false;
}

void FVerseAssetCustomizationBase::SetValueAsNewVerseAsset(
	const TSharedRef<IPropertyHandle>& InPropertyHandle,
	const UClass* VerseAssetPtrClass,
	const FAssetData& AssetData) const
{
	TArray<UObject*> Outers;
	InPropertyHandle->GetOuterObjects(Outers);

	TArray<FString> PerObjectValues;
	PerObjectValues.Reserve(Outers.Num());

	for (UObject* OuterObject : Outers)
	{
		// If we are operating on an IDO, fetch the actual instance to use as outer for the verse asset.
		UObject* Outer = const_cast<UObject*>(UE::FPropertyBagRepository::Get().FindInstanceForDataObject(OuterObject));
		Outer = Outer ? Outer : OuterObject;

		// Allocates a fresh verse::asset wrapper per property target so the picker and Paste paths produce
		// locally-outered subobjects rather than cross-prefab references.
		verse::asset* Asset = NewObject<verse::asset>(Outer, VerseAssetPtrClass, NAME_None, Outer->GetMaskedFlags(RF_PropagateToSubObjects));

		InitializeNewVerseAsset(AssetData, Asset);

		// Always populate the asset path on the new wrapper. We previously skipped this when FoundAssetClass
		// was non-null, on the assumption that the matched verse subclass CDO would already carry the path.
		// That is not true for verse::material - see the MaterialPath workaround in CustomizeHeader; MaterialPath
		// does not sync with the lower-level verse::asset::AssetPathName at init, so a freshly NewObject'd
		// subclass instance has an empty AssetPathName and the property would otherwise commit a wrapper that
		// the editor renders as None.
		Asset->SetFromAsset(AssetData);

		if (FOverridableManager::Get().IsEnabled(Asset))
		{
			FOverridableManager::Get().OverrideAllObjectProperties(Asset);
		}
		PerObjectValues.Push(Asset->GetPathName());
	}

	InPropertyHandle->SetPerObjectValues(PerObjectValues);
}

void FVerseAssetCustomizationBase::OnCopy() const
{
	const FString RawValue = VerseAssetCustomizationBasePrivate::GetAssetPathFromRawData(PropertyHandle);
	if (!RawValue.IsEmpty())
	{
		FPropertyEditorClipboard::ClipboardCopy(*RawValue);
	}
}

void FVerseAssetCustomizationBase::OnPaste() const
{
	if (!PropertyHandle->IsValidHandle())
	{
		return;
	}

	FAssetData AssetData;
	if (!TryResolveClipboardAsset(AssetData))
	{
		return;
	}

	TryApplyAsset(AssetData, NSLOCTEXT("UnrealEd", "PasteProperty", "Paste Property"));
}

bool FVerseAssetCustomizationBase::OnCanPaste() const
{
	if (!PropertyHandle->IsValidHandle())
	{
		return false;
	}

	FAssetData AssetData;
	return TryResolveClipboardAsset(AssetData);
}

bool FVerseAssetCustomizationBase::TryResolveClipboardAsset(FAssetData& OutAssetData) const
{
	FString ClipText;
	FPropertyEditorClipboard::ClipboardPaste(ClipText);

	if (!bHasCachedClipboardResult
		|| !ClipText.Equals(CachedClipboardText, ESearchCase::CaseSensitive)
		|| IAssetRegistry::GetChecked().IsLoadingAssets())
	{
		FAssetData AssetData;
		UClass* VerseAssetPtrClass = nullptr;
		bCachedClipboardCanPaste =
			VerseAssetCustomizationBasePrivate::TryExtractAssetData(ClipText, AssetData)
			&& VerseAssetCustomizationBasePrivate::TryParsePickedAsset(AssetData, VerseAssetBaseClasses, AssetPathToVerseClassMap, VerseAssetPtrClass);

		CachedClipboardAssetData = MoveTemp(AssetData);
		CachedClipboardText = MoveTemp(ClipText);
		bHasCachedClipboardResult = true;
	}

	OutAssetData = CachedClipboardAssetData;
	return bCachedClipboardCanPaste;
}

void FVerseAssetCustomizationBase::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	if (!VerseAssetCustomizationBasePrivate::ShowVerseAssetParamsInline(InPropertyHandle))
	{
		return;
	}

	uint32 NumChildren = 0;
	InPropertyHandle->GetNumChildren(NumChildren);
	// We have to step into the verse::asset ObjectProperty itself to get the sub property representing the derived asset type and its params
	if (NumChildren != 1)
	{
		return;
	}

	uint32 SubNumChildren = 0;
	TSharedPtr<IPropertyHandle> SubAssetPropertyHandle = InPropertyHandle->GetChildHandle(0);
	SubAssetPropertyHandle->GetNumChildren(SubNumChildren);

	for (uint32 ChildIndex = 0; ChildIndex < SubNumChildren; ++ChildIndex)
	{
		TSharedPtr<IPropertyHandle> ChildHandle = SubAssetPropertyHandle->GetChildHandle(ChildIndex);
		IDetailPropertyRow& PropertyRow = ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
	}

	if (VerseAssetCustomizationBasePrivate::GShowVerseAssetAccessorParamsInline)
	{
		VerseAssetCustomizationBasePrivate::AddAccessorBackedParamRows(InPropertyHandle, ChildBuilder);
	}
}

#undef LOCTEXT_NAMESPACE
