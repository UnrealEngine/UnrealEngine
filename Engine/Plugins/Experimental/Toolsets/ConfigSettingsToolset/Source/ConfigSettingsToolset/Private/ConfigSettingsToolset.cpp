// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConfigSettingsToolset.h"

#include "Editor.h"
#include "Editor/Transactor.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IProjectManager.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "ISourceControlState.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/DataDrivenPlatformInfoRegistry.h"
#include "Misc/FileHelper.h"
#include "Misc/TransactionObjectEvent.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ProjectDescriptor.h"
#include "PropertyAccessCheck.h"
#include "SourceControlHelpers.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ConfigSettingsToolset)

// --- Helpers ---
namespace UE::ConfigSettingsToolset::Private
{
	void RaiseError(const FString& Message)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("ConfigSettingsToolset: %s"), *Message));
	}

	ISettingsModule* GetSettingsModule()
	{
		return FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	}

	// Checks a source-controlled file out when it isn't already open, raising with the provider's reason
	// if that fails. Returns false only on that failure; a file outside source control passes untouched.
	bool CheckOutIfSourceControlled(const FString& FilePath)
	{
		ISourceControlModule& SCModule = ISourceControlModule::Get();
		if (!SCModule.IsEnabled())
		{
			return true;
		}
		FSourceControlStatePtr State = SCModule.GetProvider().GetState(FilePath, EStateCacheUsage::ForceUpdate);
		if (State.IsValid() && State->IsSourceControlled() && !State->IsCheckedOut() && !State->IsAdded()
			&& !USourceControlHelpers::CheckOutOrAddFile(FilePath, /*bSilent=*/true))
		{
			RaiseError(FString::Printf(TEXT("'%s' could not be checked out of source control: %s"),
				*FPaths::GetCleanFilename(FilePath), *USourceControlHelpers::LastErrorMsg().ToString()));
			return false;
		}
		return true;
	}

	// Returns true if the edit can proceed. For CLASS_DefaultConfig objects, checks the backing
	// .ini out when source control is active, as the Settings editor does, and otherwise requires
	// it to be writable, raising a descriptive error and returning false when it can't be written.
	bool CheckDefaultConfigWritable(const UObject* SettingsObject)
	{
		if (!SettingsObject->GetClass()->HasAnyClassFlags(CLASS_DefaultConfig))
		{
			return true;
		}

		const FString ConfigPath = FPaths::ConvertRelativePathToFull(
			SettingsObject->GetDefaultConfigFilename());

		if (ISourceControlModule::Get().IsEnabled())
		{
			if (!CheckOutIfSourceControlled(ConfigPath))
			{
				return false;
			}
		}
		else if (IFileManager::Get().IsReadOnly(*ConfigPath))
		{
			RaiseError(FString::Printf(
				TEXT("'%s' is stored in a read-only default config file. "
					"Make '%s' writable before editing this setting."),
				*FPaths::GetCleanFilename(ConfigPath), *ConfigPath));
			return false;
		}

		return true;
	}

	FGuid GetNewestUndoTransactionId()
	{
		return GEditor && GEditor->Trans ? GEditor->Trans->GetUndoContext(/*bCheckWhetherUndoPossible=*/false).TransactionId : FGuid();
	}

	// Undoes the transaction SetObjectProperties recorded, which it keeps on failure, so a failed call leaves
	// nothing changed in memory. The transaction id check keeps an earlier, unrelated transaction from being
	// undone when the call recorded nothing. Undo only sends a property-less PostEditChange, which settings
	// classes ignore, so every property the transaction changed is notified again here for anything its change
	// notification updated (a CVar, for example). The transaction's list is used rather than the names
	// SetObjectProperties returns, which leave out a partly applied struct and can't name an array element.
	void UndoSetProperties(UObject& Object, const FGuid& PreviousUndoTransactionId)
	{
		const FGuid TransactionId = GetNewestUndoTransactionId();
		if (TransactionId == PreviousUndoTransactionId)
		{
			return;
		}
		TArray<FName> ChangedPropertyNames;
		if (const FTransaction* Transaction = GEditor->Trans->GetTransaction(GEditor->Trans->FindTransactionIndex(TransactionId)))
		{
			const FTransactionDiff Diff = Transaction->GenerateDiff();
			if (const TSharedPtr<FTransactionObjectEvent>* ObjectEvent = Diff.DiffMap.Find(FName(*Object.GetPathName())))
			{
				ChangedPropertyNames = (*ObjectEvent)->GetChangedProperties();
			}
		}
		GEditor->UndoTransaction(/*bCanRedo=*/false, TEXT("ConfigSettingsToolset"));
		for (const FName& PropertyName : ChangedPropertyNames)
		{
			if (FProperty* Property = FindFProperty<FProperty>(Object.GetClass(), PropertyName))
			{
				FPropertyChangedEvent ChangedEvent(Property);
				Object.PostEditChangeProperty(ChangedEvent);
			}
		}
	}

	// Saves the properties a set changed, as SSettingsEditor::HandleSettingsPropertyChanged does. A DefaultConfig object is saved one
	// member property at a time into its default config file, except that a property UpdateSinglePropertyInConfigFile can't write (an
	// array, set or map, a fixed-size array, or an element of one) saves the whole object unless ini.UseNewPropertySaving is on. Section is
	// null for a DefaultConfig object a section shows inline, which has no section of its own; the Settings editor saves those with
	// TryUpdateDefaultConfigFile.
	bool SaveChangedProperties(UObject& Object, ISettingsSection* Section, const TArray<FName>& ChangedPropertyNames, const FString& SavedWhat)
	{
		const UClass* ObjectClass = Object.GetClass();
		if (!ObjectClass->HasAnyClassFlags(CLASS_DefaultConfig))
		{
			if (!ensure(Section) || !Section->Save())
			{
				RaiseError(FString::Printf(TEXT("Failed to save %s"), *SavedWhat));
				return false;
			}
			return true;
		}

		if (Section && !Section->NotifySectionOnPropertyModified())
		{
			RaiseError(FString::Printf(TEXT("Failed to notify section property modified: %s"), *SavedWhat));
			return false;
		}

		const FString ConfigPath = FPaths::ConvertRelativePathToFull(Object.GetDefaultConfigFilename());
		const bool bIsNewFile = !IFileManager::Get().FileExists(*ConfigPath);
		// UpdateSinglePropertyInConfigFile only takes the new path for values above zero.
		const IConsoleVariable* NewPropertySavingCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("ini.UseNewPropertySaving"));
		const bool bCanUsePerPropertySaveForContainers = NewPropertySavingCVar && NewPropertySavingCVar->GetInt() > 0;
		for (const FName& PropertyName : ChangedPropertyNames)
		{
			// SetObjectProperties reports a dotted or subscripted key ("Priorities[1]", "Config.bEnabled") as written.
			const FProperty* Prop = UToolsetLibrary::FindLeadingProperty(ObjectClass, PropertyName.ToString());
			if (!ensureAlways(Prop))
			{
				RaiseError(FString::Printf(TEXT("Failed to save %s: no property for '%s'"), *SavedWhat, *PropertyName.ToString()));
				return false;
			}
			const bool bIsContainer = Prop->ArrayDim > 1 || Prop->IsA<FArrayProperty>() || Prop->IsA<FSetProperty>() || Prop->IsA<FMapProperty>();
			if (bCanUsePerPropertySaveForContainers || !bIsContainer)
			{
				Object.UpdateSinglePropertyInConfigFile(Prop, Object.GetDefaultConfigFilename());
				continue;
			}
			// Saving the whole object also saves the remaining properties.
			if (!(Section ? Section->Save() : Object.TryUpdateDefaultConfigFile()))
			{
				RaiseError(FString::Printf(TEXT("Failed to save %s"), *SavedWhat));
				return false;
			}
			break;
		}
		// As the Settings editor does, a default config file the save created is added to source control.
		if (bIsNewFile && ISourceControlModule::Get().IsEnabled() && IFileManager::Get().FileExists(*ConfigPath))
		{
			USourceControlHelpers::CheckOutOrAddFile(ConfigPath, /*bSilent=*/true);
		}
		return true;
	}

	// True when the details panel shows the object a property chain (innermost first) leads to inline: every class or struct member on
	// the way is editable, the outermost one is not hidden on a class default object, and the chain is instanced or marked EditInline.
	bool IsShownInline(const TArray<const FProperty*>& PropertyChain, const UObject& Owner)
	{
		for (const FProperty* Property : PropertyChain)
		{
			// Container elements are owned by their container property, not by a struct, and carry no edit flags of their own. A member
			// the property editor's permission list hides is hidden from reads too, as GetSectionPropertyValues hides it; the outermost
			// one is checked against the owner's own class, as the details panel does, so a derived class's list applies.
			const UStruct* OwnerStruct = Property->GetOwner<UStruct>();
			if (!OwnerStruct)
			{
				continue;
			}
			const bool bAllowed = Property == PropertyChain.Last()
				? UE::PropertyEditor::CheckCanGetProperty(&Owner, Property).IsAllowed()
				: UE::PropertyEditor::CheckCanGetProperty(OwnerStruct, Property).IsAllowed();
			if (!Property->HasAnyPropertyFlags(CPF_Edit) || !bAllowed)
			{
				return false;
			}
		}
		if (Owner.IsTemplate() && PropertyChain.Last()->HasAnyPropertyFlags(CPF_DisableEditOnTemplate))
		{
			return false;
		}
		return PropertyChain.ContainsByPredicate([](const FProperty* Property)
		{
			return Property->HasAnyPropertyFlags(CPF_InstancedReference) || Property->HasMetaData(TEXT("EditInline"));
		});
	}

	// How the details panel reaches an object it shows inline: the object that shows it, and the members, outermost first, of the
	// property path in that object that holds it (container elements left out, as the panel's property chain leaves them out).
	struct FInlineObjectLink
	{
		UObject* Owner = nullptr;
		TArray<FProperty*> Members;
	};

	// The objects a section's details show inline, as the Settings editor's details panel does: the values of object properties marked
	// EditInline or instanced, at any depth of containers and structs, and in turn the objects those show inline. Mass module settings,
	// and their processors, are class default objects of their own shown this way, so they have no section of their own.
	TMap<UObject*, FInlineObjectLink> GatherInlineObjects(UObject& SettingsObject)
	{
		TMap<UObject*, FInlineObjectLink> Found;
		TArray<UObject*> Pending = { &SettingsObject };
		while (!Pending.IsEmpty())
		{
			UObject* Owner = Pending.Pop();
			for (TPropertyValueIterator<FObjectProperty> It(Owner->GetClass(), Owner); It; ++It)
			{
				TArray<const FProperty*> PropertyChain;
				It.GetPropertyChain(PropertyChain);
				UObject* Value = IsShownInline(PropertyChain, *Owner) ? It.Key()->GetObjectPropertyValue(It.Value()) : nullptr;
				if (Value && Value != &SettingsObject && !Found.Contains(Value))
				{
					FInlineObjectLink& Link = Found.Add(Value);
					Link.Owner = Owner;
					for (int32 Index = PropertyChain.Num() - 1; Index >= 0; --Index)
					{
						if (PropertyChain[Index]->GetOwner<UStruct>())
						{
							Link.Members.Add(const_cast<FProperty*>(PropertyChain[Index]));
						}
					}
					Pending.Add(Value);
				}
			}
		}
		return Found;
	}

	// After a change to an object a section shows inline, notifies each object up to the section's own, as the details panel's
	// FPropertyNode::NotifyPostChange does: PostEditChangeChainProperty with the property chain from that object down to the changed
	// property, its active member set to the object's own member. Settings that hold others inline rebuild what they derive from them
	// this way (UMassEntitySettings rebuilds its processor list when a processor's bAutoRegisterWithProcessingPhases changes).
	void NotifyInlineObjectOwners(UObject& Object, const TMap<UObject*, FInlineObjectLink>& Links, const TArray<FName>& ChangedNames)
	{
		for (const FName& ChangedName : ChangedNames)
		{
			FProperty* ChangedProperty = UToolsetLibrary::FindLeadingProperty(Object.GetClass(), ChangedName.ToString());
			if (!ChangedProperty)
			{
				continue;
			}
			TArray<FProperty*> Chain = { ChangedProperty };
			for (const FInlineObjectLink* Link = Links.Find(&Object); Link && Link->Owner; Link = Links.Find(Link->Owner))
			{
				Chain.Insert(Link->Members, 0);
				FEditPropertyChain PropertyChain;
				for (FProperty* Property : Chain)
				{
					PropertyChain.AddTail(Property);
				}
				PropertyChain.SetActiveMemberPropertyNode(Link->Members[0]);
				PropertyChain.SetActivePropertyNode(ChangedProperty);
				FPropertyChangedEvent ChangedEvent(ChangedProperty, EPropertyChangeType::ValueSet);
				FPropertyChangedChainEvent ChainEvent(PropertyChain, ChangedEvent);
				Link->Owner->PostEditChangeChainProperty(ChainEvent);
			}
		}
	}

	FString DescribeSection(const FString& ContainerName, const FString& CategoryName, const FString& SectionName)
	{
		return FString::Printf(TEXT("%s/%s/%s"), *ContainerName, *CategoryName, *SectionName);
	}

	// True when every term appears, case-insensitively, in at least one of the fields.
	bool MatchesAllTerms(const TArray<FString>& Terms, std::initializer_list<const FString*> Fields)
	{
		for (const FString& Term : Terms)
		{
			bool bFound = false;
			for (const FString* Field : Fields)
			{
				if (Field->Contains(Term, ESearchCase::IgnoreCase))
				{
					bFound = true;
					break;
				}
			}
			if (!bFound)
			{
				return false;
			}
		}
		return true;
	}

}


