// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetCustomizations.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Assets/AssetTypes.h"
#include "Assets/VerseMaterialReflection.h"
#include "DetailBuilderTypes.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "ISolarisIde.h"
#include "ISolarisModule.h"
#include "ISolarisRuntime.h"
#include "Editor.h"
#include "GameFramework/Actor.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorClipboard.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Widgets/Text/STextBlock.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/SoftObjectPath.h"

#define LOCTEXT_NAMESPACE "VerseAssetCustomization"

namespace VerseAssetCustomizationsPrivate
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
} // namespace VerseAssetCustomizationsPrivate

TSharedRef<IPropertyTypeCustomization> FVerseAssetCustomization::MakeInstance()
{
	return MakeShareable(new FVerseAssetCustomization);
}

// Allocates a fresh verse::asset wrapper per property target so the picker and Paste paths produce
// locally-outered subobjects rather than cross-prefab references.
void FVerseAssetCustomization::SetValueAsNewVerseAsset(
	const TSharedRef<IPropertyHandle>& InPropertyHandle,
	const UClass* VerseAssetPtrClass,
	const FAssetData& AssetData)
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
		verse::asset* Asset = NewObject<verse::asset>(Outer, VerseAssetPtrClass, NAME_None, Outer->GetMaskedFlags(RF_PropagateToSubObjects));

		// Always populate the asset path on the new wrapper. We previously skipped this when FoundAssetClass
		// was non-null, on the assumption that the matched verse subclass CDO would already carry the path.
		// That is not true for verse::material — see the MaterialPath workaround above; MaterialPath does not
		// sync with the lower-level verse::asset::AssetPathName at init, so a freshly NewObject'd subclass
		// instance has an empty AssetPathName and the property would otherwise commit a wrapper that the
		// editor renders as None.
		Asset->SetFromAsset(AssetData);

		if (FOverridableManager::Get().IsEnabled(Asset))
		{
			FOverridableManager::Get().OverrideAllObjectProperties(Asset);
		}
		PerObjectValues.Push(Asset->GetPathName());
	}

	InPropertyHandle->SetPerObjectValues(PerObjectValues);
}

void FVerseAssetCustomization::CustomizeHeader(const TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	PropertyHandle = InPropertyHandle;

	const TSharedPtr<IPropertyHandle> AssetPropertyHandle = PropertyHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(UVerseAssetPtr, AssetForEditor), true);

	// Mark this property as handled or we will recurse into it via CustomizeChildren
	if (AssetPropertyHandle.IsValid())
	{
		AssetPropertyHandle->MarkHiddenByCustomization();
	}

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	FObjectProperty* ObjectProperty = CastFieldChecked<FObjectProperty>(PropertyHandle->GetProperty());

	TMap<FString, TObjectKey<UClass>> AssetPathToVerseClassMap;
	TSet<TObjectKey<const UClass>> NativeAssetClasses;
	UClass* VerseAssetBaseClass = ObjectProperty->PropertyClass;
	if (verse::asset::StaticClass()->IsChildOf(VerseAssetBaseClass))
	{
		// because this customization only lets users pick between verse assets,
		// if the property class is a more general type than verse::asset (for example UObject), use verse::asset as the base type.
		VerseAssetBaseClass = verse::asset::StaticClass();
	}

	TArray<UClass*> VerseAssetClasses;
	GetDerivedClasses(VerseAssetBaseClass, VerseAssetClasses);
	VerseAssetClasses.Add(VerseAssetBaseClass);
	NativeAssetClasses.Reserve(VerseAssetClasses.Num());
	
	// Build a mapping between all subclasses of our asset base class and their owned asset path
	// TODO: Replace with a verse side util that takes an asset path and returns a verse type if possible
	for (UClass* VerseAssetClass : VerseAssetClasses)
	{
		verse::asset* AssetClassCDO = VerseAssetClass->GetDefaultObject<verse::asset>();

		// Even if we don't find an asset for this subclass we should store it for filtering against native classes
		const UClass* NativeAssetClass = AssetClassCDO->GetAssetClass();
		NativeAssetClasses.Add(NativeAssetClass);

		FString AssetPath;
		// Workaround for current material behavior not syncing MaterialPath with the lower level verse::asset::AssetPathName at time of init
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
			SNew(STextBlock)
			.Text(PropertyHandle->GetPropertyDisplayName())
			.Font(IDetailLayoutBuilder::GetDetailFont())
		]
		.ValueContent()
		[
			SNew(SObjectPropertyEntryBox)
			// With PropertyHandle the widget is capable of reading the content of the property and display it
			// But the list of assets returned is really small
			.PropertyHandle(AssetPropertyHandle)
			// With AllowedClass we get the full list of assets
			// But if we don't pass PropertyHandle then it can't read the current value so it displays None
			.OnShouldFilterAsset_Lambda([NativeAssetClasses = MoveTemp(NativeAssetClasses)](const FAssetData& AssetData)
			{
				// Check if the AssetData is derived from any of the NativeAssetClasses
				for (const TObjectKey<const UClass> ClassKey : NativeAssetClasses)
				{
					const UClass* Class = ClassKey.ResolveObjectPtr();
					const UClass* AssetClass = AssetData.GetClass(EResolveClass::Yes);
					if (Class && AssetClass && AssetClass->IsChildOf(Class))
					{
						return false;
					}
				}
				return true;
			})
			.AllowClear(false)
			.ThumbnailPool(CustomizationUtils.GetThumbnailPool())
			// Don't allow the default implementation to ever update the data
			.OnShouldSetAsset_Lambda([](const FAssetData&)-> bool { return false; })
			// Instead, using SetPropAsset to apply the value
			.OnObjectChanged_Lambda([PropertyHandle = PropertyHandle, AssetPathToVerseClassMap = MoveTemp(AssetPathToVerseClassMap), VerseAssetBaseClass](const FAssetData& AssetData)
				{
					if (!PropertyHandle->IsValidHandle())
					{
						return;
					}

					// We need to check the class of the selected asset and all its
					// base classes against the accepted Verse types
					const TObjectKey<UClass>* FoundAssetClass = AssetPathToVerseClassMap.Find(AssetData.GetSoftObjectPath().ToString());

					// If there's a subclass of our asset type which matches the selected AssetData's path create an instance of that subclass
					// Otherwise default to the base class type
					const UClass* VerseAssetPtrClass = FoundAssetClass ? FoundAssetClass->ResolveObjectPtr() : VerseAssetBaseClass;
					if (VerseAssetPtrClass == nullptr)
					{
						return;
					}

					FScopedTransaction Transaction(LOCTEXT("SetAssetTransaction", "Edit asset"));
					FVerseAssetCustomization::SetValueAsNewVerseAsset(PropertyHandle.ToSharedRef(), VerseAssetPtrClass, AssetData);
				})
		]
		.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseAssetCustomization::OnCopy)))
		.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FVerseAssetCustomization::OnPaste)));
}

