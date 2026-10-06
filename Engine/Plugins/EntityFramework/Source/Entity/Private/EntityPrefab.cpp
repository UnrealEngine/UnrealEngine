// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefab.h"
#include "AssetRegistry/AssetData.h"
#include "Entity.h"
#include "Misc/StringOutputDevice.h"
#if WITH_EDITOR
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Deque.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "DataStorage/Handles.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "EntityPrefabAccessSpecifierAnnotation.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/ITransactionObjectAnnotation.h"
#include "Misc/PackagePath.h"
#include "Misc/PackageSegment.h"
#include "Misc/StringOutputDevice.h"
#include "SimulationEntity.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/PropertyStateTracking.h"
#include "UObject/SoftObjectPath.h"
#endif // WITH_EDITOR

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefab)

namespace EntityPrefabMetaData
{
	const FLazyName Name_EntityPrefabMetaDataAssetRegistryTag = "EntityPrefabMetaData";
	const FLazyName Name_SimulationPrefabAssetRegistryTag = "SimulationPrefab";
}

bool FEntityPrefabMetaData::TryReadFromAssetData(const FAssetData& AssetData, FEntityPrefabMetaData& OutMetaData)
{
	FString TagValue;
	if (!AssetData.GetTagValue(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve(), TagValue))
	{
		return false;
	}

	FStringOutputDevice ErrorPipe;
	if (!StaticStruct()->ImportText(*TagValue, &OutMetaData, nullptr, PPF_None, &ErrorPipe, StaticStruct()->GetName()))
	{
		UE_LOGF(LogEntity, Warning, "Could not parse the EntityPrefabMetaData tag of '%ls': %ls", *AssetData.GetObjectPathString(), *ErrorPipe);
		return false;
	}
	return true;
}

#if WITH_EDITOR

namespace EntityPrefabInternal
{
	// Builds an FVerseAccessSpecifier from EditorDataStorage representation.
	// For non-Scoped values the scope array is empty. VersePath strings are produced
	// sorted lexicographically so the resulting FVerseAccessSpecifier serializes deterministically
	// the asset registry tag we emit on save must round-trip stably
	static FVerseAccessSpecifier BuildAccessSpecifier(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		UE::Editor::DataStorage::RowHandle PrefabRow,
		EVerseAccessLevel Access,
		const FName& GrantRelationName)
	{
		using namespace UE::Editor::DataStorage;

		if (Access != EVerseAccessLevel::Scoped)
		{
			return FVerseAccessSpecifier(Access);
		}

		const RelationTypeHandle GrantRel = Storage.FindRelationType(GrantRelationName);
		if (GrantRel == InvalidRelationTypeHandle)
		{
			return FVerseAccessSpecifier(Access);
		}

		TArray<FString> ScopePaths;
		Storage.ForEachRelationObject(GrantRel, PrefabRow,
			[&Storage, &ScopePaths](RowHandle Grantee)
			{
				FString Path = GetVersePathStringForRow(Storage, Grantee);
				if (!Path.IsEmpty())
				{
					ScopePaths.Add(MoveTemp(Path));
				}
			});
		ScopePaths.Sort();
		return FVerseAccessSpecifier(Access, MoveTemp(ScopePaths));
	}

	// Pulls the prefab's current TEDS access specifiers and scoped grant set into the
	// prefab's ReadAccess / ConstructAccess UPROPERTYs so the values persist into the
	// saved asset (and feed downstream digest reflection).
	// Both UPROPERTYs update together or neither does, so we never persist Read without
	// Construct (or vice versa) if the row is only partially populated.
	static void CaptureTedsAccessSpecifiers(UEntityPrefab* Prefab)
	{
		using namespace UE::Editor::DataStorage;

		if (Prefab == nullptr || Prefab->GeneratedClass == nullptr)
		{
			return;
		}

		const UE::Core::FVersePath VersePath = Prefab->GeneratedClass->GetVersePath();
		if (!VersePath.IsValid())
		{
			return;
		}

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage == nullptr)
		{
			return;
		}

		const FString PathString = VersePath.ToString();
		const RowHandle PrefabRow = Storage->LookupMappedRow(
			VersePathMappingDomain, FMapKeyView(FStringView(PathString)));
		if (!Storage->IsRowAvailable(PrefabRow))
		{
			return;
		}

		if (!Storage->HasColumns<FVersePathAccessAuthoredTag>(PrefabRow))
		{
			// Neither axis was authored; nothing the user set to persist.
			return;
		}