// --- Private ---

TSharedPtr<ISettingsSection> UConfigSettingsToolset::FindSection(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName)
{
	ISettingsModule* SettingsModule = UE::ConfigSettingsToolset::Private::GetSettingsModule();
	if (!SettingsModule)
	{
		return nullptr;
	}
	TSharedPtr<ISettingsContainer> Container = SettingsModule->GetContainer(FName(*ContainerName));
	if (!Container.IsValid())
	{
		return nullptr;
	}
	TSharedPtr<ISettingsCategory> Category = Container->GetCategory(FName(*CategoryName));
	if (!Category.IsValid())
	{
		return nullptr;
	}
	return Category->GetSection(FName(*SectionName));
}

UObject* UConfigSettingsToolset::FindSectionInlineObject(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName,
	const FString& ObjectPath,
	bool bForEditing)
{
	using namespace UE::ConfigSettingsToolset::Private;

	const FString SectionDescription = DescribeSection(ContainerName, CategoryName, SectionName);
	TSharedPtr<ISettingsSection> Section = FindSection(ContainerName, CategoryName, SectionName);
	if (!Section.IsValid())
	{
		RaiseError(FString::Printf(TEXT("Section not found: %s"), *SectionDescription));
		return nullptr;
	}
	if (bForEditing && !Section->CanEdit())
	{
		RaiseError(FString::Printf(TEXT("Section cannot be edited: %s"), *SectionDescription));
		return nullptr;
	}
	UObject* SettingsObject = Section->GetSettingsObject().Get();
	if (!SettingsObject)
	{
		RaiseError(FString::Printf(TEXT("Section has no settings object: %s"), *SectionDescription));
		return nullptr;
	}
	// Resolved without loading: an object the section shows inline is already loaded.
	UObject* Object = FSoftObjectPath(ObjectPath).ResolveObject();
	if (!Object || !GatherInlineObjects(*SettingsObject).Contains(Object))
	{
		RaiseError(FString::Printf(TEXT("'%s' is not an object the section %s shows inline (GetSectionPropertyValues gives them as \"refPath\" values)"),
			*ObjectPath, *SectionDescription));
		return nullptr;
	}
	return Object;
}


