// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/Optional.h"
#include "ProxyToolModel.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class ITableRow;
class STableViewBase;

namespace UE::IoStore::ProxyTool
{

/** Main window content: header bar, targets, functions panel, connections table and event log. */
class SProxyTool : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SProxyTool)
	{
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedRef<FProxyToolModel> InModel);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** Hands every pending edit to the proxy at once. */
	void ApplyPendingEdits();

	struct FTargetItem
	{
		Proxy::FProxyTarget Target;

		/** Set on the Active and Inactive section titles, which cannot be selected. */
		FText HeaderText;

		bool IsHeader() const
		{
			return !HeaderText.IsEmpty();
		}
	};

	struct FConnectionItem
	{
		Proxy::FProxyConnectionInfo Info;
		double SnapshotTimeSeconds = 0.0;
	};

	struct FLogItem
	{
		FString Text;
		FLinearColor Color;
	};

private:
	template <typename EffectType>
	using TEffectMember = Proxy::TProxyOverride<EffectType> Proxy::FProxyRule::*;

	TSharedRef<SWidget> MakeHeader();
	TSharedRef<SWidget> MakeTargetsPanel();
	TSharedRef<SWidget> MakeFunctionsPanel();
	TSharedRef<SWidget> MakeConnectionsPanel();
	TSharedRef<SWidget> MakeLogPanel();

	TSharedRef<ITableRow> OnGenerateTargetRow(TSharedPtr<FTargetItem> Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGenerateConnectionRow(TSharedPtr<FConnectionItem> Item, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> OnGenerateLogRow(TSharedPtr<FLogItem> Item, const TSharedRef<STableViewBase>& OwnerTable);

	template <typename EffectType>
	TSharedRef<SWidget> MakeEffectRow(TEffectMember<EffectType> Member, const FText& Name, TSharedRef<SWidget> Settings);

	template <typename EffectType, typename FieldType>
	TSharedRef<SWidget> MakeNumberField(TEffectMember<EffectType> Member, FieldType EffectType::* Field, const FText& Label, FieldType MinValue, FieldType MaxValue);

	TSharedRef<SWidget> MakeBlockModeField();

	bool IsAllTrafficSelected() const;

	template <typename EffectType>
	bool IsOverridden(TEffectMember<EffectType> Member) const;

	/** The selected target's own setting when overridden, otherwise the one inherited from All traffic. */
	template <typename EffectType>
	const Proxy::TProxyOverride<EffectType>& GetShownEffect(TEffectMember<EffectType> Member) const;

	/** Same as GetShownEffect, for the applied rules. */
	template <typename EffectType>
	const Proxy::TProxyOverride<EffectType>& GetAppliedShownEffect(TEffectMember<EffectType> Member) const;

	/** The selected target's own setting for editing. An inherited effect becomes an override that starts from the inherited setting. */
	template <typename EffectType>
	Proxy::TProxyOverride<EffectType>& EditEffect(TEffectMember<EffectType> Member);

	/** Goes back to inheriting from All traffic and discards the target's values. */
	template <typename EffectType>
	void ResetEffect(TEffectMember<EffectType> Member);

	template <typename EffectType>
	FText GetEffectNote(TEffectMember<EffectType> Member) const;

	FText GetStallDescription() const;

	void ClearSelectedRule();
	void CopySelectedRuleToAllTraffic();
	void OnPortCommitted(uint16 NewPort);

	/** Asks before restarting the proxy on the new port. Declining keeps the old port. */
	void ConfirmPortChange(uint16 NewPort);

	/** Asks before restarting the proxy with the new listen address. Declining leaves the setting as it was. */
	void OnLanToggled(bool bAllowLan);

	/** True when the proxy may restart: there are no open connections, or the user agreed to close them. */
	bool ConfirmRestart(const FText& Title, const FText& Question, const FText& ConfirmLabel, const FText& CancelLabel);

	/** Modal question with two buttons. True when the user picks ConfirmLabel. */
	bool ShowConfirmDialog(const FText& Title, const FText& Message, const FText& ConfirmLabel, const FText& CancelLabel);

	void RefreshFromModel();
	void UpdateTargetItems();
	void AddEventToLog(const Proxy::FProxyEvent& Event);
	const Proxy::FProxyTargetInfo* FindTargetInfo(const Proxy::FProxyTarget& Target) const;

	/**
	 * A number field only stages its value when it commits. Apply and Revert stay enabled while one has focus,
	 * so a click on them takes the value that is still being typed.
	 */
	bool IsEditingNumber() const;

	TSharedPtr<FProxyToolModel> Model;
	Proxy::FProxyTarget SelectedTarget;

	TArray<TSharedPtr<FTargetItem>> TargetItems;
	TSharedPtr<FTargetItem> ActiveHeaderItem;
	TSharedPtr<FTargetItem> InactiveHeaderItem;
	TSharedPtr<SListView<TSharedPtr<FTargetItem>>> TargetList;

	TArray<TSharedPtr<FConnectionItem>> ConnectionItems;
	TSharedPtr<SListView<TSharedPtr<FConnectionItem>>> ConnectionList;

	TArray<TSharedPtr<FLogItem>> LogItems;
	TSharedPtr<SListView<TSharedPtr<FLogItem>>> LogList;

	TArray<TWeakPtr<SWidget>> NumberFields;

	TMap<uint32, Proxy::FProxyTargetInfo> TargetInfos;
	TOptional<uint16> PendingPortChange;
	double SecondsSinceRefresh = 0.0;
};

} // namespace UE::IoStore::ProxyTool
