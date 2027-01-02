// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InterchangeImportDialogUtils.h"

#include "InterchangeImportDialogLog.h"
#include "InterchangeImportDialogWithPreset.h"
#include "InterchangePipelineBase.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailCustomization.h"
#include "IDetailPropertyRow.h"
#include "Modules/ModuleManager.h"
#include "ObjectEditorUtils.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "Serialization/LargeMemoryReader.h"
#include "Serialization/LargeMemoryWriter.h"
#include "UObject/InterchangeCustomVersion.h"
#include "UObject/UnrealType.h"

namespace UE::Interchange::ImportDialog
{
	namespace
	{
		inline const FName ImportDialogAssetTypeEnableKey{ TEXT("ImportDialogAssetTypeEnable") };
		inline const FName DeprecatedPropertyKey{ TEXT("DeprecatedProperty") };
		inline const FName PipelineInternalEditionDataKey{ TEXT("PipelineInternalEditionData") };

		/**
		 * The states the preset sets on Property. Null when it sets none.
		 * The states of a sub-pipeline's properties are kept by the pipeline that owns the sub-pipeline, as LoadSettings reads them, so the outers are searched too.
		 */
		const FInterchangePipelinePropertyStates* FindPipelinePropertyStates(const UObject& Owner, const FProperty& Property)
		{
			const FName PropertyPath(Property.GetPathName());
			for (const UObject* Object = &Owner; Object; Object = Object->GetOuter())
			{
				if (const UInterchangePipelineBase* Pipeline = Cast<UInterchangePipelineBase>(Object))
				{
					if (const FInterchangePipelinePropertyStates* PropertyStates = Pipeline->GetPropertyStates(PropertyPath))
					{
						return PropertyStates;
					}
				}
			}

			return nullptr;
		}

		/** Whether the classes listed in a tag value cover AssetClass. Classes whose module is not loaded cover nothing. */
		bool DoListedClassesCoverAssetClass(const FString& ClassList, const UClass& AssetClass, const FProperty& Property)
		{
			TArray<FString> ClassPaths;
			ClassList.ParseIntoArray(ClassPaths, TEXT(","));

			for (const FString& ClassPathStr : ClassPaths)
			{
				const FSoftClassPath ClassPath(ClassPathStr.TrimStartAndEnd());
				if (!ensureMsgf(ClassPath.IsValid(), TEXT("%s: '%s' in ImportDialogAssetTypeEnable is not a class path"), *Property.GetPathName(), *ClassPathStr))
				{
					continue;
				}

				if (const UClass* ListedClass = ClassPath.ResolveClass())
				{
					if (AssetClass.IsChildOf(ListedClass))
					{
						return true;
					}
				}
				else
				{
					UE_LOGF(LogInterchangeImportDialog, Verbose, "%ls: class %ls from ImportDialogAssetTypeEnable is not loaded", *Property.GetPathName(), *ClassPath.ToString());
				}
			}
			return false;
		}
	}

	UClass* FSectionHelper::GetSupportedAssetClass(const TSubclassOf<UObject>& ObjectClass)
	{
		UClass* ClosestAssetClass = nullptr;

		// The set's order is arbitrary, so a listed parent class must not win over a listed child class
		if (SupportedAssetClasses && ObjectClass)
		{
			for (const TSubclassOf<UObject>& AssetClass : *SupportedAssetClasses)
			{
				if (ObjectClass->IsChildOf(AssetClass) && (!ClosestAssetClass || AssetClass->IsChildOf(ClosestAssetClass)))
				{
					ClosestAssetClass = AssetClass;
				}
			}
		}

		return ClosestAssetClass;
	}

	void FSectionHelper::GetSupportedAssetClasses(const TSubclassOf<UObject>& ObjectClass, TSet<UClass*>& OutAssetClasses)
	{
		if (!SupportedAssetClasses || !ObjectClass)
		{
			return;
		}

		if (UClass* AssetClass = GetSupportedAssetClass(ObjectClass))
		{
			OutAssetClasses.Emplace(AssetClass);
			return;
		}

		for (const TSubclassOf<UObject>& AssetClass : *SupportedAssetClasses)
		{
			if (AssetClass->IsChildOf(ObjectClass))
			{
				OutAssetClasses.Emplace(AssetClass);
			}
		}
	}

