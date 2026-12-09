// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Templates/Function.h"
#include "Templates/ValueOrError.h"
#include "UObject/SoftObjectPath.h"

struct FAssetData;
class IAssetReferenceFilter;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace verse
{
	class entity;
}

// Why a class was refused
UE_DECLARE_ERROR_MODULE(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess);
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 1, Abstract, "Cannot instantiate or subclass a class with the `abstract` attribute here.");
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 2, Interface, "Cannot instantiate or subclass an interface here.");
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 3, Deprecated, "Cannot use a deprecated class here.");
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 4, NotReferenceable, "Cannot reference this asset from here.");
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 5, NotVisible, "Invalid access of this class from here.");
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 6, NotConstructible, "Invalid access of this class's constructor from here.");
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 7, NotInheritable, "Cannot subclass this class from here.");
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 8, Final, "Cannot subclass a class with the `final` attribute.");

// Why a check couldn't be made
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 100, UnknownAsset, "'{AssetPath}' isn't known to the asset registry, so it can't be checked.", (FString, AssetPath));
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 101, NoContentFolder, "No content folder was given to check from.");
UE_DECLARE_ERROR(ENTITYEDITOR_API, UE::EntityEditor::ClassAccess, 102, ModuleNotFound, "'{Folder}' isn't in a Verse module yet. Build Verse code, then try again.", (FString, Folder));

namespace UE::EntityEditor
{
	/** What a class is checked for. */
	enum class EClassAccessVerb : uint8
	{
		/** List or name the class. Needs read access. */
		Read,
		/** Create an instance, e.g. add a component. Needs construct access and a concrete, non-deprecated class. */
		Construct,
		/** Derive an editor-authored class, e.g. a prefab. Needs inherit access and a concrete, non-deprecated parent. */
		Inherit,
	};

	/** What a picker should do with a class. */
	enum class EClassAccess : uint8
	{
		/** The class can be used. */
		Allowed,
		/** Show the class greyed out, with the reason as the tooltip. */
		Disabled,
		/** Hide the class. */
		Hidden,
	};

	/** What to do with a class, and why when it isn't allowed. */
	struct FClassAccessDecision
	{
		EClassAccess Access = EClassAccess::Allowed;

		/** The refused class or asset. */
		FSoftObjectPath SubjectPath;

		/** Why it was refused. Compare it to tell refusals apart; use DescribeDenial for text, which can give more detail. */
		TOptional<UE::UnifiedError::FError> Denial;

		bool IsAllowed() const
		{
			return Access == EClassAccess::Allowed;
		}

		static FClassAccessDecision Allow()
		{
			return FClassAccessDecision();
		}

		/** A refusal of InSubjectPath, e.g. for a check of your own. Give a reason from your own module so DescribeDenial can word it. */
		static FClassAccessDecision Refuse(EClassAccess InAccess, UE::UnifiedError::FError InDenial, const FSoftObjectPath& InSubjectPath)
		{
			check(InAccess != EClassAccess::Allowed);

			FClassAccessDecision Decision;
			Decision.Access = InAccess;
			Decision.SubjectPath = InSubjectPath;
			Decision.Denial.Emplace(MoveTemp(InDenial));
			return Decision;
		}
	};

	/** Applies the asset reference rules (multi-module and external package rules) for whoever would hold a reference. Build one per referencer. */
	class FAssetReferenceValidator
	{
	public:
		/** The entity would hold the reference. An entity in a prefab's level is checked as the world it sits in, otherwise as itself. */
		UE_INTERNAL ENTITYEDITOR_API static FAssetReferenceValidator ForEntity(const verse::entity* InEntity);

		/** An existing asset would hold the reference. */
		UE_INTERNAL ENTITYEDITOR_API static FAssetReferenceValidator ForAsset(const FAssetData& InReferencingAsset);

		/** An asset of InNewAssetClass, yet to be created in InNewAssetFolder (e.g. /Game/Prefabs), would hold the reference. */
		UE_INTERNAL ENTITYEDITOR_API static FAssetReferenceValidator ForNewAsset(const FString& InNewAssetFolder, const FTopLevelAssetPath& InNewAssetClass);

		/** Whether the referencer may reference InAsset, e.g. a mesh dropped onto an entity. Allowed or Hidden. */
		UE_INTERNAL ENTITYEDITOR_API TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> GetAssetAccess(const FAssetData& InAsset) const;

