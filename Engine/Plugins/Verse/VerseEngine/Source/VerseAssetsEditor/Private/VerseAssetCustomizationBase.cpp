// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseAssetCustomizationBase.h"

#include "Algo/AllOf.h"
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
#include "Interfaces/IPluginManager.h"
#include "IPropertyUtilities.h"
#include "PropertyCustomizationHelpers.h"
#include "PropertyEditorClipboard.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SolarisLoadCompilerModule.h"
#include "Styling/AppStyle.h"
#include "VerseAssetEditorUtils.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/SoftObjectPath.h"

#define LOCTEXT_NAMESPACE "VerseAssetCustomizationBase"

namespace VerseAssetCustomizationBasePrivate
{
	static bool GShowVerseAssetAccessorParamsInline = true;
	static FAutoConsoleVariableRef CVarShowVerseAssetAccessorParamsInline(
		TEXT("Verse.UI.ShowVerseAssetAccessorParamsInline"),
		GShowVerseAssetAccessorParamsInline,
		TEXT("Show reflected verse asset parameters (getter/setter backed or plain vars) as inline rows, grouped under Material Parameters, in the editor details panel")
	);

	/**
	 * True if Handle is a reflected material parameter (see GetMaterialParamPublicName), or a category handle with one
	 * anywhere beneath it.
	 */
	static bool ContainsMaterialParam(const TSharedRef<IPropertyHandle>& Handle)
	{
		if (!Handle->IsCategoryHandle())
		{
			return !verse::MaterialReflection::GetMaterialParamPublicName(Handle->GetProperty()).IsNone();
		}

		uint32 NumChildren = 0;
		Handle->GetNumChildren(NumChildren);
		for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
		{
			const TSharedPtr<IPropertyHandle> ChildHandle = Handle->GetChildHandle(ChildIndex);
			if (ChildHandle && ContainsMaterialParam(ChildHandle.ToSharedRef()))
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * Adds the rows for one child of the asset object's handle, leaving out plain var params, which AddMaterialParamRows
	 * adds under the Material Parameters group instead.  The object's properties arrive grouped under category handles.
	 */
	static void AddChildRowsExceptMaterialParams(const TSharedRef<IPropertyHandle>& Handle, IDetailChildrenBuilder& ChildBuilder)
	{
		if (!ContainsMaterialParam(Handle))
		{
			// Non-param leaf property, or category with no params (added whole with heading)
			ChildBuilder.AddProperty(Handle);
			return;
		}

		if (Handle->IsCategoryHandle())
		{
			// Category with params, recurse into individual children
			uint32 NumChildren = 0;
			Handle->GetNumChildren(NumChildren);
			for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
			{
				if (const TSharedPtr<IPropertyHandle> ChildHandle = Handle->GetChildHandle(ChildIndex))
				{
					AddChildRowsExceptMaterialParams(ChildHandle.ToSharedRef(), ChildBuilder);
				}
			}
		}
	}

	// Getter/setter reflection generates no FProperty for the public accessor var (its @editable is dropped by codegen); the only FProperty per param
	// is the non-editable backing var. Synthesize rows for those so the params still inline, labeled with the public name.  Plain var reflection
	// (getters and setters disabled) params are ordinary editable properties, which CustomizeChildren leaves to this function, so both kinds
	// share the Material Parameters group.
	static void AddMaterialParamRows(const TSharedRef<IPropertyHandle>& PropertyHandle, IDetailChildrenBuilder& ChildBuilder, const FSimpleDelegate& OnResetParameters)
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

		// A field implementing an interface member is stored under its interface-qualified name, so two interfaces can
		// technically declare the same member without colliding.  We fall back to the qualified name for duplicates
		// (more than one instance of the same name), to make them distinguishable in the UX.
		//
		// TODO:  We may eventually want duplicates across interfaces to be a disallowed error condition.  The underlying
		//        material on the rendering side receives parameter updates by the unqualified name only, so allowing
		//        duplicates from different interfaces makes it arbitrary and unpredictable which copy wins (basically
		//        whichever was last set).  Besides a Verse error, the other logical option would be to natively support
		//        interface qualified parameters on the material side, but that's potentially a larger amount of work,
		//        and could be confusing to end users, especially considering parameters in material functions.
		TMap<FName, int32> PublicNameCounts;
		for (TFieldIterator<FProperty> It(CommonClass); It; ++It)
		{
			const FName PublicName = verse::MaterialReflection::GetMaterialParamPublicName(*It);
			if (!PublicName.IsNone())
			{
				++PublicNameCounts.FindOrAdd(PublicName);
			}
		}

		for (TFieldIterator<FProperty> It(CommonClass); It; ++It)
		{
			const FProperty* Property = *It;
			const FName PublicName = verse::MaterialReflection::GetMaterialParamPublicName(Property);
			if (PublicName.IsNone())
			{
				continue;
			}

			// A selection mixing slots with and without parameters enabled gets no parameter rows, just the buttons from
			// AddBaseClassWrapperRow.
			const bool bAllInstancesHaveParam = Algo::AllOf(AssetInstances, [Property](const UObject* Instance)
			{
				return Instance->GetClass()->FindPropertyByName(Property->GetFName()) != nullptr;
			});
			if (!bAllInstancesHaveParam)
			{
				continue;
			}

			const int32* PublicNameCount = PublicNameCounts.Find(PublicName);
			const FName DisplayName = (PublicNameCount && *PublicNameCount > 1)
				? verse::MaterialReflection::GetMaterialParamQualifiedName(Property)
				: PublicName;

			if (bUseMaterialGroup && !MaterialGroup)
			{
				MaterialGroup = &ChildBuilder.AddGroup("MaterialParameters", LOCTEXT("MaterialParametersCategory", "Material Parameters"), /*bStartExpanded*/ true);

				// We need to use a customized HeaderRow rather than the simpler SetDisplayMode(EDetailGroupDisplayMode::Category),
				// as the latter doesn't support adding a reset-to-default widget.
				MaterialGroup->HeaderRow()
					.NameContent()
					[
						SNew(STextBlock)
						.Text(LOCTEXT("MaterialParametersCategory", "Material Parameters"))
						.Font(IDetailLayoutBuilder::GetDetailFont())
						.ToolTipText(LOCTEXT("MaterialParametersGroupTooltip", "Parameters from this material's Verse type. Resetting removes them all and returns the slot to a plain material reference."))
					]
					.OverrideResetToDefault(FResetToDefaultOverride::Create(
						TAttribute<bool>(true),
						OnResetParameters,
						/*bPropagateToChildren*/ false));
			}

			IDetailPropertyRow* Row = MaterialGroup ? &MaterialGroup->AddExternalObjectProperty(AssetInstances, Property->GetFName(), EPropertyLocation::Default, RowParams)
													: ChildBuilder.AddExternalObjectProperty(AssetInstances, Property->GetFName(), RowParams);
			if (Row)
			{
				Row->DisplayName(FText::FromName(DisplayName));
			}
		}
	}

	/**
	 * True if AssetPath lives in a mount that has a Verse path, i.e. content where Verse reflection is expected.
	 * Designed to exclude /Game/ and /Engine/ materials, which are not expected to ever be Verse-reflected.
	 */
	static bool IsInVersePathMount(const FSoftObjectPath& AssetPath)
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPluginFromPath(AssetPath.GetLongPackageName());
		return Plugin.IsValid() && !Plugin->GetVersePath().IsEmpty();
	}