// --- Discovery ---

TArray<FString> UConfigSettingsToolset::ListContainers()
{
	TArray<FName> Names;
	if (ISettingsModule* SettingsModule = UE::ConfigSettingsToolset::Private::GetSettingsModule())
	{
		SettingsModule->GetContainerNames(Names);
	}
	TArray<FString> Result;
	Result.Reserve(Names.Num());
	for (const FName& Name : Names)
	{
		Result.Add(Name.ToString());
	}
	Result.Sort();
	return Result;
}

TArray<FString> UConfigSettingsToolset::ListCategories(const FString& ContainerName)
{
	ISettingsModule* SettingsModule = UE::ConfigSettingsToolset::Private::GetSettingsModule();
	if (!SettingsModule)
	{
		UE::ConfigSettingsToolset::Private::RaiseError(TEXT("Settings module is not available."));
		return {};
	}
	TSharedPtr<ISettingsContainer> Container = SettingsModule->GetContainer(FName(*ContainerName));
	if (!Container.IsValid())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Container not found: %s"), *ContainerName));
		return {};
	}
	TArray<TSharedPtr<ISettingsCategory>> Categories;
	Container->GetCategories(Categories);
	TArray<FString> Result;
	Result.Reserve(Categories.Num());
	for (const TSharedPtr<ISettingsCategory>& Category : Categories)
	{
		if (Category.IsValid())
		{
			Result.Add(Category->GetName().ToString());
		}
	}
	Result.Sort();
	return Result;
}

