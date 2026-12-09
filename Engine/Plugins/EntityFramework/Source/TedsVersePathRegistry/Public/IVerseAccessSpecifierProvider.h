// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Features/IModularFeature.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Templates/ValueOrError.h"
#include "UObject/NameTypes.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#define UE_API TEDSVERSEPATHREGISTRY_API

class UClass;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;

	/** Which access verb a query is about. Write also requires the field to be var. */
	enum class EVerseAccessVerb : uint8
	{
		Read,
		Write,
		Construct
	};

	/** Which Verse rule denied an access query. */
	enum class EVerseAccessDenial : uint8
	{
		AccessLevel, /** SubjectRow's access level doesn't include the scope. */
		SupertypeConstructorAccess, /** SubjectRow's constructor access doesn't include the scope, as a supertype's must. */
		NotAClass, /** Only a class can be constructed. */
		NotAClassOrInterface, /** Only a class or interface can be a supertype. */
		Interface, /** An interface cannot be constructed. */
		Abstract, /** An abstract class cannot be constructed. */
		Final, /** A final class cannot be a supertype. */
		Unspecified /** Denied, with no rule more specific to name. */
	};

	/** Why an access query was denied. */
	struct FVerseAccessDenial
	{
		EVerseAccessDenial Reason = EVerseAccessDenial::Unspecified;

		/** The target, or the definition that hides it. */
		RowHandle SubjectRow = InvalidRowHandle;

		EVerseAccessVerb Verb = EVerseAccessVerb::Read;

		/**
		 * For AccessLevel and SupertypeConstructorAccess, the target's access level that leaves the scope out, so the denial can say
		 * "only accessible from subpaths of /a/b"
		 */
		EVerseAccessLevel AccessLevel = EVerseAccessLevel::Public;

		/** The class that declares SubjectRow, when SubjectRow is a Field row. */
		RowHandle DeclaringClassRow = InvalidRowHandle;

		/** The field that was asked about, when SubjectRow is the class that declares it. */
		RowHandle DeclaredFieldRow = InvalidRowHandle;

		/** The ancestor whose field hides the target, when the target's own field doesn't. */
		RowHandle AncestorRow = InvalidRowHandle;
	};

	/** The answer to an access query. */
	struct FVerseAccessDecision
	{
		bool bAllowed = false;

		/** When allowed, the type to present the target as: its own type, or its nearest readable supertype. Unset when it has no type. */
		RowHandle VisibleTypeRow = InvalidRowHandle;

		/** When allowed, the class to present the target as, e.g. a readable base class when the value's own class is inaccessible. */
		const UClass* VisibleClass = nullptr;

		/** When denied, which rule denied it. */
		FVerseAccessDenial Denial;
	};

	/** Why an access query couldn't be answered: its scope or target can't be resolved. */
	enum class EVerseAccessError : uint8
	{
		ScopeUnresolved, /** There is no scope, and the target needs one. */
		TargetUnresolved /** The target isn't a row the provider can check. */
	};

	/** An access query that couldn't be answered. SubjectRow is the target, when there is one. */
	struct FVerseAccessError
	{
		EVerseAccessError Reason = EVerseAccessError::TargetUnresolved;
		RowHandle SubjectRow = InvalidRowHandle;
	};

	/** An access decision, or the error that kept the query from being answered. */
	using FVerseAccessResult = TValueOrError<FVerseAccessDecision, FVerseAccessError>;

	/**
	 * Answers access queries by the Verse access rules. TargetRow may be an entity or component field row, a type row, or a Verse path row.
	 * ScopeVersePathRow must be a Verse path row for a module or class, not an editing scope row; obtain it via
	 * UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow. The enclosing module and class are resolved from its parents.
	 */
	class IVerseAccessSpecifierProvider : public IModularFeature
	{
	public:
		virtual ~IVerseAccessSpecifierProvider() = default;

		virtual FVerseAccessResult CanRead(ICoreProvider& Storage, RowHandle ScopeVersePathRow, RowHandle TargetRow) const = 0;
		virtual FVerseAccessResult CanConstruct(ICoreProvider& Storage, RowHandle ScopeVersePathRow, RowHandle TargetRow) const = 0;
		virtual FVerseAccessResult CanInherit(ICoreProvider& Storage, RowHandle ScopeVersePathRow, RowHandle TargetRow) const = 0;

		virtual TOptional<EVerseAccessLevel> GetFieldAccessLevel(
			ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb) const = 0;

		/** Why Denial denied a query, naming who may access the target as the Verse compiler does. */
		virtual FText DescribeDenial(ICoreProvider& Storage, const FVerseAccessDenial& Denial) const = 0;

		/** Why Error kept a query from being answered. */
		virtual FText DescribeError(ICoreProvider& Storage, const FVerseAccessError& Error) const = 0;
	};

	/** Returns the active provider, or nullptr if the TedsVersePathRegistry module is not running. */
	UE_INTERNAL UE_API IVerseAccessSpecifierProvider* GetVerseAccessSpecifierProvider();
} // namespace UE::Editor::DataStorage

#undef UE_API
