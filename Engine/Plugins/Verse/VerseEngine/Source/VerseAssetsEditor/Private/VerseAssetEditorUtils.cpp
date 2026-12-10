// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseAssetEditorUtils.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Assets/AssetTypes.h"
#include "Assets/VerseMaterialReflection.h"
#include "Colors/VerseColor.h"
#include "Engine/Blueprint.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/ScopeExit.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "UObject/OverridableManager.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/PropertyOptional.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectHash.h"
#include "VerseString.h"
#include "VerseVM/VVMNames.h"

#define LOCTEXT_NAMESPACE "VerseAssetEditorUtils"

namespace UE::VerseAssetsEditor
{
	namespace Private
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

		/**
		 * The asset a Verse asset class is bound to, read from its class default object.  A reflected class includes
		 * an asset path, while a base class such as verse::material or verse::texture has none, which is how
		 * FindUnreflectedVerseAssetClass recognizes an unreflected class.
		 *
		 * Falls back to MaterialPath if the verse::asset's object path is missing.  The object path is initialized in a
		 * deferred Tick, so a CDO observed before that Tick only has MaterialPath set, which is always the case straight
		 * after the Verse compile that first generates the class.
		 */
		static FSoftObjectPath GetBoundAssetPath(const verse::asset& ClassDefaultObject)
		{
			const FSoftObjectPath& AssetPath = ClassDefaultObject.GetSoftObjectPath();
			if (!AssetPath.IsNull())
			{
				return AssetPath;
			}

			if (const verse::material* MaterialDefaultObject = Cast<verse::material>(&ClassDefaultObject))
			{
				const FString MaterialPath = VerseStringToFString(MaterialDefaultObject->MaterialPath.Get());
				if (!MaterialPath.IsEmpty())
				{
					return FSoftObjectPath(MaterialPath);
				}
			}

			return FSoftObjectPath();
		}

		/** The class default object of a Verse asset class that can wrap assets Verse doesn't declare, or null when the class can't. */
		static const verse::asset* GetWrapperBaseDefaultObject(const UClass* VerseAssetBaseClass)
		{
			if (VerseAssetBaseClass == nullptr || VerseAssetBaseClass->HasAnyClassFlags(CLASS_Abstract | CLASS_NewerVersionExists))
			{
				return nullptr;
			}
			const verse::asset* BaseCDO = Cast<verse::asset>(VerseAssetBaseClass->GetDefaultObject());
			return BaseCDO && GetBoundAssetPath(*BaseCDO).IsNull() ? BaseCDO : nullptr;
		}

		/**
		 * A reflected class's parameters keyed by the unqualified name.  Matching on that rather than on the mangled FName
		 * generated for interfaces, as the same interface member on two different materials can carry a different CRC.  Or
		 * the user may be swapping between materials with the same named parameters where one is from an interface, and
		 * the other is not, and we'd like that to work too.
		 *
		 * Duplicate parameter names across interfaces are ambiguous, and dropped rather than guessed at.
		 */
		static TMap<FName, const FProperty*> GatherParamsByPublicName(const UClass* Class)
		{
			TMap<FName, const FProperty*> ByName;
			TSet<FName> AmbiguousNames;
			for (TFieldIterator<FProperty> It(Class); It; ++It)
			{
				const FProperty* Property = *It;

				// Same filter as used in AddMaterialParamRows and VerseAssetClassHasEditableParams.
				const FName PublicName = verse::MaterialReflection::GetMaterialParamPublicName(Property);
				if (PublicName.IsNone() || AmbiguousNames.Contains(PublicName))
				{
					continue;
				}

				if (ByName.Contains(PublicName))
				{
					AmbiguousNames.Add(PublicName);
					ByName.Remove(PublicName);
					continue;
				}

				ByName.Add(PublicName, Property);
			}

			return ByName;
		}

