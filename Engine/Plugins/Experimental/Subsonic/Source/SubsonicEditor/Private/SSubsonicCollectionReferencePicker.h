// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class ITableRow;
class SSearchBox;
class STableViewBase;

namespace UE::Subsonic
{
	class USubsonicEventCollection;
}

namespace UE::Subsonic::Editor
{
	// Invoked with the chosen collection's path when a row is picked.
	DECLARE_DELEGATE_OneParam(FOnSubsonicCollectionPicked, const FSoftObjectPath& /*Collection*/);

	/**
	 * Dropdown content for the References tab's Add Collection button: a searchable, flat list of the
	 * collections that may legally become parents of the edited collection.
	 *
	 * Candidates are enumerated from the asset registry rather than the Subsonic collection registry,
	 * which omits a collection carrying no events, parameters or parents and so would hide an asset
	 * that has just been created. Row counts do come from the Subsonic registry, which resolves them
	 * from an asset tag without loading anything, and reports zero for a collection whose saved tag
	 * predates the count.
	 */
	class SSubsonicCollectionReferencePicker : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicCollectionReferencePicker) { }
			SLATE_EVENT(FOnSubsonicCollectionPicked, OnCollectionPicked)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, USubsonicEventCollection& InEditingCollection);
		virtual ~SSubsonicCollectionReferencePicker() override;

	private:
		struct FCandidate
		{
			FSoftObjectPath Path;
			FText Name;
			int32 EventCount = 0;
			int32 ParameterCount = 0;
		};

		void ApplyFilter();

		// Re-derives Candidates from the asset registry, dropping every collection that cannot legally
		// become a parent of the edited one.
		void BuildCandidates();

		EActiveTimerReturnType FocusSearchBox(double InCurrentTime, float InDeltaTime);

		void OnCandidateClicked(TSharedPtr<FCandidate> Candidate);
		void OnFilterTextChanged(const FText& InText);
		TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FCandidate> Candidate, const TSharedRef<STableViewBase>& OwnerTable);

		// True when Candidate is the edited collection or reaches it through the registry's parent graph.
		bool WouldCloseCycle(const FSoftObjectPath& Candidate) const;

		FOnSubsonicCollectionPicked OnCollectionPicked;

		TWeakObjectPtr<USubsonicEventCollection> EditingCollection;
		FSoftObjectPath EditingPath;
		TSet<FSoftObjectPath> ExistingReferences;

		// Every legal candidate, kept alongside the filtered subset so an empty list can tell an
		// exhausted candidate set from an unmatched search.
		TArray<TSharedPtr<FCandidate>> Candidates;
		TArray<TSharedPtr<FCandidate>> FilteredCandidates;

		TSharedPtr<SListView<TSharedPtr<FCandidate>>> ListView;
		TSharedPtr<SSearchBox> SearchBox;
		FString FilterText;

		FDelegateHandle RegistryChangedHandle;
	};
} // namespace UE::Subsonic::Editor