		const FVersePathReadAccessColumn* ReadCol =
			Storage->GetColumn<FVersePathReadAccessColumn>(PrefabRow);
		const FVersePathConstructorAccessColumn* ConstructCol =
			Storage->GetColumn<FVersePathConstructorAccessColumn>(PrefabRow);
		if (ReadCol == nullptr || ConstructCol == nullptr)
		{
			return;
		}

		Prefab->SetReadAccess(BuildAccessSpecifier(
			*Storage, PrefabRow, ReadCol->ReadAccess, VersePathGrantsReadAccessRelationName));
		Prefab->SetConstructAccess(BuildAccessSpecifier(
			*Storage, PrefabRow, ConstructCol->ConstructorAccess, VersePathGrantsConstructionAccessRelationName));
	}

	bool IsObjectConcrete(UObject& RootObject, TSet<UObject*>& VisitedObjects)
	{
		bool bIsConcrete = true;

		RootObject.GetClass()->Visit(&RootObject, [&RootObject, &bIsConcrete, &VisitedObjects](const FPropertyVisitorContext& Context)->EPropertyVisitorControlFlow
			{
				const FPropertyVisitorPath& Path = Context.Path;
				const FPropertyVisitorData& Data = Context.Data;

				const FPropertyVisitorInfo& Top = Path.Top();
				const FProperty* Property = Top.Property;
				const int32 Index = Top.Index;

				// Skip if property isn't valid
				if (!Property)
				{
					return EPropertyVisitorControlFlow::StepOver;
				}

				// Skip private/protected native properties - Note for entities this includes the Entities and Components arrays
				const bool bIsNativePrivateOrProtected = (Property->GetPropertyFlags() & (CPF_NativeAccessSpecifierPrivate | CPF_NativeAccessSpecifierProtected)) != 0;
				if (bIsNativePrivateOrProtected)
				{
					const FName PropertyName_OwnedEntities(TEXT("OwnedEntities"));
					const FName PropertyName_Components(TEXT("Components"));

					// Special case for the Entities and Components properties because otherwise we can't recurse
					const FName PropertyName = Property->GetFName();
					if (PropertyName != PropertyName_OwnedEntities && PropertyName != PropertyName_Components)
					{
						return EPropertyVisitorControlFlow::StepOver;
					}
				}

				// Ensure we don't end up looping back on ourselves
				if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Property))
				{
					if (UObject* PropertyObject = ObjectProperty->GetObjectPropertyValue(Data.PropertyData))
					{
						bool bWasAlreadyInSet = false;
						VisitedObjects.Add(PropertyObject, &bWasAlreadyInSet);

						if (bWasAlreadyInSet)
						{
							return EPropertyVisitorControlFlow::StepOver;
						}

						if (!PropertyObject->IsIn(&RootObject))
						{
							return EPropertyVisitorControlFlow::StepOver;
						}
					}
				}

				// Skip if parent type is invalid
				const UStruct* ParentType = Path.Top().ParentStructType;
				if (!Data.ParentStructData)
				{
					return EPropertyVisitorControlFlow::StepOver;
				}

				// Seems like ParentType can be null for array entries? We need ParentType to be able to check FInitializedPropertyValueState
				if (!ParentType && Top.Index != -1)
				{
					return EPropertyVisitorControlFlow::StepInto;
				}

				// We need ParentType to be able to construct FInitializedPropertyValueState
				if (!ParentType)
				{
					return EPropertyVisitorControlFlow::StepInto;
				}

				// If any property is unset then consider prefab to not be concrete
				const bool bIsSet = UE::FInitializedPropertyValueState(ParentType, Data.ParentStructData).IsSet(Property);
				bIsConcrete &= bIsSet;

				// If concrete then keep going
				if (bIsConcrete)
				{
					// Do not step into optional properties, because then we'll step into an object without a valid ParentType and we won't be able to check if it's set
					// We've already confirmed whether or not the optional property is set at this point anyway, so we don't solve anything by recursing further
					if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
					{
						return EPropertyVisitorControlFlow::StepOut;
					}

					return EPropertyVisitorControlFlow::StepInto;
				}

				// Otherwise, we've proven that the prefab is not concrete and don't need to go any further
				return EPropertyVisitorControlFlow::Stop;
			});

		return bIsConcrete;
	}

	bool IsGeneratedClassConcrete(const UEntityPrefab& Prefab)
	{
		if (Prefab.GeneratedClass)
		{
			if (verse::entity* EntityCDO = Cast<verse::entity>(Prefab.GeneratedClass->GetDefaultObject()))
			{
				TSet<UObject*> VisitedObjects{ EntityCDO };
				return IsObjectConcrete(*EntityCDO, VisitedObjects);
			}
		}
		return false;
	}

	// Reads the concrete flag the prefab's package header was saved with, which is what the asset registry
	// reports for the prefab while it is not loaded. A header without the tag reads as not concrete, exactly as
	// the registry reports it. Unset when there is no header to read.
	TOptional<bool> ReadIsConcreteFromPackageHeader(const UEntityPrefab& Prefab)
	{
		const UPackage* Package = Prefab.GetPackage();
		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (!Package || Package->GetLoadedPath().IsEmpty() || !AssetRegistry)
		{
			return NullOpt;
		}

		// The registry's on-disk entry is the scanned header, so only an unscanned package needs the file read
		FAssetData AssetData = AssetRegistry->GetAssetByObjectPath(FSoftObjectPath(&Prefab), /*bIncludeOnlyOnDiskAssets*/ true);
		if (!AssetData.IsValid())
		{
			IAssetRegistry::FLoadPackageRegistryData Header;
			AssetRegistry->LoadPackageRegistryData(Package->GetLoadedPath().GetLocalFullPath(EPackageSegment::Header), Header);
			if (const FAssetData* Found = Header.Data.FindByPredicate([&Prefab](const FAssetData& Data) { return Data.AssetName == Prefab.GetFName(); }))
			{
				AssetData = *Found;
			}
		}
		if (!AssetData.IsValid())
		{
			UE_LOGF(LogEntity, Warning, "No package header entry found for prefab '%ls' to read its concrete flag from", *Prefab.GetPathName());
			return NullOpt;
		}

		FEntityPrefabMetaData MetaData;
		return FEntityPrefabMetaData::TryReadFromAssetData(AssetData, MetaData) && MetaData.bIsConcrete;
	}

	static bool bDetectStrayPackageObjectsOnLoad = true;
	static FAutoConsoleVariableRef CVarDetectStrayPackageObjectsOnLoad(
		TEXT("EntityPrefab.DetectStrayPackageObjectsOnLoad"),
		bDetectStrayPackageObjectsOnLoad,
		TEXT("Whether a loading entity prefab looks for other prefabs and generated classes embedded in its package and warns about them."));

	static void WarnAboutStrayPackageObjects(const UEntityPrefab& Prefab)
	{
		if (!bDetectStrayPackageObjectsOnLoad)
		{
			return;
		}

		for (const UObject* StrayObject : Prefab.FindStrayPackageObjects())
		{
			UE_LOGF(LogEntity, Warning, "Prefab '%ls' package contains stray object '%ls' of class '%ls', which can break cooking and loading of the project. To fix it, duplicate this prefab, delete the original, then rename the duplicate back to the original name.",
				*Prefab.GetPathName(), *StrayObject->GetName(), *StrayObject->GetClass()->GetName());
		}
	}
}