TArray<FString> UConfigSettingsToolset::ListSections(
	const FString& ContainerName,
	const FString& CategoryName)
{
	ISettingsModule* SettingsModule = UE::ConfigSettingsToolset::Private::GetSettingsModule();
	if (!SettingsModule)
	{
		UE::ConfigSettingsToolset::Private::RaiseError(TEXT("Settings module is not available."));
		return {};
	}
	TSharedPtr<ISettingsContainer> Container = SettingsModule->GetContainer(FName(*ContainerName));
	if (!Container.IsValid())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Container not found: %s"), *ContainerName));
		return {};
	}
	TSharedPtr<ISettingsCategory> Category = Container->GetCategory(FName(*CategoryName));
	if (!Category.IsValid())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Category not found: %s/%s"), *ContainerName, *CategoryName));
		return {};
	}
	TArray<TSharedPtr<ISettingsSection>> Sections;
	Category->GetSections(Sections);
	TArray<FString> Result;
	Result.Reserve(Sections.Num());
	for (const TSharedPtr<ISettingsSection>& Section : Sections)
	{
		if (Section.IsValid())
		{
			Result.Add(Section->GetName().ToString());
		}
	}
	Result.Sort();
	return Result;
}

TArray<FConfigSettingsSearchResult> UConfigSettingsToolset::SearchSettings(const FString& Query)
{
	TArray<FString> Terms;
	Query.ParseIntoArrayWS(Terms);
	if (Terms.IsEmpty())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(TEXT("Search query cannot be empty."));
		return {};
	}
	ISettingsModule* SettingsModule = UE::ConfigSettingsToolset::Private::GetSettingsModule();
	if (!SettingsModule)
	{
		UE::ConfigSettingsToolset::Private::RaiseError(TEXT("Settings module is not available."));
		return {};
	}

	TArray<FConfigSettingsSearchResult> Results;
	TArray<FName> ContainerNames;
	SettingsModule->GetContainerNames(ContainerNames);
	for (const FName& ContainerName : ContainerNames)
	{
		TSharedPtr<ISettingsContainer> Container = SettingsModule->GetContainer(ContainerName);
		if (!Container.IsValid())
		{
			continue;
		}
		TArray<TSharedPtr<ISettingsCategory>> Categories;
		Container->GetCategories(Categories);
		for (const TSharedPtr<ISettingsCategory>& Category : Categories)
		{
			if (!Category.IsValid())
			{
				continue;
			}
			TArray<TSharedPtr<ISettingsSection>> Sections;
			Category->GetSections(Sections);
			for (const TSharedPtr<ISettingsSection>& Section : Sections)
			{
				if (!Section.IsValid())
				{
					continue;
				}
				auto AddResult = [&Results, &ContainerName, &Category, &Section](const FString& PropertyName, const FString& DisplayName,
					const FString& ConsoleVariableName)
				{
					FConfigSettingsSearchResult& Result = Results.AddDefaulted_GetRef();
					Result.ContainerName = ContainerName.ToString();
					Result.CategoryName = Category->GetName().ToString();
					Result.SectionName = Section->GetName().ToString();
					Result.PropertyName = PropertyName;
					Result.DisplayName = DisplayName;
					Result.ConsoleVariableName = ConsoleVariableName;
				};

				const FString SectionName = Section->GetName().ToString();
				const FString SectionDisplayName = Section->GetDisplayName().ToString();
				if (UE::ConfigSettingsToolset::Private::MatchesAllTerms(Terms, { &SectionName, &SectionDisplayName }))
				{
					AddResult(FString(), SectionDisplayName, FString());
				}

				const UObject* SettingsObject = Section->GetSettingsObject().Get();
				if (!SettingsObject)
				{
					continue;
				}
				for (TFieldIterator<FProperty> It(SettingsObject->GetClass()); It; ++It)
				{
					const FProperty* Property = *It;
					if (!Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_Deprecated))
					{
						continue;
					}
					const FString PropertyName = Property->GetName();
					const FString DisplayName = Property->GetDisplayNameText().ToString();
					const FString ToolTip = Property->GetToolTipText().ToString();
					const FString ConsoleVariableName = Property->GetMetaData(TEXT("ConsoleVariable"));
					if (UE::ConfigSettingsToolset::Private::MatchesAllTerms(Terms, { &PropertyName, &DisplayName, &ToolTip, &ConsoleVariableName }))
					{
						AddResult(PropertyName, DisplayName, ConsoleVariableName);
					}
				}
			}
		}
	}

	Results.Sort([](const FConfigSettingsSearchResult& A, const FConfigSettingsSearchResult& B)
	{
		if (A.ContainerName != B.ContainerName)
		{
			return A.ContainerName < B.ContainerName;
		}
		if (A.CategoryName != B.CategoryName)
		{
			return A.CategoryName < B.CategoryName;
		}
		if (A.SectionName != B.SectionName)
		{
			return A.SectionName < B.SectionName;
		}
		return A.PropertyName < B.PropertyName;
	});
	return Results;
}


