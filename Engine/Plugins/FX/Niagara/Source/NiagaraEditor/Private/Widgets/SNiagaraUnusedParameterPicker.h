// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "NiagaraUnusedParameterCleanup.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class UNiagaraSystem;

#if WITH_EDITORONLY_DATA

struct FNiagaraUnusedParameterSelection
{
	TWeakObjectPtr<UNiagaraSystem> System;
	TArray<FNiagaraParameterUsage> Usages;
};

/** Grouped by owning namespace, using the emitter's name for Emitter and Particles parameters. */
class SNiagaraUnusedParameterPicker : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraUnusedParameterPicker) {}
		SLATE_ARGUMENT(TArray<FNiagaraUnusedParameterSelection>, Candidates)
		/** Adds the owning system as the top level of the tree. Off for a single system. */
		SLATE_ARGUMENT(bool, ShowSystemNames)
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs);

	TArray<FNiagaraUnusedParameterSelection> GetCheckedParameters() const;

	int32 GetCheckedCount() const;

private:
	struct FNode
	{
		enum class EType : uint8
		{
			System,
			Group,
			Parameter,
		};

		EType Type = EType::Parameter;
		FText DisplayName;
		TWeakObjectPtr<UNiagaraSystem> System;
		FNiagaraParameterUsage Usage;
		TArray<TSharedPtr<FNode>> Children;
		bool bIsChecked = true;
	};

	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FNode> Node, const TSharedRef<STableViewBase>& OwnerTable);
	void OnGetChildren(TSharedPtr<FNode> Node, TArray<TSharedPtr<FNode>>& OutChildren) const;

	ECheckBoxState GetCheckState(TSharedPtr<FNode> Node) const;
	void OnCheckStateChanged(ECheckBoxState NewState, TSharedPtr<FNode> Node);

	TArray<TSharedPtr<FNode>> RootNodes;
	TSharedPtr<STreeView<TSharedPtr<FNode>>> TreeView;
};

#endif // WITH_EDITORONLY_DATA