void UEntityPrefab::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

	Context.AddTag(GetPrefabMetaDataTag());

	if (const UClass* Class = GeneratedClass.Get())
	{
		if (Cast<verse::simulation_entity>(Class->GetDefaultObject()))
		{
			FAssetRegistryTag Tag;
			Tag.Name = EntityPrefabMetaData::Name_SimulationPrefabAssetRegistryTag;
			Tag.Value = "True";
			Context.AddTag(MoveTemp(Tag));
		}
	}
}

bool UEntityPrefab::IsPackageMainAsset(FName AssetName, FName PackageName)
{
	return AssetName == FPackageName::GetShortFName(PackageName);
}

TArray<UObject*> UEntityPrefab::FindStrayPackageObjects() const
{
	TArray<UObject*> StrayObjects;

	const UPackage* Package = GetPackage();
	if (Package == nullptr || Package == GetTransientPackage() || GeneratedClass == nullptr)
	{
		return StrayObjects;
	}

	// Only the prefab the package is named after owns it: an embedded prefab would otherwise see the owner's class as stray
	if (!IsPackageMainAsset(GetFName(), Package->GetFName()))
	{
		return StrayObjects;
	}

	TArray<UObject*> PackageObjects;
	GetObjectsWithPackage(Package, PackageObjects, EGetObjectsFlags::IncludeNestedObjects, RF_Transient, EInternalObjectFlags::Garbage);
	for (UObject* Object : PackageObjects)
	{
		const bool bIsOtherBlueprint = Object != this && Object->IsA<UBlueprint>();
		const bool bIsOtherGeneratedClass = Object != GeneratedClass.Get() && Object != SkeletonGeneratedClass.Get() && Object->IsA<UBlueprintGeneratedClass>();
		if (bIsOtherBlueprint || bIsOtherGeneratedClass)
		{
			StrayObjects.Add(Object);
		}
	}
	return StrayObjects;
}