	/** Name-content widget for the Enable Parameters row, optionally prefixed with a warning icon. */
	static TSharedRef<SWidget> MakeUnreflectedWrapperLabel(const FText& Label, const FText& ToolTip, bool bShowWarningIcon)
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
			.ToolTipText(ToolTip);

		if (bShowWarningIcon)
		{
			Row->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					.WidthOverride(16.0f)
					.HeightOverride(16.0f)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Warning"))
					]
				];
		}

		Row->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(bShowWarningIcon ? 4.0f : 0.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(Label)
				.Font(IDetailLayoutBuilder::GetDetailFont())
			];

		return Row;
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

FVerseAssetCustomizationBase::~FVerseAssetCustomizationBase()
{
	UnsubscribeFromVerseBuildComplete();
}

void FVerseAssetCustomizationBase::CustomizeHeader(const TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	PropertyHandle = InPropertyHandle;
	PropertyUtils = CustomizationUtils.GetPropertyUtilities();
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

	// One representative verse asset class per native asset class, consulted by the picker filter below.
	// Verse types sharing a native class must implement identical IsAssetDataSupported checks (e.g. sound and sound_wave), since the representative is order-dependent.
	// Purely for filtering: on commit, the wrapper class comes from FindUnreflectedVerseAssetClass, which doesn't need a path lookup map.
	TSet<TObjectKey<const UClass>> NativeAssetClasses;
	NativeAssetClasses.Reserve(VerseAssetClasses.Num());
	TArray<TObjectKey<const UClass>> FilterVerseAssetClasses;
	for (UClass* VerseAssetClass : VerseAssetClasses)
	{
		bool bNativeClassAlreadyInSet = false;
		NativeAssetClasses.Add(VerseAssetClass->GetDefaultObject<verse::asset>()->GetAssetClass(), &bNativeClassAlreadyInSet);
		if (!bNativeClassAlreadyInSet)
		{
			FilterVerseAssetClasses.Add(VerseAssetClass);
		}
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

	TryApplyAsset(AssetData, LOCTEXT("SetAssetTransaction", "Edit asset"), EParameterCarryOver::PreserveMatching);
}

bool FVerseAssetCustomizationBase::TryApplyAsset(const FAssetData& AssetData, const FText& TransactionText, EParameterCarryOver CarryOver) const
{
	if (!PropertyHandle->IsValidHandle())
	{
		return false;
	}

	/**
	* A slot that already has parameters enabled keeps them when the incoming material shares any, so swapping one
	* material for another that implements the same interface does not silently discard values already set up.
	* Other cases (no matching parameters, mixed selection) fall back to the plain base Verse class wrapper.
	*/
	const UClass* CurrentClass = nullptr;
	if (CarryOver == EParameterCarryOver::PreserveMatching)
	{
		// The out class may be partially filled on failure (e.g. a mixed selection), so it's only trusted on success.
		FSoftObjectPath CurrentAssetPath;
		if (!TryGetUniformWrapperState(CurrentAssetPath, CurrentClass))
		{
			CurrentClass = nullptr;
		}
	}

	bool bCopyMatchingParams = false;
	const UClass* VerseAssetPtrClass = UE::VerseAssetsEditor::ChooseWrapperClassForAssignment(
		CurrentClass, VerseAssetBaseClasses, AssetData, bCopyMatchingParams);
	if (VerseAssetPtrClass == nullptr)
	{
		return false;
	}

	FScopedTransaction Transaction(TransactionText);
	SetValueAsNewVerseAsset(PropertyHandle.ToSharedRef(), VerseAssetPtrClass, AssetData, bCopyMatchingParams);
	return true;
}

void FVerseAssetCustomizationBase::SetValueAsNewVerseAsset(
	const TSharedRef<IPropertyHandle>& InPropertyHandle,
	const UClass* VerseAssetPtrClass,
	const FAssetData& AssetData,
	bool bCopyMatchingParams) const
{
	TArray<UObject*> Outers;
	InPropertyHandle->GetOuterObjects(Outers);

	// The wrappers being replaced, index-aligned with Outers because both are per-selected-object.
	TArray<void*> PreviousRawData;
	if (bCopyMatchingParams)
	{
		InPropertyHandle->AccessRawData(PreviousRawData);
	}
	const bool bHasPrevious = bCopyMatchingParams && PreviousRawData.Num() == Outers.Num();

	TArray<FString> PerObjectValues;
	PerObjectValues.Reserve(Outers.Num());

	for (int32 OuterIndex = 0; OuterIndex < Outers.Num(); ++OuterIndex)
	{
		UObject* OuterObject = Outers[OuterIndex];

		// If we are operating on an IDO, fetch the actual instance to use as outer for the verse asset.
		UObject* Outer = const_cast<UObject*>(UE::FPropertyBagRepository::Get().FindInstanceForDataObject(OuterObject));
		Outer = Outer ? Outer : OuterObject;

		UVerseAssetPtr* Asset = UE::VerseAssetsEditor::NewVerseAsset(Outer, VerseAssetPtrClass, AssetData);

		if (bHasPrevious)
		{
			verse::asset** PreviousAssetPtr = static_cast<verse::asset**>(PreviousRawData[OuterIndex]);
			const verse::asset* PreviousAsset = PreviousAssetPtr ? *PreviousAssetPtr : nullptr;
			if (PreviousAsset)
			{
				UE::VerseAssetsEditor::CopyMatchingParams(PreviousAsset, Asset);
			}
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

	TryApplyAsset(AssetData, NSLOCTEXT("UnrealEd", "PasteProperty", "Paste Property"), EParameterCarryOver::PreserveMatching);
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
		bCachedClipboardCanPaste =
			VerseAssetCustomizationBasePrivate::TryExtractAssetData(ClipText, AssetData)
			&& UE::VerseAssetsEditor::FindUnreflectedVerseAssetClass(AssetData, VerseAssetBaseClasses);

		CachedClipboardAssetData = MoveTemp(AssetData);
		CachedClipboardText = MoveTemp(ClipText);
		bHasCachedClipboardResult = true;
	}

	OutAssetData = CachedClipboardAssetData;
	return bCachedClipboardCanPaste;
}

void FVerseAssetCustomizationBase::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	if (!UE::VerseAssetsEditor::ShouldShowVerseAssetParamsInline(InPropertyHandle->GetProperty()))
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

		// Plain var params get their row from AddMaterialParamRows instead, under the Material Parameters group.
		if (VerseAssetCustomizationBasePrivate::GShowVerseAssetAccessorParamsInline)
		{
			VerseAssetCustomizationBasePrivate::AddChildRowsExceptMaterialParams(ChildHandle.ToSharedRef(), ChildBuilder);
		}
		else
		{
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
		}
	}

	if (VerseAssetCustomizationBasePrivate::GShowVerseAssetAccessorParamsInline)
	{
		VerseAssetCustomizationBasePrivate::AddMaterialParamRows(InPropertyHandle, ChildBuilder,
			FSimpleDelegate::CreateSP(this, &FVerseAssetCustomizationBase::OnResetParametersClicked));
	}

	// A disabled Enable Parameters row is waiting on a Verse compile to generate the material's reflected class.  Need to refresh UX on compile.
	if (AddBaseClassWrapperRow(InPropertyHandle, ChildBuilder))
	{
		if (!VerseBuildCompleteHandle.IsValid() && ISolarisLoadCompilerModule::IsLoaded())
		{
			VerseBuildCompleteHandle = ISolarisLoadCompilerModule::Get().OnBuildComplete().AddSP(this, &FVerseAssetCustomizationBase::OnVerseBuildComplete);
		}
	}
	else
	{
		UnsubscribeFromVerseBuildComplete();
	}
}

