// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySerializationTestHelpers.h"

#if WITH_AUTOMATION_WORKER && WITH_EDITOR

#include "Containers/Array.h"
#include "Exporters/Exporter.h"
#include "Factories.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

#include <atomic>

namespace EntitySerializationTestHelpers
{
	static FString GetUniquePackageName(const FString& BaseName)
	{
		static std::atomic<int32> Counter{0};
		return FString::Printf(TEXT("/Temp/EntitySerializationTest/%s%i"), *BaseName, Counter++);
	}

	class FGenericObjectFactory : public FCustomizableTextObjectFactory
	{
	public:
		FGenericObjectFactory() : FCustomizableTextObjectFactory(GWarn) {}

		virtual bool CanCreateClass(UClass* ObjectClass, bool& bOmitSubObjs) const override { return true; }
		virtual void ProcessConstructedObject(UObject* NewObject) override
		{
			if (!RootObject)
			{
				RootObject = NewObject;
			}
		}
		virtual void UpdateObjectName(UClass* ObjectClass, UObject* InParent, FName& InOutObjName) override
		{
			if (!RootObject)
			{
				if (StaticFindObjectFast(nullptr, InParent, InOutObjName, EFindObjectFlags::None))
				{
					InOutObjName = MakeUniqueObjectName(InParent, ObjectClass, InOutObjName);
				}
			}
		}
		UObject* RootObject = nullptr;
	};
} // EntitySerializationTestHelpers

TObjectPtr<UObject> FEntitySerializationTestHelpers::PIEDuplicatedObject;

FString FEntitySerializationTestHelpers::SaveObjectToPackage(UObject& ObjectToSave)
{
	const FString PackageName = EntitySerializationTestHelpers::GetUniquePackageName(ObjectToSave.GetName());
	UPackage* Package = CreatePackage(*PackageName);
	checkf(Package, TEXT("Expected the package to be created"));

	// Duplicate directly into the target package instead of Rename, because verse::entity::Rename
	// asserts that the entity must not be in a parent entity's owned-entity list — which is always
	// true for live world entities (outer = LevelEntity) and for duplicates whose sub-entities
	// were registered during PostDuplicate.
	UObject* DuplicatedObject = StaticDuplicateObject(&ObjectToSave, Package, ObjectToSave.GetFName(), RF_AllFlags, nullptr, EDuplicateMode::Normal);

	FSavePackageArgs SaveArgs;
	// Use RF_NoFlags so that the explicit Asset parameter (DuplicatedObject) is used as the save
	// root, rather than scanning the package for RF_Public objects. verse::entity cannot have
	// RF_Public (the constructor ensureMsgfs against it), so RF_Public here would harvest nothing.
	SaveArgs.TopLevelFlags = RF_NoFlags;
	SaveArgs.bWarnOfLongFilename = false;
	SaveArgs.bSlowTask = false;

	// PackageName starts with '/' (e.g. "/Temp/EntitySerializationTest/Foo0").
	// FPaths::Combine strips the leading slash correctly when combining with ProjectSavedDir().
	const FString PackageFilename = FPaths::Combine(FPaths::ProjectSavedDir(), PackageName.Mid(1)) + TEXT(".uasset");

	// Ensure the output directory exists before saving.
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(PackageFilename), true);

	const FSavePackageResultStruct Result = UPackage::Save(Package, DuplicatedObject, *PackageFilename, SaveArgs);
	return Result.IsSuccessful() && IFileManager::Get().FileExists(*PackageFilename) ? PackageFilename : FString();
}

UObject* FEntitySerializationTestHelpers::LoadObjectFromPackage(const FString& Filename, const FString& NewObjectName)
{
	UPackage* LoadedPackage = LoadPackage(nullptr, *Filename, LOAD_Quiet);
	if (!LoadedPackage)
	{
		return nullptr;
	}

	TArray<UObject*> RootObjects;
	GetObjectsWithOuter(LoadedPackage, RootObjects, EGetObjectsFlags::None);
	RootObjects.RemoveAllSwap([](UObject* Obj) { return !Obj; });

	if (UObject* LoadedObject = RootObjects.Num() == 1 ? RootObjects[0] : nullptr)
	{
		LoadedObject->Rename(*NewObjectName, nullptr, REN_DoNotDirty | REN_NonTransactional | REN_DontCreateRedirectors | REN_AllowPackageLinkerMismatch);
		return LoadedObject;
	}
	return nullptr;
}