bool UEntityPrefab::IsConcrete() const
{
	return bIsConcreteAtLastSave.IsSet() ? bIsConcreteAtLastSave.GetValue() : EntityPrefabInternal::IsGeneratedClassConcrete(*this);
}

EBlueprintCompileOptions UEntityPrefab::GetDefaultCompileOptions() const
{
	return EBlueprintCompileOptions::IncludeCDOInReferenceReplacement | EBlueprintCompileOptions::UseDeltaSerializationDuringReinstancing | EBlueprintCompileOptions::DisableNativePropertyInitFastPath;
}

void UEntityPrefab::PostLoad()
{
	Super::PostLoad();

	EntityPrefabInternal::WarnAboutStrayPackageObjects(*this);

	if (!bIsConcreteAtLastSave.IsSet())
	{
		bIsConcreteAtLastSave = EntityPrefabInternal::ReadIsConcreteFromPackageHeader(*this);
	}
}

void UEntityPrefab::PreSaveRoot(FObjectPreSaveRootContext ObjectSaveContext)
{
	// GIsEditor gates execution because the TEDS state is only populated in interactive
	// editor sessions where the prefab editor has run.
	if (GIsEditor)
	{
		EntityPrefabInternal::CaptureTedsAccessSpecifiers(this);
	}

	if (!ObjectSaveContext.IsCooking() && !ObjectSaveContext.IsFromAutoSave())
	{
		FKismetEditorUtilities::CompileBlueprint(this, EBlueprintCompileOptions::SkipSave);

		// Set before the exports serialize so the file and its header tag carry the same value
		IsConcreteBeforeSave = bIsConcreteAtLastSave;
		bIsConcreteAtLastSave = EntityPrefabInternal::IsGeneratedClassConcrete(*this);

		// Update thumbnail in content browser
		if (GetOutermost()->IsDirty())
		{
			if (UThumbnailManager* const Manager = UThumbnailManager::TryGet())
			{
				Manager->GetOnThumbnailDirtied().Broadcast(this);
			}
		}
	}
}

UObject::FAssetRegistryTag UEntityPrefab::GetPrefabMetaDataTag() const
{
	FEntityPrefabMetaData MetaData;
	MetaData.bIsConcrete = IsConcrete();
	MetaData.ReadAccess = ReadAccess;
	MetaData.ConstructAccess = ConstructAccess;

	FString Value;
	FEntityPrefabMetaData::StaticStruct()->ExportText(Value, &MetaData, &MetaData, nullptr, 0, nullptr);

	return FAssetRegistryTag(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve(), MoveTemp(Value), FAssetRegistryTag::TT_Hidden);
}

void UEntityPrefab::PostSaveRoot(FObjectPostSaveRootContext ObjectSaveContext)
{
	Super::PostSaveRoot(ObjectSaveContext);

	// Same condition PreSaveRoot captured under
	if (!ObjectSaveContext.IsCooking() && !ObjectSaveContext.IsFromAutoSave() && !ObjectSaveContext.SaveSucceeded())
	{
		bIsConcreteAtLastSave = IsConcreteBeforeSave;
	}
	IsConcreteBeforeSave.Reset();
}

void UEntityPrefab::GeneratedClassPreSaveRoot(FObjectPreSaveRootContext ObjectSaveContext)
{
	if (verse::entity* CDOEntity = Cast<verse::entity>(GeneratedClass->GetDefaultObject()))
	{
		CDOEntity->PreSaveFromRoot(ObjectSaveContext);
	}	
}

void UEntityPrefab::GeneratedClassPostSaveRoot(FObjectPostSaveRootContext ObjectSaveContext)
{
	if (verse::entity* CDOEntity = Cast<verse::entity>(GeneratedClass->GetDefaultObject()))
	{
		CDOEntity->PostSaveFromRoot(ObjectSaveContext);
	}
}

TSharedPtr<ITransactionObjectAnnotation> UEntityPrefab::FactoryTransactionAnnotation(const ETransactionAnnotationCreationMode InCreationMode) const
{
	if (InCreationMode == ETransactionAnnotationCreationMode::DefaultInstance)
	{
		return MakeShared<FAccessSpecifierAnnotation>();
	}
	return MakeShared<FAccessSpecifierAnnotation>(*this);
}

void UEntityPrefab::PostEditUndo(TSharedPtr<ITransactionObjectAnnotation> TransactionAnnotation)
{
	if (TransactionAnnotation.IsValid())
	{
		static_cast<const FAccessSpecifierAnnotation*>(TransactionAnnotation.Get())->Restore(*this);
	}
	Super::PostEditUndo(TransactionAnnotation);
}


#endif // WITH_EDITOR
