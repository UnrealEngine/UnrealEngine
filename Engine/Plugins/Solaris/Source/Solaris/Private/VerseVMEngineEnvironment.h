// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "VerseVM/VVMEngineEnvironment.h"
#include "Containers/StringView.h"
#include "Templates/SharedPointer.h"
#include "VerseVM/VVMPersistence.h"

class UStruct;

class FVerseVMEngineEnvironment : public Verse::IEngineEnvironment
{
public:
	AUTORTFM_DISABLE FVerseVMEngineEnvironment();
	virtual ~FVerseVMEngineEnvironment();

#if WITH_VERSE_BPVM
	virtual void AddPersistentVars(UObject* Object, const TArray<FVersePersistentVar>& Vars) override;
#endif

	virtual TSharedRef<Verse::IVersePersistence> GetPersistence() override;

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	virtual bool FitsInPlayerMap(Verse::VValue Value) override;
	
	virtual bool IsValidWeakMapKey(Verse::VValue Value) override;
#endif

	virtual void AddSessionVars(UObject* Object, const TArray<FVerseSessionVar>& Vars) override;

	virtual void ArchiveType(FStructuredArchive::FSlot Slot, UE::Verse::FRuntimeType*& Type) override;
	virtual UE::Verse::FRuntimeType* ImportRuntimeTypeFromText(const TCHAR*& InputCursor, FOutputDevice* ErrorText) override;
	virtual void ExportRuntimeTypeToText(FString& OutputString, UE::Verse::FRuntimeType& Type) override;

#if WITH_VERSE_BPVM
	virtual void TryBindVniType(UField* Type) override;
#endif
#if !WITH_VERSE_BPVM || defined(__INTELLISENSE__)
	AUTORTFM_DISABLE virtual FProperty* CreateProperty(Verse::FAllocationContext Context, UPackage* Package, UStruct* Struct, FUtf8StringView PropertyName, FUtf8StringView CRCPropertyName, Verse::VValue Type, bool bIsNative, bool bIsInstanced) override;
	AUTORTFM_DISABLE virtual FProperty* CreateLegacyProperty(Verse::FAllocationContext Context, FVRestValueProperty* Property) override;
	AUTORTFM_DISABLE virtual bool ValidateProperty(Verse::FAllocationContext Context, const FName& Name, Verse::VType* Type, const FProperty* ExistingProperty, bool bIsNative, bool bIsInstanced) override;
	virtual void TryBindVniType(Verse::VPackage* Scope, UStruct* Struct) override;
	virtual void TryBindVniModule(Verse::VPackage* Scope, const FTopLevelAssetPath& Path) override;
	virtual UPackage* CreateUPackage(Verse::FAllocationContext Context, const TCHAR* PackageName) override;
#endif

private:
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	Verse::IVersePersistence::TPersistablePredicateVM FitsInPlayerMapPredicate;
#endif
};