	void FSectionHelper::LoadSettings()
	{
		if (const UInterchangeImportDialogWithPresetSettings* DialogSettings = GetDefault<UInterchangeImportDialogWithPresetSettings>())
		{
			SupportedAssetClasses = &DialogSettings->SupportedAssetClass;

			// Append the list of category names for each entry
			for (const FInterchangeImportDialogClassToCategory& Entry : DialogSettings->ClassToCategoryList)
			{
				TSet<FName>& CategoryList = ClassToCategoryListMap.FindOrAdd(Entry.ObjectClass);
				CategoryList.Append(Entry.CategoryNames);
			}
		}
	}

	bool FSectionHelper::GetAllowedCategoryListFromClass(UClass* AssetClass, TSet<FName>& OutAllowedCategoryList)
	{
		OutAllowedCategoryList.Empty();

		if (const TSet<FName>* CategoryList = ClassToCategoryListMap.Find(AssetClass))
		{
			OutAllowedCategoryList = *CategoryList;
			return true;
		}

		return false;
	}

	TSharedPtr<IDetailsView> FSectionHelper::CreateDetailView(bool bShowScrollBar, FName ViewIdentifier)
	{
		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		FDetailsViewArgs DetailsViewArgs;
		DetailsViewArgs.bAllowSearch = false;
		DetailsViewArgs.bShowPropertyMatrixButton = false;
		DetailsViewArgs.bShowSectionSelector = false;
		DetailsViewArgs.bAllowMultipleTopLevelObjects = false;
		DetailsViewArgs.bShowModifiedPropertiesOption = false;
		DetailsViewArgs.bShowKeyablePropertiesOption = false;
		DetailsViewArgs.bShowAnimatedPropertiesOption = false;
		DetailsViewArgs.bShowHiddenPropertiesWhilePlayingOption = false;
		DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		DetailsViewArgs.bShowScrollBar = bShowScrollBar;
		if (!ViewIdentifier.IsNone())
		{
			DetailsViewArgs.ViewIdentifier = ViewIdentifier;
			DetailsViewArgs.ExpansionPersistenceMethod = FDetailsViewArgs::EExpansionPersistenceMethod::PersistentPerViewIdentifier;
		}
		// Classic style: no space between the top-level categories, so the sections stack without a gap.
		DetailsViewArgs.StyleKey = MakeShared<FDetailsViewStyleKey>(FDetailsViewStyleKeys::Classic());

		return PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	}

	void FSectionHelper::ForEachAssetClassImportFlag(UInterchangeImportDialogPipelines* PipelineContainer, UClass* AssetClass, TFunctionRef<void(UObject& Owner, const FBoolProperty& BoolProperty)> Visitor)
	{
		if (!PipelineContainer || !AssetClass)
		{
			return;
		}

		TSet<FName> AssetClassCategories;
		GetAllowedCategoryListFromClass(AssetClass, AssetClassCategories);

		TSet<const UObject*> VisitedPipelines;
		for (const TObjectPtr<UInterchangePipelineBase>& Pipeline : PipelineContainer->Pipelines)
		{
			ForEachPipelineProperty(Pipeline, VisitedPipelines, [AssetClass, &AssetClassCategories, &Visitor](UObject& Owner, const FProperty& Property, const FName& CategoryName)
			{
				if (!Property.HasMetaData(ImportDialogAssetTypeEnableKey))
				{
					return;
				}

				const FBoolProperty* BoolProperty = CastField<FBoolProperty>(&Property);
				if (!ensureMsgf(BoolProperty, TEXT("%s: ImportDialogAssetTypeEnable is only supported on bool properties"), *Property.GetPathName()))
				{
					return;
				}

				const FString& ClassList = Property.GetMetaData(ImportDialogAssetTypeEnableKey);

				bool bCoversAssetClass = false;
				if (ClassList.IsEmpty())
				{
					// A bare tag relies on the flag's category being one the dialog maps to an asset class
					ensureMsgf(IsCategoryMapped(CategoryName), TEXT("%s: bare ImportDialogAssetTypeEnable tag, but we couldn't find any entry cateogry '%s' in ClassToCategoryList"), *Property.GetPathName(), *CategoryName.ToString());
					bCoversAssetClass = AssetClassCategories.Contains(CategoryName);
				}
				else
				{
					bCoversAssetClass = DoListedClassesCoverAssetClass(ClassList, *AssetClass, Property);
				}

				if (bCoversAssetClass)
				{
					Visitor(Owner, *BoolProperty);
				}
			});
		}
	}

