// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

class SSuggestionTextBox;

class SVersePathBuilderWidget;

template <>
struct TWidgetTypeTraits<SVersePathBuilderWidget>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/**
 * Text-entry picker for a Verse module path with autocomplete suggestions.
 *
 * The user types a full verse path (e.g. "/Verse.org/Random"); suggestions are
 * drawn by walking the VersePathChildOf hierarchy in TEDS directly: the typed
 * prefix is resolved to a row and its direct children are offered as completions.
 * The widget validates the typed string and surfaces a warning icon with tooltip when:
 *  - the string does not resolve to a row in VersePathMappingDomain ("not a real path");
 *  - the leaf row exists but is neither a module nor a domain ("must end in a module or domain"); or
 *  - the caller's IsRowAcceptable delegate rejects the row (e.g. duplicate of another entry).
 *
 * An empty string is treated as the no-selection state and produces no warning
 * empty-list policy is the caller's responsibility (see SVerseScopeGrantsList).
 *
 * The widget caches its Storage pointer at construction time and assumes Storage
 * outlives the widget.
 */
class SVersePathBuilderWidget : public SCompoundWidget
{
public:
	using ICoreProvider = UE::Editor::DataStorage::ICoreProvider;
	using RowHandle = UE::Editor::DataStorage::RowHandle;
	using RelationTypeHandle = UE::Editor::DataStorage::RelationTypeHandle;
	using QueryHandle = UE::Editor::DataStorage::QueryHandle;

	DECLARE_DELEGATE_OneParam(FOnPathChanged, RowHandle /*NewLeafRow*/);
	DECLARE_DELEGATE_RetVal_OneParam(bool, FIsRowAcceptable, RowHandle /*Row*/);

	SLATE_BEGIN_ARGS(SVersePathBuilderWidget)
			: _Storage(nullptr)
			, _InitialSelection(UE::Editor::DataStorage::InvalidRowHandle)
		{
		}

		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, Storage)
		SLATE_ARGUMENT(UE::Editor::DataStorage::RowHandle, InitialSelection)
		SLATE_EVENT(FOnPathChanged, OnPathChanged)
		SLATE_EVENT(FIsRowAcceptable, IsRowAcceptable)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	~SVersePathBuilderWidget();

	RowHandle GetSelectedRow() const
	{
		return CurrentLeafRow;
	}

private:
	enum class EValidationState : uint8
	{
		Empty,           // No text entered; no warning shown.
		Valid,           // Path resolves, leaf is a module or domain, and caller accepts.
		NotFound,        // Path does not resolve to any row.
		NotModuleOrDomain, // Path resolves but leaf is not a module or domain.
		Duplicate        // Caller's IsRowAcceptable rejected the row.
	};

	void Validate(const FString& Text, bool bFireDelegateOnChange);

	void OnTextChanged(const FText& Text);
	void OnTextCommitted(const FText& Text, ETextCommit::Type CommitType);
	void OnShowingSuggestions(const FString& CurrentText, TArray<FString>& OutSuggestions);

	EVisibility GetWarningVisibility() const;
	FText GetWarningTooltip() const;

	ICoreProvider* Storage = nullptr;

	/** Cached at Construct for cheap ChildOf parent-to-children walks in OnShowingSuggestions. */
	RelationTypeHandle ChildOfHandle = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	/** Pre-compiled query for all module+domain rows; used for root-level suggestions.
	 *  The callback filters to rows with no ChildOf parent to get the true top-level entries.
	 *  Registered in Construct and unregistered in the destructor. */
	QueryHandle TopLevelQueryHandle = UE::Editor::DataStorage::InvalidQueryHandle;

	RowHandle CurrentLeafRow = UE::Editor::DataStorage::InvalidRowHandle;
	EValidationState ValidationState = EValidationState::Empty;

	TSharedPtr<SSuggestionTextBox> TextBox;
	FOnPathChanged OnPathChanged;
	FIsRowAcceptable IsRowAcceptable;
};
