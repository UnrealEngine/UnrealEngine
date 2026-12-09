// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Editor::DataStorage
{
	class SRowDetails;

	namespace QueryStack
	{
		class IRowNode;
	}

	class STedsSearchBox;
	class STedsTableViewer;
}

namespace UE::Editor::CrashDiagnostics
{
	class SEditorCrashesPanel : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SEditorCrashesPanel) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		TSharedRef<SWidget> CreateTableWidget();
		TSharedRef<SWidget> CreateDetailsWidget();
		TSharedRef<SWidget> CreateSettingsMenuWidget();

		void BindRowContextMenu();
		TSharedPtr<SWidget> CreateRowContextMenuWidget();

		void OnSelectionChanged(UE::Editor::DataStorage::RowHandle RowHandle, ESelectInfo::Type SelectionType);
		void OnCrashKnownIssuesChanged(UE::Editor::DataStorage::RowHandle RowHandle);
		void OnKnownIssuesProvidersChanged();

	private:
		TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode> SearchNode;

		TSharedPtr<UE::Editor::DataStorage::STedsSearchBox> SearchBox;
		TSharedPtr<UE::Editor::DataStorage::STedsTableViewer> TableViewer;
		TSharedPtr<UE::Editor::DataStorage::SRowDetails> CrashRowDetails;

		UE::Editor::DataStorage::RowHandle SelectedRowHandle = UE::Editor::DataStorage::InvalidRowHandle;
		float MarkAsReadDelaySeconds = 1.0f;
		TSharedPtr<FActiveTimerHandle> NewCrashTimer;
	};
}
