// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ClassAccess/ClassAccessValidator.h"

#include "AccessSpecifier/VerseAccessUtil.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "Editor/AssetReferenceFilter.h"
#include "Editor/EditorEngine.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Misc/PackageName.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"
#include "SceneGraphEditorUtil.h"
#include "TedsVersePathRegistry.h"
#include "UObject/WeakObjectPtrTemplates.h"

DEFINE_LOG_CATEGORY_STATIC(LogClassAccessValidator, Log, All);

UE_DEFINE_ERROR_MODULE(UE::EntityEditor::ClassAccess);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, Abstract);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, Interface);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, Deprecated);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, NotReferenceable);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, NotVisible);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, NotConstructible);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, NotInheritable);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, Final);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, UnknownAsset);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, NoContentFolder);
UE_DEFINE_ERROR(UE::EntityEditor::ClassAccess, ModuleNotFound);

namespace UE::EntityEditor::ClassAccess::Private
{
	// Stands in for an asset that doesn't exist yet. The filter only looks at where it lives, not its name.
	static FAssetData MakePlaceholderAsset(const FString& InFolder, const FTopLevelAssetPath& InAssetClass)
	{
		if (InFolder.IsEmpty())
		{
			return FAssetData();
		}

		const FName PlaceholderAssetName(TEXT("NewAsset"));
		const FName PlaceholderPackageName(*(InFolder / PlaceholderAssetName.ToString()));
		return FAssetData(PlaceholderPackageName, FName(*InFolder), PlaceholderAssetName, InAssetClass);
	}

	// The filter for an entity edit. An entity in a prefab's level is checked as the world it sits in, otherwise as itself.
	static TSharedPtr<IAssetReferenceFilter> MakeEntityReferenceFilter(const verse::entity* Entity)
	{
		if (GEditor == nullptr)
		{
			return nullptr;
		}

		FAssetReferenceFilterContext AssetReferenceFilterContext;
		if (const ULevel* Level = Entity->GetLevel())
		{
			if (!Level->IsPersistentLevel())
			{
				if (const UWorld* World = Level->GetWorld())
				{
					AssetReferenceFilterContext.AddReferencingAsset(FAssetData(World));
				}
			}
		}
		if (AssetReferenceFilterContext.GetReferencingAssets().IsEmpty())
		{
			AssetReferenceFilterContext.AddReferencingAsset(FAssetData(Entity));
		}
		return GEditor->MakeAssetReferenceFilter(AssetReferenceFilterContext);
	}

	// The provider's reason when it has a specific one, otherwise Fallback.
	static UE::UnifiedError::FError MakeVerseDenial(const UE::Editor::DataStorage::FVerseAccessDecision& Decision, UE::UnifiedError::FError Fallback)
	{
		using UE::Editor::DataStorage::EVerseAccessDenial;

		switch (Decision.Denial.Reason)
		{
		case EVerseAccessDenial::Abstract:
			return Abstract();
		case EVerseAccessDenial::Interface:
			return Interface();
		case EVerseAccessDenial::Final:
			return Final();
		default:
			return Fallback;
		}
	}

	// The provider's wording for a Verse access refusal, e.g. naming the module a class is internal to. Empty when it can't say.
	static FText DescribeVerseDenial(UE::Editor::DataStorage::ICoreProvider& Storage, FTedsRowHandle ScopeVersePathRow, const FClassAccessDecision& Decision)
	{
		using namespace UE::Editor::DataStorage;

		const UClass* Class = Cast<UClass>(Decision.SubjectPath.ResolveObject());
		if (Class == nullptr)
		{
			return FText::GetEmpty();
		}

		// Only the reason is kept when checking, so ask again for the detail.
		const UE::UnifiedError::FError& Denial = *Decision.Denial;
		FVerseAccessDecision VerseDecision{ .bAllowed = true };
		if (Denial == NotVisible)
		{
			VerseDecision = UE::EntityEditor::AccessSpecifier::CanReadClassFromScope(Storage, ScopeVersePathRow, Class);
		}
		else if (Denial == NotConstructible)
		{
			VerseDecision = UE::EntityEditor::AccessSpecifier::CanConstructClassFromScope(Storage, ScopeVersePathRow, Class);
		}
		else if (Denial == NotInheritable || Denial == Final)
		{
			VerseDecision = UE::EntityEditor::AccessSpecifier::CanInheritClassFromScope(Storage, ScopeVersePathRow, Class);
		}

		if (VerseDecision.bAllowed)
		{
			return FText::GetEmpty();
		}
		return UE::EntityEditor::AccessSpecifier::DescribeAccessDenial(Storage, VerseDecision);
	}