void FVerseAssetCustomization::OnCopy() const
{
	if (!PropertyHandle->IsValidHandle())
	{
		return;
	}
	FString Value;
	if (PropertyHandle->GetValueAsFormattedString(Value, PPF_Copy) == FPropertyAccess::Success)
	{
		FPropertyEditorClipboard::ClipboardCopy(*Value);
	}
}

void FVerseAssetCustomization::OnPaste() const
{
	if (!PropertyHandle->IsValidHandle())
	{
		return;
	}
	FString ClipText;
	FPropertyEditorClipboard::ClipboardPaste(ClipText);

	FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "PasteProperty", "Paste Property"));

	// FSoftObjectPath::SetPath strips the ExportText "Class'...'" wrapper itself. For a subobject
	// path inside an unloaded package, TryLoad's IsSubobject() branch loads the top-level container
	// first and then re-resolves, so SourceWrapper is null only when the clipboard genuinely isn't
	// a verse::asset reference (empty / "None" / a different object type).
	verse::asset* SourceWrapper = Cast<verse::asset>(FSoftObjectPath(ClipText).TryLoad());
	if (!SourceWrapper)
	{
		// Not a verse::asset wrapper. Mirror the engine default paste path
		// (SDetailSingleItemRow::PasteFromText): SetValueFromFormattedString with
		// EPropertyValueSetFlags::InstanceObjects so EditInline / instanced refs still re-instance.
		PropertyHandle->SetValueFromFormattedString(ClipText, EPropertyValueSetFlags::InstanceObjects);
		return;
	}

	const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(
		SourceWrapper->GetSoftObjectPtr().ToSoftObjectPath());
	SetValueAsNewVerseAsset(PropertyHandle.ToSharedRef(), SourceWrapper->GetClass(), AssetData);
}

void FVerseAssetCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	if (!VerseAssetCustomizationsPrivate::ShowVerseAssetParamsInline(InPropertyHandle))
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

	if (VerseAssetCustomizationsPrivate::GShowVerseAssetAccessorParamsInline)
	{
		VerseAssetCustomizationsPrivate::AddAccessorBackedParamRows(InPropertyHandle, ChildBuilder);
	}
}

#undef LOCTEXT_NAMESPACE