bool FVerseAssetCustomizationBase::TryGetUniformWrapperState(FSoftObjectPath& OutAssetPath, const UClass*& OutWrapperClass, bool* bOutMixedClasses) const
{
	OutAssetPath.Reset();
	OutWrapperClass = nullptr;
	if (bOutMixedClasses)
	{
		*bOutMixedClasses = false;
	}

	if (!PropertyHandle.IsValid() || !PropertyHandle->IsValidHandle())
	{
		return false;
	}

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);
	if (RawData.IsEmpty())
	{
		return false;
	}

	// Only report state when the whole selection agrees on the asset.  Callers passing bOutMixedClasses also accept
	// disagreement on the wrapper class, i.e. a mix of slots with and without parameters enabled for the same material.
	bool bMixedClasses = false;
	for (void* Data : RawData)
	{
		verse::asset** AssetPtrRawData = static_cast<verse::asset**>(Data);
		// Non-const because GetSoftObjectPtr mutates: see below.
		verse::asset* Asset = AssetPtrRawData ? *AssetPtrRawData : nullptr;
		if (Asset == nullptr)
		{
			return false;
		}

		/**
		* GetSoftObjectPtr rather than the raw GetAssetPath: it runs UpdateSoftObjectPtr first, which back-fills an
		* empty AssetPathName from AssetForEditor if necessary.
		*/
		const FSoftObjectPath AssetPath = Asset->GetSoftObjectPtr().ToSoftObjectPath();
		if (OutWrapperClass == nullptr)
		{
			OutWrapperClass = Asset->GetClass();
			OutAssetPath = AssetPath;
		}
		else if (OutAssetPath != AssetPath)
		{
			return false;
		}
		else if (OutWrapperClass != Asset->GetClass())
		{
			if (bOutMixedClasses == nullptr || !Asset->GetClass()->IsChildOf<verse::material>())
			{
				return false;
			}
			bMixedClasses = true;
		}
	}

	// Only material slots carry reflected parameters.  Textures (the other class served by this customization) reflect none.
	if (OutAssetPath.IsNull() || OutWrapperClass == nullptr || !OutWrapperClass->IsChildOf<verse::material>())
	{
		return false;
	}

	if (bMixedClasses)
	{
		// No single class describes the selection
		OutWrapperClass = nullptr;
		*bOutMixedClasses = true;
	}
	return true;
}