// --- Schema & Values ---

FString UConfigSettingsToolset::GetSectionSchema(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName)
{
	TSharedPtr<ISettingsSection> Section = FindSection(ContainerName, CategoryName, SectionName);
	if (!Section.IsValid())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section not found: %s/%s/%s"), *ContainerName, *CategoryName, *SectionName));
		return FString();
	}
	UObject* SettingsObject = Section->GetSettingsObject().Get();
	if (!SettingsObject)
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section has no settings object (may use a custom widget): %s/%s/%s"),
				*ContainerName, *CategoryName, *SectionName));
		return FString();
	}
	return UToolsetLibrary::ListStructProperties(SettingsObject->GetClass());
}

FString UConfigSettingsToolset::GetSectionPropertyValues(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName,
	const TArray<FString>& PropertyNames)
{
	TSharedPtr<ISettingsSection> Section = FindSection(ContainerName, CategoryName, SectionName);
	if (!Section.IsValid())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section not found: %s/%s/%s"), *ContainerName, *CategoryName, *SectionName));
		return FString();
	}
	UObject* SettingsObject = Section->GetSettingsObject().Get();
	if (!SettingsObject)
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section has no settings object (may use a custom widget): %s/%s/%s"),
				*ContainerName, *CategoryName, *SectionName));
		return FString();
	}
	TArray<FName> Names;
	Names.Reserve(PropertyNames.Num());
	for (const FString& Name : PropertyNames)
	{
		Names.Add(FName(*Name));
	}
	return UToolsetLibrary::GetObjectProperties(SettingsObject, Names);
}