	// The asset of a refused subject, from the loaded object when there is one.
	static FAssetData FindSubjectAsset(const FSoftObjectPath& SubjectPath)
	{
		if (const UObject* Object = SubjectPath.ResolveObject())
		{
			return FAssetData(Object);
		}
		return IAssetRegistry::GetChecked().GetAssetByObjectPath(SubjectPath);
	}
}

UE::EntityEditor::FAssetReferenceValidator UE::EntityEditor::FAssetReferenceValidator::ForEntity(const verse::entity* InEntity)
{
	FAssetReferenceValidator Referencer;
	if (InEntity != nullptr)
	{
		Referencer.MakeFilter = [WeakEntity = TWeakObjectPtr<const verse::entity>(InEntity)]() -> TSharedPtr<IAssetReferenceFilter>
		{
			// An entity that has since gone away has nothing left to filter.
			const verse::entity* Entity = WeakEntity.Get();
			if (Entity == nullptr)
			{
				return nullptr;
			}
			return ClassAccess::Private::MakeEntityReferenceFilter(Entity);
		};
	}
	return Referencer;
}

UE::EntityEditor::FAssetReferenceValidator UE::EntityEditor::FAssetReferenceValidator::ForAsset(const FAssetData& InReferencingAsset)
{
	FAssetReferenceValidator Referencer;
	Referencer.MakeFilter = [InReferencingAsset]() -> TSharedPtr<IAssetReferenceFilter>
	{
		if (GEditor == nullptr)
		{
			return nullptr;
		}

		FAssetReferenceFilterContext AssetReferenceFilterContext;
		if (InReferencingAsset.IsValid())
		{
			AssetReferenceFilterContext.AddReferencingAsset(InReferencingAsset);
		}
		return GEditor->MakeAssetReferenceFilter(AssetReferenceFilterContext);
	};
	return Referencer;
}

UE::EntityEditor::FAssetReferenceValidator UE::EntityEditor::FAssetReferenceValidator::ForNewAsset(const FString& InNewAssetFolder, const FTopLevelAssetPath& InNewAssetClass)
{
	return ForAsset(ClassAccess::Private::MakePlaceholderAsset(InNewAssetFolder, InNewAssetClass));
}

TValueOrError<UE::EntityEditor::FClassAccessDecision, UE::UnifiedError::FError> UE::EntityEditor::FAssetReferenceValidator::GetAssetAccess(const FAssetData& InAsset) const
{
	using namespace UE::EntityEditor::ClassAccess;

	const IAssetReferenceFilter* AssetReferenceFilter = GetFilter();
	if (AssetReferenceFilter != nullptr && !AssetReferenceFilter->PassesFilter(InAsset))
	{
		return MakeValue(FClassAccessDecision::Refuse(EClassAccess::Hidden, NotReferenceable(), InAsset.GetSoftObjectPath()));
	}
	return MakeValue(FClassAccessDecision::Allow());
}

TValueOrError<UE::EntityEditor::FClassAccessDecision, UE::UnifiedError::FError> UE::EntityEditor::FAssetReferenceValidator::GetAssetAccess(const FSoftObjectPath& InAssetPath) const
{
	using namespace UE::EntityEditor::ClassAccess;

	if (GetFilter() == nullptr)
	{
		return MakeValue(FClassAccessDecision::Allow());
	}

	const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(InAssetPath);
	if (!AssetData.IsValid())
	{
		return MakeError(UnknownAsset(InAssetPath.ToString()));
	}

	return GetAssetAccess(AssetData);
}