bool FVerseAssetCustomizationBase::AddBaseClassWrapperRow(const TSharedRef<IPropertyHandle>& InPropertyHandle, IDetailChildrenBuilder& ChildBuilder) const
{
	using namespace VerseAssetCustomizationBasePrivate;

	FSoftObjectPath CurrentAssetPath;
	const UClass* CurrentClass = nullptr;
	bool bMixedClasses = false;
	if (!TryGetUniformWrapperState(CurrentAssetPath, CurrentClass, &bMixedClasses))
	{
		return false;
	}

	UClass* ReflectedClass = UE::VerseAssetsEditor::FindReflectedVerseAssetClass(VerseAssetBaseClasses, CurrentAssetPath);

	// Nothing to offer once the slot is already on its reflected class, or when that class carries no parameters.  A mixed
	// selection always has some slots left to upgrade.
	if ((!bMixedClasses && ReflectedClass == CurrentClass) || (ReflectedClass != nullptr && !verse::MaterialReflection::VerseAssetClassHasEditableParams(ReflectedClass)))
	{
		return false;
	}

	// A material with no reflected class available displays a warning icon, indicating it needs a Verse compile first.  Restricted to mounts with
	// a Verse path: most /Game/ and /Engine/ materials will never be reflected, so annotating those would just cause needless noise in the UX.
	const bool bHasReflectedClass = ReflectedClass != nullptr;
	if (!bHasReflectedClass && !IsInVersePathMount(CurrentAssetPath))
	{
		return false;
	}

	const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(CurrentAssetPath);
	if (!AssetData.IsValid())
	{
		return false;
	}

	FText RowToolTip;
	if (!bHasReflectedClass)
	{
		RowToolTip = LOCTEXT("CannotEnableParametersTooltip", "Verse needs to be compiled before parameters can be enabled for this slot.");
	}
	else if (bMixedClasses)
	{
		RowToolTip = LOCTEXT("EnableParametersMixedTooltip", "Mixed selection: a subset has parameters enabled.\nEnabling or resetting updates the remainder to the same state.");
	}
	else
	{
		RowToolTip = LOCTEXT("EnableParametersTooltip", "Upgrade this slot to dynamic, enabling editing of its parameters.");
	}

	const FText RowLabel = bMixedClasses
		? LOCTEXT("EnableParametersMixedLabel", "Material Parameters*")
		: LOCTEXT("EnableParametersLabel", "Material Parameters");

	FDetailWidgetRow& Row = ChildBuilder.AddCustomRow(LOCTEXT("EnableMaterialParametersFilter", "Enable Material Parameters"))
		.NameContent()
		[
			MakeUnreflectedWrapperLabel(RowLabel, RowToolTip, /*bShowWarningIcon*/ !bHasReflectedClass)
		]
		.ValueContent()
		[
			SNew(SButton)
			.Text(LOCTEXT("EnableMaterialParameters", "Enable Parameters"))
			.ToolTipText(RowToolTip)
			.IsEnabled(bHasReflectedClass)
			.OnClicked(FOnClicked::CreateSP(this, &FVerseAssetCustomizationBase::OnUpgradeWrapperClicked, AssetData, TWeakObjectPtr<UClass>(ReflectedClass)))
		];

	// A mixed selection has no Material Parameters group header to carry the reset, so it goes on this row instead
	if (bMixedClasses)
	{
		Row.OverrideResetToDefault(FResetToDefaultOverride::Create(
			TAttribute<bool>(true),
			FSimpleDelegate::CreateSP(this, &FVerseAssetCustomizationBase::OnResetParametersClicked),
			/*bPropagateToChildren*/ false));
	}

	return !bHasReflectedClass;
}