		/** Whether AssetPath lives in a mount with a Verse path. */
		static bool IsInVersePathMount(const FSoftObjectPath& AssetPath)
		{
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPluginFromPath(AssetPath.GetLongPackageName());
			return Plugin.IsValid() && !Plugin->GetVersePath().IsEmpty();
		}
	}

	UClass* GetVerseAssetBaseClass(UClass* DeclaredClass)
	{
		return verse::asset::StaticClass()->IsChildOf(DeclaredClass) ? verse::asset::StaticClass() : DeclaredClass;
	}

	void ExpandVerseAssetBaseClasses(TConstArrayView<TObjectKey<UClass>> BaseClasses, TArray<UClass*>& OutAllClasses)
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

	void GetVerseAssetClassesImplementing(const UClass* Interface, TArray<TObjectKey<UClass>>& OutBaseClasses, TArray<UClass*>& OutAllClasses)
	{
		if (Interface == nullptr)
		{
			return;
		}

		TArray<UClass*> CandidateClasses;
		GetDerivedClasses(verse::asset::StaticClass(), CandidateClasses);

		for (UClass* CandidateClass : CandidateClasses)
		{
			if (!CandidateClass->ImplementsInterface(Interface))
			{
				continue;
			}

			OutAllClasses.Add(CandidateClass);

			const UClass* SuperClass = CandidateClass->GetSuperClass();
			if (!SuperClass || !SuperClass->ImplementsInterface(Interface))
			{
				OutBaseClasses.Add(CandidateClass);
			}
		}
	}

	TMap<FString, TObjectKey<UClass>> MakeAssetPathToVerseClassMap(TConstArrayView<UClass*> VerseAssetClasses)
	{
		// TODO: Replace with a verse side util that takes an asset path and returns a verse type if possible
		TMap<FString, TObjectKey<UClass>> AssetPathToVerseClass;
		for (UClass* VerseAssetClass : VerseAssetClasses)
		{
			verse::asset* AssetClassCDO = VerseAssetClass->GetDefaultObject<verse::asset>();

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

			if (!AssetPath.IsEmpty())
			{
				AssetPathToVerseClass.Add(MoveTemp(AssetPath), VerseAssetClass);
			}
		}
		return AssetPathToVerseClass;
	}

	UClass* FindVerseAssetClass(
		const FAssetData& AssetData,
		TConstArrayView<TObjectKey<UClass>> BaseClasses,
		const TMap<FString, TObjectKey<UClass>>& AssetPathToVerseClass)
	{
		// We need to check the class of the selected asset and all its base classes against the accepted Verse types
		if (const TObjectKey<UClass>* FoundAssetClass = AssetPathToVerseClass.Find(AssetData.GetSoftObjectPath().ToString()))
		{
			return FoundAssetClass->ResolveObjectPtr();
		}

		for (const TObjectKey<UClass>& ClassKey : BaseClasses)
		{
			UClass* VerseAssetBaseClass = ClassKey.ResolveObjectPtr();
			if (VerseAssetBaseClass
				&& VerseAssetBaseClass->GetDefaultObject<verse::asset>()->IsAssetDataSupported(AssetData))
			{
				return VerseAssetBaseClass;
			}
		}
		return nullptr;
	}

	UClass* FindVerseAssetClass(const FAssetData& AssetData, UClass* DeclaredClass)
	{
		const TArray<TObjectKey<UClass>> BaseClasses = { GetVerseAssetBaseClass(DeclaredClass) };
		TArray<UClass*> AllClasses;
		ExpandVerseAssetBaseClasses(BaseClasses, AllClasses);
		return FindVerseAssetClass(AssetData, BaseClasses, MakeAssetPathToVerseClassMap(AllClasses));
	}

	UClass* FindReflectedVerseAssetClass(const UClass* BaseVerseAssetClass, const FSoftObjectPath& AssetPath)
	{
		if (BaseVerseAssetClass == nullptr || AssetPath.IsNull())
		{
			return nullptr;
		}

		// The base itself is a candidate too, for a property typed as one specific asset's class
		TArray<UClass*> CandidateClasses;
		GetDerivedClasses(BaseVerseAssetClass, CandidateClasses);
		CandidateClasses.Add(const_cast<UClass*>(BaseVerseAssetClass));

		for (UClass* CandidateClass : CandidateClasses)
		{
			// Abstract and superseded classes are never what a wrapper should be built from
			if (CandidateClass->HasAnyClassFlags(CLASS_Abstract | CLASS_NewerVersionExists))
			{
				continue;
			}

			const verse::asset* CandidateCDO = Cast<verse::asset>(CandidateClass->GetDefaultObject(/*bCreateIfNeeded*/ false));
			if (CandidateCDO == nullptr)
			{
				continue;
			}

			// Compare as paths rather than strings, as the two routes in GetBoundAssetPath are not guaranteed to be
			// spelled identically
			if (Private::GetBoundAssetPath(*CandidateCDO) == AssetPath)
			{
				return CandidateClass;
			}
		}

		return nullptr;
	}

	UClass* FindReflectedVerseAssetClass(TConstArrayView<TObjectKey<UClass>> BaseClasses, const FSoftObjectPath& AssetPath)
	{
		for (const TObjectKey<UClass>& ClassKey : BaseClasses)
		{
			if (UClass* ReflectedClass = FindReflectedVerseAssetClass(ClassKey.ResolveObjectPtr(), AssetPath))
			{
				return ReflectedClass;
			}
		}

		return nullptr;
	}

	UClass* FindUnreflectedVerseAssetClass(const FAssetData& AssetData, TConstArrayView<TObjectKey<UClass>> BaseClasses)
	{
		if (UClass* VerseAssetBaseClass = FindUnreflectedVerseAssetBaseClass(AssetData, BaseClasses))
		{
			return VerseAssetBaseClass;
		}

		// In cases where no base class could be found (e.g. an interface-typed property), the reflected class must be returned.
		return FindReflectedVerseAssetClass(BaseClasses, AssetData.GetSoftObjectPath());
	}

	UClass* FindUnreflectedVerseAssetBaseClass(const FAssetData& AssetData, TConstArrayView<TObjectKey<UClass>> BaseClasses)
	{
		for (const TObjectKey<UClass>& ClassKey : BaseClasses)
		{
			UClass* VerseAssetBaseClass = ClassKey.ResolveObjectPtr();
			const verse::asset* BaseCDO = Private::GetWrapperBaseDefaultObject(VerseAssetBaseClass);
			if (BaseCDO && BaseCDO->IsAssetDataSupported(AssetData))
			{
				return VerseAssetBaseClass;
			}
		}
		return nullptr;
	}

	void GetVerseAssetRootClasses(TConstArrayView<TObjectKey<UClass>> BaseClasses, TArray<FTopLevelAssetPath>& OutAssetClasses)
	{
		for (const TObjectKey<UClass>& ClassKey : BaseClasses)
		{
			const UClass* BaseClass = ClassKey.ResolveObjectPtr();
			const verse::asset* BaseCDO = BaseClass && !BaseClass->HasAnyClassFlags(CLASS_NewerVersionExists) ? Cast<verse::asset>(BaseClass->GetDefaultObject()) : nullptr;
			const UClass* AssetClass = BaseCDO ? BaseCDO->GetAssetClass() : nullptr;
			if (AssetClass == nullptr)
			{
				continue;
			}

			OutAssetClasses.AddUnique(AssetClass->GetClassPathName());
			if (AssetClass->IsChildOf<UClass>())
			{
				OutAssetClasses.AddUnique(UBlueprint::StaticClass()->GetClassPathName());
			}
		}
	}

	UClass* FindUnreflectedVerseAssetClass(const FAssetData& AssetData, UClass* DeclaredClass)
	{
		const TArray<TObjectKey<UClass>> BaseClasses = { GetVerseAssetBaseClass(DeclaredClass) };
		return FindUnreflectedVerseAssetClass(AssetData, BaseClasses);
	}

	UVerseAssetPtr* NewVerseAsset(UObject* Outer, const UClass* VerseAssetClass, const FAssetData& AssetData)
	{
		// A fresh wrapper per target keeps it a local subobject rather than a cross-prefab reference.
		UVerseAssetPtr* Asset = NewObject<UVerseAssetPtr>(Outer, VerseAssetClass, NAME_None, Outer->GetMaskedFlags(RF_PropagateToSubObjects));
		Asset->InitializeFromAssetData(AssetData);

		// Always populate the asset path: a verse::material subclass CDO doesn't carry it (see the MaterialPath workaround
		// in MakeAssetPathToVerseClassMap), so a bare NewObject would commit a wrapper the editor renders as None.
		Asset->SetFromAsset(AssetData);

		if (FOverridableManager::Get().IsEnabled(Asset))
		{
			FOverridableManager::Get().OverrideAllObjectProperties(Asset);
		}
		return Asset;
	}

	void SetPropertyToNewVerseAsset(
		const TSharedRef<IPropertyHandle>& InPropertyHandle,
		const UClass* VerseAssetClass,
		const FAssetData& AssetData,
		bool bCopyMatchingParams)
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

			UVerseAssetPtr* Asset = NewVerseAsset(Outer, VerseAssetClass, AssetData);

			if (bHasPrevious)
			{
				verse::asset** PreviousAssetPtr = static_cast<verse::asset**>(PreviousRawData[OuterIndex]);
				const verse::asset* PreviousAsset = PreviousAssetPtr ? *PreviousAssetPtr : nullptr;
				if (PreviousAsset)
				{
					CopyMatchingParams(PreviousAsset, Asset);
				}
			}

			// The value is committed as text. Entity names may contain spaces, and the importer only keeps a path with spaces when it is quoted.
			PerObjectValues.Push(FObjectPropertyBase::GetExportPath(Asset));
		}

		InPropertyHandle->SetPerObjectValues(PerObjectValues);
	}

	UClass* FindParamPreservingClass(
		const UClass* CurrentClass,
		TConstArrayView<TObjectKey<UClass>> BaseClasses,
		const FSoftObjectPath& NewAssetPath)
	{
		if (CurrentClass == nullptr || !verse::MaterialReflection::VerseAssetClassHasEditableParams(CurrentClass))
		{
			return nullptr;
		}

		UClass* ReflectedClass = FindReflectedVerseAssetClass(BaseClasses, NewAssetPath);
		if (ReflectedClass == nullptr)
		{
			return nullptr;
		}

		const TMap<FName, const FProperty*> CurrentParams = Private::GatherParamsByPublicName(CurrentClass);
		for (const TPair<FName, const FProperty*>& Candidate : Private::GatherParamsByPublicName(ReflectedClass))
		{
			const FProperty* const* CurrentProperty = CurrentParams.Find(Candidate.Key);
			if (CurrentProperty != nullptr && (*CurrentProperty)->SameType(Candidate.Value))
			{
				return ReflectedClass;
			}
		}

		return nullptr;
	}

	UClass* ChooseWrapperClassForAssignment(
		const UClass* CurrentClass,
		TConstArrayView<TObjectKey<UClass>> BaseClasses,
		const FAssetData& AssetData,
		bool& bOutCopyMatchingParams)
	{
		bOutCopyMatchingParams = false;

		// Checked first so an asset the property can't hold is rejected (e.g. a type that doesn't match an interface typed slot)
		UClass* UnreflectedClass = FindUnreflectedVerseAssetClass(AssetData, BaseClasses);
		if (UnreflectedClass == nullptr)
		{
			return nullptr;
		}

		if (UClass* PreservingClass = FindParamPreservingClass(CurrentClass, BaseClasses, AssetData.GetSoftObjectPath()))
		{
			bOutCopyMatchingParams = true;
			return PreservingClass;
		}

		return UnreflectedClass;
	}

	int32 CopyMatchingParams(const UObject* From, UObject* To)
	{
		const TMap<FName, const FProperty*> SourceParams = Private::GatherParamsByPublicName(From->GetClass());
		if (SourceParams.IsEmpty())
		{
			return 0;
		}

		int32 CopiedCount = 0;
		for (const TPair<FName, const FProperty*>& TargetParam : Private::GatherParamsByPublicName(To->GetClass()))
		{
			const FProperty* const* SourceProperty = SourceParams.Find(TargetParam.Key);
			if (SourceProperty == nullptr || !(*SourceProperty)->SameType(TargetParam.Value))
			{
				continue;
			}

			TargetParam.Value->CopyCompleteValue(
				TargetParam.Value->ContainerPtrToValuePtr<void>(To),
				(*SourceProperty)->ContainerPtrToValuePtr<void>(From));
			++CopiedCount;
		}

		if (CopiedCount > 0)
		{
			/**
			 * An empty change event is used to push the copied parameters to the MID (see verse::material::PostEditChangeProperty).
			 * If the MID isn't initialized yet, this is a no-op, and the deferred InitializeMID picks up the copied values instead.
			 */
			To->PostEditChange();
		}

		return CopiedCount;
	}

	namespace Private
	{
		/**
		 * Where the slot's wrapper pointer lives in its owner, for reading.  A slot declared optional in Verse (?material)
		 * is an FOptionalProperty around the object property, and this function returns null for those when unset.
		 */
		static const void* GetSlotValueForRead(const FVerseAssetSlot& Slot)
		{
			const void* ValueAddress = Slot.Property->ContainerPtrToValuePtr<void>(Slot.Owner);
			if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Slot.Property))
			{
				ValueAddress = OptionalProperty->GetValuePointerForReadIfSet(ValueAddress);
			}
			return ValueAddress;
		}

		/** Where the slot's wrapper pointer lives in its owner, for writing.  An optional slot is marked set first. */
		static void* GetSlotValueForWrite(const FVerseAssetSlot& Slot)
		{
			void* ValueAddress = Slot.Property->ContainerPtrToValuePtr<void>(Slot.Owner);
			if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Slot.Property))
			{
				ValueAddress = OptionalProperty->MarkSetAndGetInitializedValuePointerToReplace(ValueAddress);
			}
			return ValueAddress;
		}

		/**
		 * The interface an interface-typed object property is declared as.  Its property class is UObject, so the
		 * interface is only recorded as metadata on the declared property.  Null for any other object property.
		 */
		static const UClass* GetDeclaredInterface(const FObjectProperty& ObjectProperty)
		{
			static const FName NAME_ObjectMustImplement("ObjectMustImplement");
			return ObjectProperty.PropertyClass == UObject::StaticClass()
				? ObjectProperty.GetOwnerProperty()->GetClassMetaData(NAME_ObjectMustImplement)
				: nullptr;
		}

		/**
		 * The object property holding a Verse asset wrapper, looking through an optional (?asset) declaration to the
		 * object property inside where applicable.  Null if Property holds neither a verse::asset nor an interface.
		 */
		static const FObjectProperty* GetVerseAssetObjectProperty(const FProperty* Property)
		{
			if (const FOptionalProperty* OptionalProperty = CastField<FOptionalProperty>(Property))
			{
				Property = OptionalProperty->GetValueProperty();
			}

			const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
			if (ObjectProperty == nullptr || ObjectProperty->PropertyClass == nullptr)
			{
				return nullptr;
			}
			return ObjectProperty->PropertyClass->IsChildOf<verse::asset>() || GetDeclaredInterface(*ObjectProperty)
				? ObjectProperty
				: nullptr;
		}

		static FAssetData GetWrapperAssetData(verse::asset& Wrapper)
		{
			const FSoftObjectPath AssetPath = Wrapper.GetSoftObjectPtr().ToSoftObjectPath();
			return AssetPath.IsNull() ? FAssetData() : IAssetRegistry::GetChecked().GetAssetByObjectPath(AssetPath);
		}

		/**
		 * Replaces the slot's wrapper with a new one of WrapperClass, optionally carrying parameters over from the current one.
		 * Same as SetPropertyToNewVerseAsset, but through the owner's change notifications
		 * rather than a property handle.
		 */
		static bool CommitNewWrapper(const FVerseAssetSlot& Slot, const UClass* WrapperClass, const FAssetData& AssetData,
			bool bCopyMatchingParams, const FText& TransactionText)
		{
			if (WrapperClass == nullptr || !AssetData.IsValid())
			{
				return false;
			}

			const verse::asset* PreviousWrapper = Slot.GetWrapper();

			FScopedTransaction Transaction(TransactionText);
			Slot.Owner->Modify();

			const TUniquePtr<FPropertyAccessChangeNotify> Notify = PropertyAccessUtil::BuildBasicChangeNotify(
				Slot.Property, Slot.Owner, EPropertyAccessChangeNotifyMode::Always, EPropertyChangeType::ValueSet);
			PropertyAccessUtil::EmitPreChangeNotify(Notify.Get(), /*InIdenticalValue*/ false);

			// If the owner is an instance data object, the wrapper still belongs to the actual instance.
			UObject* Outer = const_cast<UObject*>(UE::FPropertyBagRepository::Get().FindInstanceForDataObject(Slot.Owner));
			Outer = Outer ? Outer : Slot.Owner;

			UVerseAssetPtr* NewWrapper = NewVerseAsset(Outer, WrapperClass, AssetData);
			if (bCopyMatchingParams && PreviousWrapper)
			{
				CopyMatchingParams(PreviousWrapper, NewWrapper);
			}
			Slot.ObjectProperty->SetObjectPropertyValue(GetSlotValueForWrite(Slot), NewWrapper);

			PropertyAccessUtil::EmitPostChangeNotify(Notify.Get(), /*InIdenticalValue*/ false);
			return true;
		}
	}

	verse::asset* FVerseAssetSlot::GetWrapper() const
	{
		if (!IsValid())
		{
			return nullptr;
		}

		const void* ValueAddress = Private::GetSlotValueForRead(*this);
		return ValueAddress ? Cast<verse::asset>(ObjectProperty->GetObjectPropertyValue(ValueAddress)) : nullptr;
	}

	bool FindVerseAssetSlot(UObject* Owner, FName SlotName, FVerseAssetSlot& OutSlot)
	{
		OutSlot = FVerseAssetSlot();
		if (Owner == nullptr || SlotName.IsNone())
		{
			return false;
		}

		for (TFieldIterator<FProperty> It(Owner->GetClass()); It; ++It)
		{
			const FProperty* Property = *It;
			if (Property->GetFName() != SlotName && ::Verse::Names::UEPropToVerseFName(Property->GetFName()) != SlotName)
			{
				continue;
			}

			const FObjectProperty* ObjectProperty = Private::GetVerseAssetObjectProperty(Property);
			if (ObjectProperty == nullptr)
			{
				continue;
			}

			// Same base class rules as FVerseAssetCustomization and FVerseMaterialLikeCustomization.
			TArray<TObjectKey<UClass>> BaseClasses;
			if (const UClass* Interface = Private::GetDeclaredInterface(*ObjectProperty))
			{
				TArray<UClass*> ImplementingClasses;
				GetVerseAssetClassesImplementing(Interface, BaseClasses, ImplementingClasses);
				if (BaseClasses.IsEmpty())
				{
					continue;
				}
			}
			else
			{
				BaseClasses.Add(GetVerseAssetBaseClass(ObjectProperty->PropertyClass));
			}

			OutSlot.Owner = Owner;
			OutSlot.Property = Property;
			OutSlot.ObjectProperty = ObjectProperty;
			OutSlot.BaseClasses = MoveTemp(BaseClasses);
			return true;
		}

		return false;
	}

	TArray<FName> GetMaterialSlotNames(const UObject* Owner)
	{
		TArray<FName> SlotNames;
		if (Owner == nullptr)
		{
			return SlotNames;
		}

		for (TFieldIterator<FProperty> It(Owner->GetClass()); It; ++It)
		{
			const FObjectProperty* ObjectProperty = Private::GetVerseAssetObjectProperty(*It);
			if (ObjectProperty && ObjectProperty->PropertyClass->IsChildOf<verse::material>())
			{
				SlotNames.Add(::Verse::Names::UEPropToVerseFName(It->GetFName()));
			}
		}
		return SlotNames;
	}

	bool ShouldShowVerseAssetParamsInline(const FProperty* Property)
	{
		if (Private::GShowVerseAssetParamsInline == 2)
		{
			return true;
		}
		if (Private::GShowVerseAssetParamsInline != 1)
		{
			return false;
		}

		const FObjectProperty* ObjectProperty = Private::GetVerseAssetObjectProperty(Property);
		if (ObjectProperty == nullptr)
		{
			return false;
		}

		const UClass* Interface = Private::GetDeclaredInterface(*ObjectProperty);
		return Interface
			? verse::material::StaticClass()->ImplementsInterface(Interface)
			: ObjectProperty->PropertyClass->IsChildOf<verse::material>();
	}

	bool HasEnabledParams(const verse::asset* Wrapper)
	{
		return Wrapper && verse::MaterialReflection::VerseAssetClassHasEditableParams(Wrapper->GetClass());
	}

	UClass* FindParamsEnablingClass(const FVerseAssetSlot& Slot)
	{
		verse::asset* Wrapper = Slot.GetWrapper();
		if (Wrapper == nullptr || !Wrapper->IsA<verse::material>())
		{
			return nullptr;
		}

		UClass* ReflectedClass = FindReflectedVerseAssetClass(Slot.BaseClasses, Wrapper->GetSoftObjectPtr().ToSoftObjectPath());
		const bool bOffered = ReflectedClass
			&& ReflectedClass != Wrapper->GetClass()
			&& verse::MaterialReflection::VerseAssetClassHasEditableParams(ReflectedClass);
		return bOffered ? ReflectedClass : nullptr;
	}

	EVerseAssetParamsState GetSlotParamsState(const FVerseAssetSlot& Slot, UClass*& OutEnablingClass)
	{
		OutEnablingClass = nullptr;
		verse::asset* Wrapper = Slot.GetWrapper();
		if (HasEnabledParams(Wrapper))
		{
			return EVerseAssetParamsState::Enabled;
		}

		OutEnablingClass = FindParamsEnablingClass(Slot);
		if (OutEnablingClass)
		{
			return EVerseAssetParamsState::CanEnable;
		}

		// Only materials reflect parameters, and only mounts with a Verse path are expected to reflect at all.
		if (Wrapper == nullptr || !Wrapper->IsA<verse::material>())
		{
			return EVerseAssetParamsState::Unavailable;
		}
		const FSoftObjectPath AssetPath = Wrapper->GetSoftObjectPtr().ToSoftObjectPath();
		const bool bAwaitsCompile = !AssetPath.IsNull()
			&& FindReflectedVerseAssetClass(Slot.BaseClasses, AssetPath) == nullptr
			&& Private::IsInVersePathMount(AssetPath);
		return bAwaitsCompile ? EVerseAssetParamsState::NeedsCompile : EVerseAssetParamsState::Unavailable;
	}

	EVerseAssetParamsState GetSlotsParamsState(TConstArrayView<FVerseAssetSlot> Slots, UClass*& OutEnablingClass)
	{
		OutEnablingClass = nullptr;
		if (Slots.IsEmpty())
		{
			return EVerseAssetParamsState::Unavailable;
		}

		const auto GetAssetPath = [](const FVerseAssetSlot& Slot)
		{
			verse::asset* Wrapper = Slot.GetWrapper();
			return Wrapper ? Wrapper->GetSoftObjectPtr().ToSoftObjectPath() : FSoftObjectPath();
		};
		const auto CanMix = [](EVerseAssetParamsState State)
		{
			return State == EVerseAssetParamsState::Enabled || State == EVerseAssetParamsState::CanEnable || State == EVerseAssetParamsState::Mixed;
		};

		const FSoftObjectPath CommonAssetPath = GetAssetPath(Slots[0]);
		EVerseAssetParamsState CommonState = GetSlotParamsState(Slots[0], OutEnablingClass);
		for (const FVerseAssetSlot& Slot : Slots.RightChop(1))
		{
			UClass* EnablingClass = nullptr;
			const EVerseAssetParamsState State = GetSlotParamsState(Slot, EnablingClass);
			if (EnablingClass && OutEnablingClass && EnablingClass != OutEnablingClass)
			{
				OutEnablingClass = nullptr;
				return EVerseAssetParamsState::Unavailable;
			}
			OutEnablingClass = OutEnablingClass ? OutEnablingClass : EnablingClass;
			if (State == CommonState && GetAssetPath(Slot) == CommonAssetPath)
			{
				continue;
			}

			if (!CanMix(State) || !CanMix(CommonState) || GetAssetPath(Slot) != CommonAssetPath)
			{
				OutEnablingClass = nullptr;
				return EVerseAssetParamsState::Unavailable;
			}
			CommonState = EVerseAssetParamsState::Mixed;
		}
		return CommonState;
	}

	bool EnableSlotParams(const FVerseAssetSlot& Slot)
	{
		const UClass* ReflectedClass = FindParamsEnablingClass(Slot);
		if (ReflectedClass == nullptr)
		{
			return false;
		}

		return Private::CommitNewWrapper(Slot, ReflectedClass, Private::GetWrapperAssetData(*Slot.GetWrapper()),
			/*bCopyMatchingParams*/ false, LOCTEXT("EnableSlotParamsTransaction", "Enable material parameters"));
	}

	bool ResetSlotParams(const FVerseAssetSlot& Slot)
	{
		verse::asset* Wrapper = Slot.GetWrapper();
		if (!HasEnabledParams(Wrapper))
		{
			return false;
		}

		// As with the details panel's reset, a property that can only hold the reflected class keeps it, and this just
		// resets its parameters to their defaults.
		const FAssetData AssetData = Private::GetWrapperAssetData(*Wrapper);
		return Private::CommitNewWrapper(Slot, FindUnreflectedVerseAssetClass(AssetData, Slot.BaseClasses), AssetData,
			/*bCopyMatchingParams*/ false, LOCTEXT("ResetSlotParamsTransaction", "Reset material parameters"));
	}

	bool SetSlotAsset(const FVerseAssetSlot& Slot, const FAssetData& AssetData, bool bPreserveMatchingParams)
	{
		if (!Slot.IsValid())
		{
			return false;
		}

		const verse::asset* CurrentWrapper = bPreserveMatchingParams ? Slot.GetWrapper() : nullptr;
		bool bCopyMatchingParams = false;
		const UClass* WrapperClass = ChooseWrapperClassForAssignment(
			CurrentWrapper ? CurrentWrapper->GetClass() : nullptr, Slot.BaseClasses, AssetData, bCopyMatchingParams);

		return Private::CommitNewWrapper(Slot, WrapperClass, AssetData, bCopyMatchingParams,
			LOCTEXT("SetSlotAssetTransaction", "Edit asset"));
	}

	TArray<FName> GetParamNames(const verse::asset* Wrapper)
	{
		TArray<FName> Names;
		if (Wrapper)
		{
			Private::GatherParamsByPublicName(Wrapper->GetClass()).GenerateKeyArray(Names);
		}
		return Names;
	}

	namespace Private
	{
		static const FProperty* FindParam(const verse::asset* Wrapper, FName ParamName)
		{
			// FindRef, not Find:  the map is a temporary, so a pointer into it dangles once this statement ends.
			return Wrapper ? GatherParamsByPublicName(Wrapper->GetClass()).FindRef(ParamName) : nullptr;
		}

		/** The parameter if it's a Verse `color` or `color_alpha`, the native FVColor or FVColorAlpha. */
		static const FStructProperty* FindColorParam(const verse::asset* Wrapper, FName ParamName)
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(FindParam(Wrapper, ParamName));
			const bool bIsColor = StructProperty
				&& (StructProperty->Struct == FVColor::StaticStruct() || StructProperty->Struct == FVColorAlpha::StaticStruct());
			return bIsColor ? StructProperty : nullptr;
		}

		/**
		 * The wrapper to write the slot's parameters to.  A wrapper the slot's owner doesn't own (e.g. a prefab template's,
		 * shared by its instances) is first replaced with one of the owner's own, of the same class and with the same values,
		 * as the reference converter does, so the edit can't reach every other object that references the shared one.
		 */
		static verse::asset* GetWrapperForWrite(const FVerseAssetSlot& Slot)
		{
			verse::asset* Wrapper = Slot.GetWrapper();
			if (Wrapper == nullptr)
			{
				return nullptr;
			}

			// An instance data object's wrappers belong to the actual instance, see CommitNewWrapper.
			const UObject* Instance = UE::FPropertyBagRepository::Get().FindInstanceForDataObject(Slot.Owner);
			if (Wrapper->IsInOuter(Slot.Owner) || (Instance && Wrapper->IsInOuter(Instance)))
			{
				return Wrapper;
			}

			if (!CommitNewWrapper(Slot, Wrapper->GetClass(), GetWrapperAssetData(*Wrapper), /*bCopyMatchingParams*/ true,
					LOCTEXT("SetSlotParamTransaction", "Set material parameter")))
			{
				return nullptr;
			}
			return Slot.GetWrapper();
		}

		/**
		 * Runs Write on the slot's parameter as one transaction, between the wrapper's change notifications.  Write can't fail,
		 * so callers validate the value beforehand, as a failure part way through couldn't be cleanly rolled back.
		 */
		static bool WriteParam(const FVerseAssetSlot& Slot, const FProperty& Property, TFunctionRef<void(verse::asset& Wrapper)> Write)
		{
			FScopedTransaction Transaction(LOCTEXT("SetSlotParamTransaction", "Set material parameter"));
			verse::asset* Wrapper = GetWrapperForWrite(Slot);
			if (Wrapper == nullptr)
			{
				Transaction.Cancel();
				return false;
			}

			Wrapper->Modify();

			// The wrapper's own notifications: verse::material::PostEditChangeProperty pushes the changed parameter to the MID.
			const TUniquePtr<FPropertyAccessChangeNotify> Notify = PropertyAccessUtil::BuildBasicChangeNotify(
				&Property, Wrapper, EPropertyAccessChangeNotifyMode::Always, EPropertyChangeType::ValueSet);
			PropertyAccessUtil::EmitPreChangeNotify(Notify.Get(), /*InIdenticalValue*/ false);
			Write(*Wrapper);
			PropertyAccessUtil::EmitPostChangeNotify(Notify.Get(), /*InIdenticalValue*/ false);
			return true;
		}
	}

	bool GetParamValueAsText(const verse::asset* Wrapper, FName ParamName, FString& OutValue)
	{
		OutValue.Reset();
		const FProperty* Property = Private::FindParam(Wrapper, ParamName);
		if (Property == nullptr)
		{
			return false;
		}

		Property->ExportTextItem_InContainer(OutValue, Wrapper, nullptr, const_cast<verse::asset*>(Wrapper), PPF_None);
		return true;
	}

	bool SetParamValueFromText(const FVerseAssetSlot& Slot, FName ParamName, const FString& Value)
	{
		verse::asset* Wrapper = Slot.GetWrapper();
		const FProperty* Property = Private::FindParam(Wrapper, ParamName);
		if (Property == nullptr)
		{
			return false;
		}

		// Import into a scratch value first, so text that doesn't import changes nothing, not even part of a struct.
		void* ScratchValue = FMemory::Malloc(Property->GetSize(), Property->GetMinAlignment());
		Property->InitializeValue(ScratchValue);
		ON_SCOPE_EXIT
		{
			Property->DestroyValue(ScratchValue);
			FMemory::Free(ScratchValue);
		};
		// Numeric imports never fail, stopping at the first character they can't use (so "abc" imports as 0), so the text
		// also has to be used up, other than trailing whitespace.
		const TCHAR* ImportEnd = Property->ImportText_Direct(*Value, ScratchValue, Wrapper, PPF_None);
		while (ImportEnd && FChar::IsWhitespace(*ImportEnd))
		{
			++ImportEnd;
		}
		if (ImportEnd == nullptr || *ImportEnd != TEXT('\0'))
		{
			return false;
		}

		return Private::WriteParam(Slot, *Property, [Property, ScratchValue](verse::asset& Target)
		{
			Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(&Target), ScratchValue);
		});
	}

	bool GetColorParamValue(const verse::asset* Wrapper, FName ParamName, FLinearColor& OutValue)
	{
		const FStructProperty* Property = Private::FindColorParam(Wrapper, ParamName);
		if (Property == nullptr)
		{
			return false;
		}

		OutValue = Property->Struct == FVColorAlpha::StaticStruct()
			? verse::Colors::ToFLinearColor(*Property->ContainerPtrToValuePtr<FVColorAlpha>(Wrapper))
			: verse::Colors::ToFLinearColor(*Property->ContainerPtrToValuePtr<FVColor>(Wrapper));
		return true;
	}

	bool SetColorParamValue(const FVerseAssetSlot& Slot, FName ParamName, const FLinearColor& Value)
	{
		verse::asset* Wrapper = Slot.GetWrapper();
		const FStructProperty* Property = Private::FindColorParam(Wrapper, ParamName);
		if (Property == nullptr)
		{
			return false;
		}

		return Private::WriteParam(Slot, *Property, [Property, &Value](verse::asset& Target)
		{
			if (Property->Struct == FVColorAlpha::StaticStruct())
			{
				*Property->ContainerPtrToValuePtr<FVColorAlpha>(&Target) = verse::Colors::ToColorAlpha(Value);
			}
			else
			{
				*Property->ContainerPtrToValuePtr<FVColor>(&Target) = verse::Colors::ToColor(Value);
			}
		});
	}
}

#undef LOCTEXT_NAMESPACE