FText UE::EntityEditor::FAssetReferenceValidator::DescribeDenial(const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError>& Result) const
{
	using namespace UE::EntityEditor::ClassAccess;

	if (Result.HasError())
	{
		return Result.GetError().CreateErrorMessage();
	}

	const FClassAccessDecision& Decision = Result.GetValue();
	if (Decision.IsAllowed() || !Decision.Denial.IsSet())
	{
		return FText::GetEmpty();
	}

	// The filter only gives its reason while checking, so ask it again.
	if (*Decision.Denial == NotReferenceable)
	{
		if (const IAssetReferenceFilter* AssetReferenceFilter = GetFilter())
		{
			FText Reason;
			AssetReferenceFilter->PassesFilter(ClassAccess::Private::FindSubjectAsset(Decision.SubjectPath), &Reason);
			if (!Reason.IsEmpty())
			{
				return Reason;
			}
		}
	}
	return Decision.Denial->CreateErrorMessage();
}

const IAssetReferenceFilter* UE::EntityEditor::FAssetReferenceValidator::GetFilter() const
{
	if (!bFilterCreated)
	{
		bFilterCreated = true;

		if (MakeFilter)
		{
			Filter = MakeFilter();
		}
	}

	return Filter.Get();
}

UE::EntityEditor::FClassAccessValidator UE::EntityEditor::FClassAccessValidator::ForEditingScope(FTedsRowHandle InEditingScopeRow,
	FTedsRowHandle InScopeQueryRow)
{
	using namespace UE::Editor::DataStorage;

	FClassAccessValidator Validator;
	Validator.Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Validator.Storage == nullptr || !ensureMsgf(InEditingScopeRow != FTedsRowHandle{}, TEXT("A class access check needs an editing scope to check Verse access from.")))
	{
		return Validator;
	}

	Validator.ScopeVersePathRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Validator.Storage, InEditingScopeRow, InScopeQueryRow);
	if (Validator.ScopeVersePathRow == FTedsRowHandle{})
	{
		UE_LOGF(LogClassAccessValidator, VeryVerbose, "Editing scope row %" UINT64_FMT " has no Verse scope for row %" UINT64_FMT ", so Verse access can't be checked.",
			InEditingScopeRow.AsNumber(), InScopeQueryRow.AsNumber());
	}
	return Validator;
}