void FVerseAssetCustomizationBase::OnVerseBuildComplete(const TSharedRef<FSolBuildResults>& BuildResults)
{
	// One-shot: the rebuild runs CustomizeChildren again, which re-subscribes if the class is still missing (e.g. the compile failed).
	UnsubscribeFromVerseBuildComplete();

	if (const TSharedPtr<IPropertyUtilities> Utils = PropertyUtils.Pin())
	{
		Utils->RequestForceRefresh();
	}
}

void FVerseAssetCustomizationBase::UnsubscribeFromVerseBuildComplete()
{
	if (VerseBuildCompleteHandle.IsValid())
	{
		if (ISolarisLoadCompilerModule::IsLoaded())
		{
			ISolarisLoadCompilerModule::Get().OnBuildComplete().Remove(VerseBuildCompleteHandle);
		}
		VerseBuildCompleteHandle.Reset();
	}
}

void FVerseAssetCustomizationBase::OnResetParametersClicked() const
{
	if (!PropertyHandle.IsValid() || !PropertyHandle->IsValidHandle())
	{
		return;
	}

	// A mixed selection resets every slot, including those without parameters enabled, which is harmless.
	FSoftObjectPath CurrentAssetPath;
	const UClass* CurrentClass = nullptr;
	bool bMixedClasses = false;
	if (!TryGetUniformWrapperState(CurrentAssetPath, CurrentClass, &bMixedClasses))
	{
		return;
	}

	const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(CurrentAssetPath);
	if (!AssetData.IsValid())
	{
		return;
	}

	// Reassigning the same asset rebuilds the wrapper, and FindUnreflectedVerseAssetClass picks the base verse class wherever
	// the property accepts it, so this implicitly drops the reflected class, and its parameters.  A property that can only
	// hold the reflected class (e.g. interface-typed) keeps it, and this just resets its parameters to their defaults.
	TryApplyAsset(AssetData, LOCTEXT("ResetParametersTransaction", "Reset material parameters"), EParameterCarryOver::Drop);

	if (const TSharedPtr<IPropertyUtilities> Utils = PropertyUtils.Pin())
	{
		Utils->RequestForceRefresh();
	}
}