	bool FSectionHelper::SetImportOfAssetClass(UInterchangeImportDialogPipelines* PipelineContainer, UClass* AssetClass, bool bEnable)
	{
		bool bHasChanged = false;
		ForEachAssetClassImportFlag(PipelineContainer, AssetClass, [bEnable, &bHasChanged](UObject& Owner, const FBoolProperty& BoolProperty)
		{
			if (BoolProperty.GetPropertyValue_InContainer(&Owner) == bEnable || IsPipelinePropertyLocked(Owner, BoolProperty))
			{
				return;
			}

			// Enables the bImport* property
			FBoolProperty* MutableProperty = const_cast<FBoolProperty*>(&BoolProperty);
			Owner.PreEditChange(MutableProperty);
			BoolProperty.SetPropertyValue_InContainer(&Owner, bEnable);
			FPropertyChangedEvent ChangedEvent{ MutableProperty, EPropertyChangeType::ValueSet };
			Owner.PostEditChangeProperty(ChangedEvent);
			bHasChanged = true;
		});

		return bHasChanged;
	}

	TOptional<bool> FSectionHelper::IsImportOfAssetClassEnabled(UInterchangeImportDialogPipelines* PipelineContainer, UClass* AssetClass)
	{
		TOptional<bool> bIsEnabled;
		ForEachAssetClassImportFlag(PipelineContainer, AssetClass, [&bIsEnabled](UObject& Owner, const FBoolProperty& BoolProperty)
		{
			bIsEnabled = bIsEnabled.Get(false) || BoolProperty.GetPropertyValue_InContainer(&Owner);
		});

		return bIsEnabled;
	}

	bool FSectionHelper::IsImportOfAssetClassLocked(UInterchangeImportDialogPipelines* PipelineContainer, UClass* AssetClass)
	{
		bool bIsLocked = false;
		ForEachAssetClassImportFlag(PipelineContainer, AssetClass, [&bIsLocked](UObject& Owner, const FBoolProperty& BoolProperty)
		{
			bIsLocked = bIsLocked || IsPipelinePropertyLocked(Owner, BoolProperty);
		});

		return bIsLocked;
	}

	void FSectionHelper::ForEachPipelineProperty(UObject* Pipeline, TSet<const UObject*>& VisitedPipelines, TFunctionRef<void(UObject& Owner, const FProperty& Property, const FName& CategoryName)> Visitor)
	{
		if (!Pipeline || VisitedPipelines.Contains(Pipeline))
		{
			return;
		}

		VisitedPipelines.Add(Pipeline);

		for (TFieldIterator<FProperty> PropertyIt(Pipeline->GetClass()); PropertyIt; ++PropertyIt)
		{
			const FProperty* Property = *PropertyIt;
			if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_DisableEditOnInstance))
			{
				continue;
			}

			if (Property->HasMetaData(DeprecatedPropertyKey))
			{
				continue;
			}

			// Uncategorized properties would land in a category named after the class, which would
			// reintroduce a per-pipeline grouping. The dialog is category driven, so skip them.
			const FName CategoryName = FObjectEditorUtils::GetCategoryFName(Property);
			if (CategoryName.IsNone())
			{
				continue;
			}