// --- Editing ---

bool UConfigSettingsToolset::SetSectionProperties(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName,
	const FString& PropertiesJson)
{
	TSharedPtr<ISettingsSection> Section = FindSection(ContainerName, CategoryName, SectionName);
	if (!Section.IsValid())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section not found: %s/%s/%s"), *ContainerName, *CategoryName, *SectionName));
		return false;
	}
	if (!Section->CanEdit())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section cannot be edited: %s/%s/%s"), *ContainerName, *CategoryName, *SectionName));
		return false;
	}
	UObject* SettingsObject = Section->GetSettingsObject().Get();
	if (!SettingsObject)
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section has no settings object: %s/%s/%s"), *ContainerName, *CategoryName, *SectionName));
		return false;
	}
	// Settings objects aren't created transactional, and the rollback below relies on the edit being recorded.
	SettingsObject->SetFlags(RF_Transactional);
	const FGuid PreviousUndoTransactionId = UE::ConfigSettingsToolset::Private::GetNewestUndoTransactionId();
	TArray<FName> SetPropertyNames;
	const bool bSetSuccess = UToolsetLibrary::SetObjectProperties(
		SettingsObject, PropertiesJson, SetPropertyNames, ESetObjectPropertiesFlags::None,
		TEXT("call GetSectionSchema for the full list"));
	if (!bSetSuccess)
	{
		// SetObjectProperties has already raised the error, and since nothing is left changed there is nothing to save.
		UE::ConfigSettingsToolset::Private::UndoSetProperties(*SettingsObject, PreviousUndoTransactionId);
		return false;
	}
	if (SetPropertyNames.IsEmpty())
	{
		return true;
	}
	// Checked only now so a rejected call never checks the file out.
	if (!UE::ConfigSettingsToolset::Private::CheckDefaultConfigWritable(SettingsObject))
	{
		UE::ConfigSettingsToolset::Private::UndoSetProperties(*SettingsObject, PreviousUndoTransactionId);
		return false;
	}

	return UE::ConfigSettingsToolset::Private::SaveChangedProperties(*SettingsObject, Section.Get(), SetPropertyNames,
		TEXT("section: ") + UE::ConfigSettingsToolset::Private::DescribeSection(ContainerName, CategoryName, SectionName));
}