FReply FVerseAssetCustomizationBase::OnUpgradeWrapperClicked(FAssetData AssetData, TWeakObjectPtr<UClass> ReflectedClass) const
{
	// Weak, because a Verse recompile between building this row and clicking it would reinstance the class out from
	// under the payload.
	UClass* ResolvedClass = ReflectedClass.Get();
	if (ResolvedClass == nullptr || !PropertyHandle.IsValid() || !PropertyHandle->IsValidHandle())
	{
		return FReply::Handled();
	}

	// This is the one place that deliberately builds a wrapper of the reflected class rather than the base type, so it
	// goes straight to SetValueAsNewVerseAsset instead of through FindUnreflectedVerseAssetClass.  Copying matching params
	// keeps the values on slots in a mixed selection that already had parameters enabled; base wrappers have none to copy.
	{
		FScopedTransaction Transaction(LOCTEXT("UpgradeWrapperTransaction", "Enable material parameters"));
		SetValueAsNewVerseAsset(PropertyHandle.ToSharedRef(), ResolvedClass, AssetData, /*bCopyMatchingParams*/ true);
	}

	if (const TSharedPtr<IPropertyUtilities> Utils = PropertyUtils.Pin())
	{
		// The parameter rows are built from the wrapper's class, so they only exist after a rebuild
		Utils->RequestForceRefresh();
	}

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