FString FEntitySerializationTestHelpers::SaveObjectToT3DString(UObject& ObjectToSave)
{
	FStringOutputDevice Out;
	// Pass ObjectToSave as the ExportRootScope so that sub-object properties referencing
	// the entity itself (e.g. component.Entity back-reference) are exported relative to
	// the root, not as fully-qualified private-world paths, which would produce
	// "Illegal TEXT reference to a private object in external package" warnings on import.
	UExporter::ExportToOutputDevice(nullptr, &ObjectToSave, nullptr, Out, TEXT("copy"), 0, PPF_DeepCompareInstances | PPF_ExportsNotFullyQualified, false, &ObjectToSave);
	return Out;
}

UObject* FEntitySerializationTestHelpers::LoadObjectFromT3DString(const FString& PasteString, const FString& /*NewObjectName*/)
{
	EntitySerializationTestHelpers::FGenericObjectFactory Factory;
	// Do not pass RF_Public: entities and components must not be created public
	// (verse::entity and verse::component both ensureMsgf on RF_Public at construction time).
	Factory.ProcessBuffer(GetTransientPackage(), RF_MarkAsRootSet, *PasteString);
	if (Factory.RootObject)
	{
		// RF_MarkAsRootSet is consumed at construction and only RemoveFromRoot unroots the object.
		Factory.RootObject->RemoveFromRoot();
	}
	return Factory.RootObject;
}

FString FEntitySerializationTestHelpers::SaveObjectForPIEDuplication(UObject& ObjectToSave)
{
	PIEDuplicatedObject = StaticDuplicateObject(&ObjectToSave, GetTransientPackage(), NAME_None, RF_AllFlags, nullptr, EDuplicateMode::PIE);
	// If the original object doesn't use UE's FOverridableManager (e.g. verse entities that
	// have their own overridable system), the PIE duplicate must not have it enabled either.
	// Without this, FOverridableManager may be inherited from the class CDO and then resets
	// instance property values (like InternalTags) back to CDO values, losing runtime changes
	// such as RemoveAllTags that were applied directly to the instance.
	if (!FOverridableManager::Get().IsEnabled(&ObjectToSave))
	{
		FOverridableManager::Get().Disable(PIEDuplicatedObject, true);
	}
	return PIEDuplicatedObject->GetName();
}

UObject* FEntitySerializationTestHelpers::LoadObjectForPIEDuplication(const FString& ObjectNameToDuplicate, const FString& NewObjectName)
{
	checkf(IsValid(PIEDuplicatedObject) && PIEDuplicatedObject->GetName() == ObjectNameToDuplicate, TEXT("Wrong expected object to duplicate"));
	// The reloaded object reuses a fixed name in the transient package,
	// so an uncollected one from an earlier test has to be moved aside first.
	if (UObject* StaleObject = StaticFindObjectFast(UObject::StaticClass(), GetTransientPackage(), FName(*NewObjectName)))
	{
		StaleObject->Rename(nullptr, nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	}
	UObject* DuplicatedObject = StaticDuplicateObject(PIEDuplicatedObject, GetTransientPackage(), *NewObjectName, RF_AllFlags, nullptr, EDuplicateMode::PIE);
	if (!FOverridableManager::Get().IsEnabled(PIEDuplicatedObject))
	{
		FOverridableManager::Get().Disable(DuplicatedObject, true);
	}
	return DuplicatedObject;
}

FString FEntitySerializationTestHelpers::SaveObjectWithNormalDuplication(UObject& ObjectToSave)
{
	UObject* Duplicate = StaticDuplicateObject(&ObjectToSave, GetTransientPackage(), NAME_None, RF_AllFlags, nullptr, EDuplicateMode::Normal);
	return SaveObjectToPackage(*Duplicate);
}

UObject* FEntitySerializationTestHelpers::LoadObjectFromNormalDuplication(const FString& Filename, const FString& NewObjectName)
{
	return LoadObjectFromPackage(Filename, NewObjectName);
}

#endif // WITH_AUTOMATION_WORKER && WITH_EDITOR