			if (Property->HasAnyPropertyFlags(CPF_InstancedReference))
			{
				if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property))
				{
					ForEachPipelineProperty(ObjectProperty->GetObjectPropertyValue(ObjectProperty->ContainerPtrToValuePtr<void>(Pipeline)), VisitedPipelines, Visitor);
					continue;
				}
			}

			Visitor(*Pipeline, *Property, CategoryName);
		}
	}

	bool FSectionHelper::IsPipelinePropertyVisible(const UObject& Owner, const FProperty& Property, bool bIsReimportContext)
	{
		// Only meant for editing the property states themselves, the legacy dialog hides them as well
		if (Property.GetBoolMetaData(PipelineInternalEditionDataKey))
		{
			return false;
		}

		if (const FInterchangePipelinePropertyStates* PropertyStates = FindPipelinePropertyStates(Owner, Property))
		{
			constexpr bool bIsShowEssentials = false;
			return PropertyStates->IsPropertyVisible(bIsReimportContext, bIsShowEssentials);
		}

		return true;
	}

	bool FSectionHelper::IsPipelinePropertyLocked(const UObject& Owner, const FProperty& Property)
	{
		const FInterchangePipelinePropertyStates* PropertyStates = FindPipelinePropertyStates(Owner, Property);
		return PropertyStates && PropertyStates->IsPropertyLocked();
	}

	void FSectionHelper::LockPropertyRow(IDetailPropertyRow& PropertyRow)
	{
		const FResetToDefaultOverride HiddenResetToDefault = FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateLambda([](TSharedPtr<IPropertyHandle> PropertyHandle) { return false; }),
			FResetToDefaultHandler::CreateLambda([](TSharedPtr<IPropertyHandle> PropertyHandle) {}));

		uint32 NumChildren = 0;
		TSharedPtr<IPropertyHandle> PropertyHandle = PropertyRow.GetPropertyHandle();
		if (PropertyHandle.IsValid() && PropertyHandle->GetNumChildren(NumChildren) == FPropertyAccess::Success && NumChildren > 0)
		{
			// Disabling the row would leave its children editable, so the row is rebuilt from its own widgets without them
			TSharedPtr<SWidget> NameWidget;
			TSharedPtr<SWidget> ValueWidget;
			FDetailWidgetRow DefaultRow;
			PropertyRow.GetDefaultWidgets(NameWidget, ValueWidget, DefaultRow);
			NameWidget->SetEnabled(false);
			ValueWidget->SetEnabled(false);

			constexpr bool bShowChildren = false;
			PropertyRow.CustomWidget(bShowChildren)
				.NameContent()
				.MinDesiredWidth(DefaultRow.NameWidget.MinWidth)
				.MaxDesiredWidth(DefaultRow.NameWidget.MaxWidth)
				[
					NameWidget.ToSharedRef()
				]
				.ValueContent()
				.MinDesiredWidth(DefaultRow.ValueWidget.MinWidth)
				.MaxDesiredWidth(DefaultRow.ValueWidget.MaxWidth)
				.VAlign(VAlign_Center)
				[
					ValueWidget.ToSharedRef()
				]
				.OverrideResetToDefault(HiddenResetToDefault);
		}
		else
		{
			PropertyRow.IsEnabled(false);
			PropertyRow.OverrideResetToDefault(HiddenResetToDefault);
		}
	}

	bool FSectionHelper::IsCategoryMapped(const FName& CategoryName)
	{
		for (const TPair<TSubclassOf<UObject>, TSet<FName>>& Entry : ClassToCategoryListMap)
		{
			if (Entry.Value.Contains(CategoryName))
			{
				return true;
			}
		}
		return false;
	}

	void FPipelineDetailsCustomizationExtension::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
	{
		CustomLayout = ApplyCustomLayout(DetailBuilder);

		TSet<FName> AllowedCategoryList;
		if (OnGetAllowedCategoryListDelegate.IsBound())
		{
			AllowedCategoryList = OnGetAllowedCategoryListDelegate.Execute();
		}

		TArray<FName> CategoryNames;
		DetailBuilder.GetCategoryNames(CategoryNames);
		for (const FName& CategoryName : CategoryNames)
		{
			if (!AllowedCategoryList.Contains(CategoryName))
			{
				DetailBuilder.HideCategory(CategoryName);
			}
		}
	}

	TSharedPtr<IDetailCustomization> FPipelineDetailsCustomizationExtension::ApplyCustomLayout(IDetailLayoutBuilder& DetailBuilder)
	{
		TArray<TWeakObjectPtr<UObject>> EditingObjects;
		DetailBuilder.GetObjectsBeingCustomized(EditingObjects);

		if (EditingObjects.IsEmpty())
		{
			return nullptr;
		}

		FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
		const FCustomDetailLayoutNameMap& LayoutMap = PropertyEditorModule.GetClassNameToDetailLayoutNameMap();

		if (TStrongObjectPtr<UObject> EditingObject = EditingObjects[0].Pin())
		{
			// Walks up the hierarchy like the details view does, so a layout registered on a parent class still applies
			for (const UClass* Class = EditingObject->GetClass(); Class; Class = Class->GetSuperClass())
			{
				const FDetailLayoutCallback* LayoutCallback = LayoutMap.Find(Class->GetFName());
				if (LayoutCallback && LayoutCallback->DetailLayoutDelegate.IsBound())
				{
					TSharedRef<IDetailCustomization> NewCustomLayout = LayoutCallback->DetailLayoutDelegate.Execute();
					NewCustomLayout->CustomizeDetails(DetailBuilder);
					return NewCustomLayout;
				}
			}
		}

		return nullptr;
	}

	void CopyNodeContainer(UInterchangeBaseNodeContainer& Source, UInterchangeBaseNodeContainer& Dest)
	{
		FLargeMemoryWriter MemWriter;
		MemWriter.UsingCustomVersion(FInterchangeCustomVersion::GUID);

		Source.SerializeNodeContainerData(MemWriter);

		FLargeMemoryReader MemReader(MemWriter.GetData(), MemWriter.TotalSize());
		MemReader.SetCustomVersions(MemWriter.GetCustomVersions());

		Dest.Reset();
		Dest.SerializeNodeContainerData(MemReader);
	}
}