FString UConfigSettingsToolset::GetInlineObjectSchema(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName,
	const FString& ObjectPath)
{
	const UObject* Object = FindSectionInlineObject(ContainerName, CategoryName, SectionName, ObjectPath, /*bForEditing=*/false);
	return Object ? UToolsetLibrary::ListStructProperties(Object->GetClass()) : FString();
}

FString UConfigSettingsToolset::GetInlineObjectPropertyValues(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName,
	const FString& ObjectPath,
	const TArray<FString>& PropertyNames)
{
	UObject* Object = FindSectionInlineObject(ContainerName, CategoryName, SectionName, ObjectPath, /*bForEditing=*/false);
	if (!Object)
	{
		return FString();
	}
	TArray<FName> Names;
	Names.Reserve(PropertyNames.Num());
	for (const FString& Name : PropertyNames)
	{
		Names.Add(FName(*Name));
	}
	return UToolsetLibrary::GetObjectProperties(Object, Names);
}

bool UConfigSettingsToolset::SetInlineObjectProperties(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName,
	const FString& ObjectPath,
	const FString& PropertiesJson)
{
	using namespace UE::ConfigSettingsToolset::Private;

	UObject* Object = FindSectionInlineObject(ContainerName, CategoryName, SectionName, ObjectPath, /*bForEditing=*/true);
	if (!Object)
	{
		return false;
	}
	// The Settings editor saves an object shown inline only into its default config file (TryUpdateDefaultConfigFile); one saved anywhere
	// else, or not at all, keeps an edit in memory only.
	if (!Object->GetClass()->HasAnyClassFlags(CLASS_DefaultConfig))
	{
		RaiseError(FString::Printf(TEXT("'%s' is not saved to a default config file, so its settings cannot be set"), *ObjectPath));
		return false;
	}
	// As SetSectionProperties: all or nothing, and the default config file is checked out only once something changed.
	Object->SetFlags(RF_Transactional);
	const FGuid PreviousUndoTransactionId = GetNewestUndoTransactionId();
	TArray<FName> SetPropertyNames;
	if (!UToolsetLibrary::SetObjectProperties(Object, PropertiesJson, SetPropertyNames, ESetObjectPropertiesFlags::None,
		TEXT("call GetInlineObjectSchema for the full list")))
	{
		UndoSetProperties(*Object, PreviousUndoTransactionId);
		return false;
	}
	if (SetPropertyNames.IsEmpty())
	{
		return true;
	}
	if (!CheckDefaultConfigWritable(Object))
	{
		UndoSetProperties(*Object, PreviousUndoTransactionId);
		return false;
	}
	if (!SaveChangedProperties(*Object, /*Section=*/nullptr, SetPropertyNames, FString::Printf(TEXT("'%s'"), *ObjectPath)))
	{
		UndoSetProperties(*Object, PreviousUndoTransactionId);
		return false;
	}
	// Only a change that stays is passed up: a rolled-back one leaves the owners as they were, unnotified.
	const TSharedPtr<ISettingsSection> Section = FindSection(ContainerName, CategoryName, SectionName);
	if (UObject* SettingsObject = Section.IsValid() ? Section->GetSettingsObject().Get() : nullptr)
	{
		NotifyInlineObjectOwners(*Object, GatherInlineObjects(*SettingsObject), SetPropertyNames);
	}
	return true;
}

bool UConfigSettingsToolset::SaveSection(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName)
{
	TSharedPtr<ISettingsSection> Section = FindSection(ContainerName, CategoryName, SectionName);
	if (!Section.IsValid())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section not found: %s/%s/%s"), *ContainerName, *CategoryName, *SectionName));
		return false;
	}
	if (!Section->CanSave())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section does not support saving: %s/%s/%s"), *ContainerName, *CategoryName, *SectionName));
		return false;
	}
	const UObject* SettingsObject = Section->GetSettingsObject().Get();
	if (SettingsObject && !UE::ConfigSettingsToolset::Private::CheckDefaultConfigWritable(SettingsObject))
	{
		return false;
	}
	return Section->Save();
}

