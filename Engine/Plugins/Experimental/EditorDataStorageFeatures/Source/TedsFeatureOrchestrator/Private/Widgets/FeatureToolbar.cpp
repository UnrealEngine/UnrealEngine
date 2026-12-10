// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FeatureToolbar.h"

#include "DataStorage/Scope/EditorDataScope.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Styling/AppStyle.h"
#include "TedsFeatureOrchestratorColumns.h"
#include "TedsFeatureOrchestratorPurposes.h"
#include "Widgets/SNullWidget.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(FeatureToolbar)

FFeatureToolbarConstructor::FFeatureToolbarConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FFeatureToolbarConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::FeatureOrchestrator;

	if (!DataStorage)
	{
		return nullptr;
	}

	const FFeatureOrchestratorHostScope* HostScope = DataStorage->IsRowAvailable(TargetRow)
		? DataStorage->GetScopeData<FFeatureOrchestratorHostScope>(TargetRow)
		: nullptr;
	if (!HostScope || !HostScope->ShownMenuModel.IsValid())
	{
		HostScope = DataStorage->GetScopeData<FFeatureOrchestratorHostScope>(Scope::GetCurrentScope());
	}
	if (!HostScope || !HostScope->ShownMenuModel.IsValid())
	{
		return nullptr;
	}

	// A toolbar draws one location, which its host names.
	// TryGetExact points into the entry view, so each view is kept alive for as long as its string is read.
	const FMetaDataEntryView LocationView = Arguments.FindGeneric(FToolbarMetadataKeys::Location);
	const FString* const* LocationString = LocationView.TryGetExact<const FString*>();
	if (!LocationString || (*LocationString)->IsEmpty())
	{
		return nullptr;
	}

	FName StyleName;
	const FMetaDataEntryView StyleView = Arguments.FindGeneric(FToolbarMetadataKeys::Style);
	const FString* const* StyleString = StyleView.TryGetExact<const FString*>();
	if (StyleString && !(*StyleString)->IsEmpty())
	{
		StyleName = FName(***StyleString);
	}

	return SNew(SFeatureToolbar)
		.Model(HostScope->ShownMenuModel)
		.Location(FName(***LocationString))
		.StyleName(StyleName)
		.AddMenuContext(HostScope->AddMenuContext);
}

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

void SFeatureToolbar::Construct(const FArguments& InArgs)
{
	Model = InArgs._Model;
	Location = InArgs._Location;
	StyleName = InArgs._StyleName;
	AddMenuContext = InArgs._AddMenuContext;
	// The first prepass of the window it is added to measures what this builds.
	Rebuild(false);
}

void SFeatureToolbar::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	// Read outside any computation, so nothing subscribes: the toolbar is rebuilt here. It stays visible while empty, so it keeps ticking.
	const TSharedPtr<FFeatureMenuModel> Shown = Model.IsValid() ? Model->Get() : nullptr;
	const TOptional<uint64> Revision = Shown.IsValid() ? TOptional<uint64>(Shown->GetRevision()) : TOptional<uint64>();
	if (Shown != BuiltModel.Pin() || Revision != BuiltRevision)
	{
		Rebuild(true);
	}
}

void SFeatureToolbar::Rebuild(bool bPrepass)
{
	const TSharedPtr<FFeatureMenuModel> Shown = Model.IsValid() ? Model->Get() : nullptr;
	BuiltModel = Shown;
	BuiltRevision = Shown.IsValid() ? TOptional<uint64>(Shown->GetRevision()) : TOptional<uint64>();

	UToolMenus* ToolMenus = UToolMenus::Get();
	if (!ToolMenus || Location.IsNone())
	{
		ChildSlot[SNullWidget::NullWidget];
		return;
	}

	if (!ToolMenus->IsMenuRegistered(Location))
	{
		UToolMenu* Menu = ToolMenus->RegisterMenu(Location, NAME_None, EMultiBoxType::SlimHorizontalToolBar, false);
		if (!StyleName.IsNone())
		{
			Menu->StyleName = StyleName;
		}
	}
	ExtendMenuWithContributions(Location);

	// The shown pane's contributions, when one is shown, and the host's own objects.
	FToolMenuContext MenuContext;
	if (Shown.IsValid())
	{
		UFeatureOrchestratorMenuContext* OrchestratorContext = NewObject<UFeatureOrchestratorMenuContext>();
		OrchestratorContext->Menus = Shown;
		MenuContext.AddObject(OrchestratorContext);
	}
	if (AddMenuContext)
	{
		AddMenuContext(MenuContext);
	}

	// Nothing at all while nothing is in it, rather than an empty strip.
	UToolMenu* Generated = ToolMenus->GenerateMenu(Location, MenuContext);
	const bool bHasEntries = Generated && Generated->Sections.ContainsByPredicate([](const FToolMenuSection& Section) { return !Section.Blocks.IsEmpty(); });
	const TSharedRef<SWidget> Toolbar = bHasEntries ? ToolMenus->GenerateWidget(Generated) : SNullWidget::NullWidget;
	ChildSlot
	[
		Toolbar
	];

	// Rebuilt in Tick, which Slate calls as it paints, after the window's prepass: a toolbar generated now would be
	// arranged this frame with no desired sizes, and drawn collapsed for that frame. Measured here instead.
	if (bPrepass && Toolbar != SNullWidget::NullWidget)
	{
		Toolbar->SlatePrepass(GetPrepassLayoutScaleMultiplier());
	}
}

}