UE::EntityEditor::FClassAccessValidator UE::EntityEditor::FClassAccessValidator::ForEditingScope(FTedsRowHandle InEditingScopeRow,
	const verse::entity* InQueryEntity)
{
	using namespace UE::Editor::DataStorage;

	FTedsRowHandle QueryRow = FTedsRowHandle{};
	if (InQueryEntity != nullptr)
	{
		if (const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
		{
			QueryRow = Compatibility->FindRowWithCompatibleObject(InQueryEntity);
		}
	}
	return ForEditingScope(InEditingScopeRow, QueryRow);
}

TValueOrError<UE::EntityEditor::FClassAccessValidator, UE::UnifiedError::FError> UE::EntityEditor::FClassAccessValidator::ForModule(const FString& InPackagePath)
{
	using namespace UE::Editor::DataStorage;

	if (InPackagePath.IsEmpty())
	{
		return MakeError(ClassAccess::NoContentFolder());
	}

	FClassAccessValidator Validator;
	Validator.Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (Validator.Storage == nullptr)
	{
		return MakeValue(MoveTemp(Validator));
	}

	const UE::Core::FVersePath FolderVersePath = FPackageName::LongPackagePathToVersePath(InPackagePath);
	if (!FolderVersePath.IsValid())
	{
		return MakeValue(MoveTemp(Validator));
	}

	// Folders without Verse source or reflected assets have no module, so the nearest enclosing module at or below the mount point stands in for them.
	const UE::Core::FVersePath MountVersePath = FPackageName::LongPackagePathToVersePath(WriteToString<128>(TEXT("/"), FPathViews::GetMountPointNameFromPath(InPackagePath)));
	FString LookupPath = FolderVersePath.ToString();
	const FString StopAtPath = MountVersePath.IsValid() ? MountVersePath.ToString() : LookupPath;
	while (true)
	{
		// A folder's path can also match a class or another definition; only a module, or the stub left for one, stands in for the folder.
		const FTedsRowHandle Row = ResolveVersePathRow(*Validator.Storage, LookupPath).GetValueOr(FTedsRowHandle{});
		const EVersePathKind Kind = GetVersePathKind(*Validator.Storage, Row).GetValueOr(EVersePathKind::Undetermined);
		if (Kind == EVersePathKind::Module || Kind == EVersePathKind::Domain)
		{
			Validator.ScopeVersePathRow = Row;
			break;
		}
		if (LookupPath.Len() <= StopAtPath.Len())
		{
			break;
		}

		int32 LastSlashIndex = INDEX_NONE;
		if (!LookupPath.FindLastChar(TEXT('/'), LastSlashIndex) || LastSlashIndex <= 0)
		{
			break;
		}
		LookupPath.LeftInline(LastSlashIndex);
	}

	if (Validator.ScopeVersePathRow == FTedsRowHandle{})
	{
		// Without a provider, or with access specifiers not enforced, there are no Verse rules to apply.
		if (GetVerseAccessSpecifierProvider() == nullptr || !UE::EntityEditor::AccessSpecifier::AreAccessSpecifiersEnforced(*Validator.Storage))
		{
			return MakeValue(MoveTemp(Validator));
		}
		return MakeError(ClassAccess::ModuleNotFound(InPackagePath));
	}
	return MakeValue(MoveTemp(Validator));
}

UE::EntityEditor::FClassAccessValidator UE::EntityEditor::FClassAccessValidator::WithAssetReferenceValidator(FAssetReferenceValidator InAssetReferenceValidator) &&
{
	AssetReferenceValidator = MoveTemp(InAssetReferenceValidator);
	return MoveTemp(*this);
}

TValueOrError<UE::EntityEditor::FClassAccessDecision, UE::UnifiedError::FError> UE::EntityEditor::FClassAccessValidator::GetClassAccess(const UClass* Class, EClassAccessVerb Verb) const
{
	using namespace UE::EntityEditor::ClassAccess;

	if (Class == nullptr)
	{
		return MakeValue(FClassAccessDecision::Allow());
	}

	// A class is referenced as the asset it lives in. That covers Verse classes too, since the asset reference rules also enforce module
	// dependencies, which the Verse access rules don't.
	if (AssetReferenceValidator.IsSet())
	{
		TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> AssetResult = AssetReferenceValidator->GetAssetAccess(FAssetData(Class));
		if (AssetResult.HasError() || !AssetResult.GetValue().IsAllowed())
		{
			return AssetResult;
		}
	}

	// Read access decides whether the class is listed at all.
	const bool bHasScope = ScopeVersePathRow != FTedsRowHandle{};
	if (Storage != nullptr && bHasScope)
	{
		const UE::Editor::DataStorage::FVerseAccessDecision ReadAccess = UE::EntityEditor::AccessSpecifier::CanReadClassFromScope(*Storage, ScopeVersePathRow, Class);
		if (!ReadAccess.bAllowed)
		{
			return MakeValue(FClassAccessDecision::Refuse(EClassAccess::Hidden, ClassAccess::Private::MakeVerseDenial(ReadAccess, NotVisible()), FSoftObjectPath(Class)));
		}
	}

	if (Verb == EClassAccessVerb::Read)
	{
		return MakeValue(FClassAccessDecision::Allow());
	}

	// These hold wherever the class is used, so they don't depend on the scope or on access specifiers being enforced.
	if (Class->HasAnyClassFlags(CLASS_Deprecated))
	{
		return MakeValue(FClassAccessDecision::Refuse(EClassAccess::Disabled, Deprecated(), FSoftObjectPath(Class)));
	}

	// Neither can be constructed, nor be the parent of a class authored in the editor, since that class can't define Verse members.
	if (Class->HasAnyClassFlags(CLASS_Abstract))
	{
		return MakeValue(FClassAccessDecision::Refuse(EClassAccess::Disabled, Abstract(), FSoftObjectPath(Class)));
	}
	if (Class->HasAnyClassFlags(CLASS_Interface))
	{
		return MakeValue(FClassAccessDecision::Refuse(EClassAccess::Disabled, Interface(), FSoftObjectPath(Class)));
	}

	// Inheriting already checks construct access.
	if (Storage != nullptr && bHasScope && Verb == EClassAccessVerb::Construct)
	{
		const UE::Editor::DataStorage::FVerseAccessDecision ConstructAccess = UE::EntityEditor::AccessSpecifier::CanConstructClassFromScope(*Storage, ScopeVersePathRow, Class);
		if (!ConstructAccess.bAllowed)
		{
			return MakeValue(FClassAccessDecision::Refuse(EClassAccess::Disabled, ClassAccess::Private::MakeVerseDenial(ConstructAccess, NotConstructible()), FSoftObjectPath(Class)));
		}
	}

	// Checked outside Verse too, since <final> holds wherever the subclass is made.
	if (Verb == EClassAccessVerb::Inherit && Storage != nullptr)
	{
		const UE::Editor::DataStorage::FVerseAccessDecision InheritAccess = UE::EntityEditor::AccessSpecifier::CanInheritClassFromScope(*Storage, ScopeVersePathRow, Class);
		if (!InheritAccess.bAllowed)
		{
			return MakeValue(FClassAccessDecision::Refuse(EClassAccess::Disabled, ClassAccess::Private::MakeVerseDenial(InheritAccess, NotInheritable()), FSoftObjectPath(Class)));
		}
	}

	return MakeValue(FClassAccessDecision::Allow());
}

TValueOrError<UE::EntityEditor::FClassAccessDecision, UE::UnifiedError::FError> UE::EntityEditor::FClassAccessValidator::GetUnloadedClassAccess(const FSoftObjectPath& InClassAssetPath) const
{
	if (!AssetReferenceValidator.IsSet())
	{
		return MakeValue(FClassAccessDecision::Allow());
	}
	return AssetReferenceValidator->GetAssetAccess(InClassAssetPath);
}

FText UE::EntityEditor::FClassAccessValidator::DescribeDenial(const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError>& Result) const
{
	using namespace UE::EntityEditor::ClassAccess;

	if (Result.HasError())
	{
		return Result.GetError().CreateErrorMessage();
	}

	const FClassAccessDecision& Decision = Result.GetValue();
	if (Decision.IsAllowed() || !Decision.Denial.IsSet())
	{
		return FText::GetEmpty();
	}

	const UE::UnifiedError::FError& Denial = *Decision.Denial;
	if (Denial == NotReferenceable && AssetReferenceValidator.IsSet())
	{
		return AssetReferenceValidator->DescribeDenial(Result);
	}

	if (Storage != nullptr && (Denial == NotVisible || Denial == NotConstructible || Denial == NotInheritable || Denial == Final))
	{
		const FText VerseReason = ClassAccess::Private::DescribeVerseDenial(*Storage, ScopeVersePathRow, Decision);
		if (!VerseReason.IsEmpty())
		{
			return VerseReason;
		}
	}
	return Denial.CreateErrorMessage();
}

bool UE::EntityEditor::CanPickClass(const FClassAccessValidator& Validator, const UClass* Class, EClassAccessVerb Verb)
{
	// Classes marked @hide_in_editor, and deprecated ones, aren't offered in pickers.
	if (Class == nullptr || Class->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown | CLASS_Deprecated))
	{
		return false;
	}

	// The picked type is created from its archetype, which can't supply fields that have no default.
	if (Verb != EClassAccessVerb::Read && !UE::SceneGraphEditorUtil::IsVerseClassConstructible(Class))
	{
		return false;
	}

	const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> Access = Validator.GetClassAccess(Class, Verb);
	return Access.HasValue() && Access.GetValue().IsAllowed();
}