bool UConfigSettingsToolset::ResetSectionToDefaults(
	const FString& ContainerName,
	const FString& CategoryName,
	const FString& SectionName)
{
	TSharedPtr<ISettingsSection> Section = FindSection(ContainerName, CategoryName, SectionName);
	if (!Section.IsValid())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section not found: %s/%s/%s"), *ContainerName, *CategoryName, *SectionName));
		return false;
	}
	if (!Section->CanResetDefaults())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(
			FString::Printf(TEXT("Section does not support reset to defaults: %s/%s/%s"), *ContainerName, *CategoryName, *SectionName));
		return false;
	}
	return Section->ResetDefaults();
}

// --- Supported Platforms ---

TArray<FString> UConfigSettingsToolset::ListAvailablePlatforms()
{
	TArray<FString> Result;
	for (const FDataDrivenPlatformInfo* PlatformInfo : FDataDrivenPlatformInfoRegistry::GetSortedPlatformInfos(EPlatformInfoType::TruePlatformsOnly))
	{
		Result.Add(PlatformInfo->IniPlatformName.ToString());
	}
	return Result;
}

TArray<FString> UConfigSettingsToolset::GetSupportedPlatforms()
{
	const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject();
	if (!Project)
	{
		UE::ConfigSettingsToolset::Private::RaiseError(TEXT("No project is loaded."));
		return {};
	}
	TArray<FString> Result;
	for (const FName& Platform : Project->TargetPlatforms)
	{
		Result.Add(Platform.ToString());
	}
	return Result;
}

void UConfigSettingsToolset::SetSupportedPlatforms(const TArray<FString>& Platforms)
{
	IProjectManager& ProjectManager = IProjectManager::Get();
	const FProjectDescriptor* Project = ProjectManager.GetCurrentProject();
	if (!Project)
	{
		UE::ConfigSettingsToolset::Private::RaiseError(TEXT("No project is loaded."));
		return;
	}

	const TArray<FName> OldPlatforms = Project->TargetPlatforms;

	// A project can already list platforms whose platform data isn't installed here, so those stay valid too.
	TArray<FString> KnownPlatforms = ListAvailablePlatforms();
	for (const FName& Platform : OldPlatforms)
	{
		KnownPlatforms.AddUnique(Platform.ToString());
	}

	TArray<FName> NewPlatforms;
	for (const FString& Platform : Platforms)
	{
		const FString* Match = KnownPlatforms.FindByPredicate(
			[&Platform](const FString& Known) { return Known.Equals(Platform, ESearchCase::IgnoreCase); });
		if (!Match)
		{
			UE::ConfigSettingsToolset::Private::RaiseError(FString::Printf(TEXT("Unknown platform '%s'. Available platforms: %s"),
				*Platform, *FString::Join(ListAvailablePlatforms(), TEXT(", "))));
			return;
		}
		NewPlatforms.AddUnique(FName(**Match));
	}
	const bool bUnchanged = OldPlatforms.Num() == NewPlatforms.Num() && !NewPlatforms.ContainsByPredicate(
		[&OldPlatforms](const FName& Platform) { return !OldPlatforms.Contains(Platform); });
	if (bUnchanged)
	{
		return;
	}

	// The project manager's platform functions write the project file without checking suppression, and there is
	// no other way to change the list, so honoring suppression means refusing the change.
	if (ProjectManager.IsSuppressingProjectFileWrite())
	{
		UE::ConfigSettingsToolset::Private::RaiseError(TEXT("Project file writes are suppressed, so supported platforms cannot be changed."));
		return;
	}

	if (!UE::ConfigSettingsToolset::Private::CheckOutIfSourceControlled(FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath())))
	{
		return;
	}

	auto ApplyPlatforms = [&ProjectManager](const TArray<FName>& PlatformsToApply)
	{
		ProjectManager.ClearSupportedTargetPlatformsForCurrentProject();
		for (const FName& Platform : PlatformsToApply)
		{
			ProjectManager.UpdateSupportedTargetPlatformsForCurrentProject(Platform, /*bIsSupported=*/true);
		}
	};
	ApplyPlatforms(NewPlatforms);

	// Those functions save too but discard the result, so save again to learn whether the change reached the
	// disk, and put the old list back in memory if it didn't.
	FText FailReason;
	if (!ProjectManager.SaveCurrentProjectToDisk(FailReason))
	{
		ApplyPlatforms(OldPlatforms);
		UE::ConfigSettingsToolset::Private::RaiseError(FString::Printf(TEXT("Project file could not be saved: %s"), *FailReason.ToString()));
	}
}

bool UConfigSettingsToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	return Provider->IsRestricted();
}