		/** As above, for an asset found by path. An UnknownAsset error when there is a filter but the asset registry doesn't know the asset. */
		UE_INTERNAL ENTITYEDITOR_API TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> GetAssetAccess(const FSoftObjectPath& InAssetPath) const;

		/** Why Result isn't allowed, or why it couldn't be checked, for a tooltip or tool error. Prefers the refusing system's own wording. Empty when allowed. */
		UE_INTERNAL ENTITYEDITOR_API FText DescribeDenial(const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError>& Result) const;

	private:
		FAssetReferenceValidator() = default;

		const IAssetReferenceFilter* GetFilter() const;

		// Builds the filter. Left unset when there is nothing to filter against.
		TFunction<TSharedPtr<IAssetReferenceFilter>()> MakeFilter;

		// Made on first use, since building a reference filter isn't cheap.
		mutable TSharedPtr<const IAssetReferenceFilter> Filter;
		mutable bool bFilterCreated = false;
	};

	/**
	 * Decides whether a class may be used from a Verse scope for an EClassAccessVerb: the Verse access rules, the class's own rules, and the asset
	 * reference rules when set. Build one per destination and reuse it for many classes. Game thread only.
	 */
	class FClassAccessValidator
	{
	public:
		/**
		 * The scope of an edit inside an open editing scope. Where the scope has no Verse scope for the row, the Verse rules don't run.
		 *
		 * @param InEditingScopeRow The level editor's or a prefab editor's scope, e.g. Scope::GetCurrentScope(). Must be valid.
		 * @param InScopeQueryRow The row being edited, so one inside a prefab being edited in place gets the prefab's scope. Invalid means the innermost open scope.
		 */
		UE_INTERNAL ENTITYEDITOR_API static FClassAccessValidator ForEditingScope(
			FTedsRowHandle InEditingScopeRow,
			FTedsRowHandle InScopeQueryRow = FTedsRowHandle{});

		/** As above, with the scope resolved for InQueryEntity's row. */
		UE_INTERNAL ENTITYEDITOR_API static FClassAccessValidator ForEditingScope(FTedsRowHandle InEditingScopeRow, const verse::entity* InQueryEntity);

		/**
		 * The scope is the Verse module of InPackagePath, a content folder such as /MyProject/Prefabs, or of the nearest folder above it with
		 * one. In a folder outside Verse the Verse rules don't run. A ModuleNotFound error when no folder up to the mount point has a module.
		 */
		UE_INTERNAL ENTITYEDITOR_API static TValueOrError<FClassAccessValidator, UE::UnifiedError::FError> ForModule(const FString& InPackagePath);

		/** Also applies the asset reference rules of InAssetReferenceValidator. */
		UE_INTERNAL [[nodiscard]] ENTITYEDITOR_API FClassAccessValidator WithAssetReferenceValidator(FAssetReferenceValidator InAssetReferenceValidator) &&;

		/** Checks Class for Verb. Asset reference and read failures hide it; other refusals disable it. A null class is allowed. */
		UE_INTERNAL ENTITYEDITOR_API TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> GetClassAccess(const UClass* Class, EClassAccessVerb Verb) const;

		/** Checks a class that isn't loaded by its asset (the Blueprint, not the _C class). Only the asset reference rules apply. */
		UE_INTERNAL ENTITYEDITOR_API TValueOrError<FClassAccessDecision, UE::UnifiedError::FError> GetUnloadedClassAccess(const FSoftObjectPath& InClassAssetPath) const;

		/** Why Result isn't allowed, or why it couldn't be checked, for a tooltip or tool error. Prefers the refusing system's own wording. Empty when allowed. */
		UE_INTERNAL ENTITYEDITOR_API FText DescribeDenial(const TValueOrError<FClassAccessDecision, UE::UnifiedError::FError>& Result) const;

	private:
		FClassAccessValidator() = default;

		TOptional<FAssetReferenceValidator> AssetReferenceValidator;

		UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
		FTedsRowHandle ScopeVersePathRow = FTedsRowHandle{};
	};

	/**
	 * Whether a picker over Verse type rows lists Class for Verb. @hide_in_editor and deprecated classes aren't listed, nor, unless Verb is Read,
	 * classes with fields that have no default, since the picked type is created from its archetype. Not listed when it can't be checked.
	 */
	UE_INTERNAL ENTITYEDITOR_API bool CanPickClass(const FClassAccessValidator& Validator, const UClass* Class, EClassAccessVerb Verb);
}
