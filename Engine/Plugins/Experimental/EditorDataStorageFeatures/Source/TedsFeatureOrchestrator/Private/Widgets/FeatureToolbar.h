// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "SlateSignal.h"
#include "TedsFeatureOrchestratorMenus.h"
#include "Widgets/SCompoundWidget.h"
#include "FeatureToolbar.generated.h"

/** Builds the toolbar of one location, for the menu model shown by the FFeatureOrchestratorHostScope found from the target row, or the current scope. */
USTRUCT()
struct FFeatureToolbarConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

	FFeatureToolbarConstructor();
	virtual ~FFeatureToolbarConstructor() override = default;

protected:
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments
	) override;
};

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

/**
 * The ToolMenus toolbar of one location, generated for the pane whose menu model it is given: the orchestrator's dynamic
 * section adds that pane's contributions, and static extensions of the location their own. It is given a signal of the
 * model, as a host's toolbar shows the model of whichever pane its document tab shows, and regenerates whenever another
 * model is shown or the shown one changes. Generated without a pane's contributions while none is shown, so the host's
 * own entries stay. Registers the location as a slim toolbar in StyleName if nobody registered it. Draws nothing while the
 * toolbar has no entries.
 */
class SFeatureToolbar : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFeatureToolbar) {}
		SLATE_SIGNAL(TSharedPtr<FFeatureMenuModel>, Model)
		/** The ToolMenus menu it generates. */
		SLATE_ARGUMENT(FName, Location)
		/** An FToolBarStyle in the app style, for a location this registers. The slim toolbar's when none. */
		SLATE_ARGUMENT(FName, StyleName)
		/** Adds the host's objects to the context the toolbar is generated with. */
		SLATE_ARGUMENT(TFunction<void(FToolMenuContext&)>, AddMenuContext)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	/** Generates the toolbar for the model shown. Measures it at once when bPrepass, for a rebuild after the window's prepass. */
	void Rebuild(bool bPrepass);

	UE::Signals::TSignal<TSharedPtr<FFeatureMenuModel>>::FPtr Model;
	FName Location;
	FName StyleName;
	TFunction<void(FToolMenuContext&)> AddMenuContext;

	/** What the toolbar was built from: the model, and its revision then. */
	TWeakPtr<FFeatureMenuModel> BuiltModel;
	TOptional<uint64> BuiltRevision;
};

}
